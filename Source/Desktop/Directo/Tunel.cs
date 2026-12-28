// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;

namespace NxRemotePlay.Client.Directo;

// A direct, encrypted path between two computers behind home routers, over UDP. Both sides try every address they know at the same
// time, which opens each router from the inside. When exactly one side's internet uses a different port for every destination
// (mobile networks do), that side opens many sockets towards the other, which tries random ports until one matches; the numbers are
// those published by Tailscale and used by HyperDHT (MIT, https://github.com/holepunchto/hyperdht).
//
// Once open it carries two things: datagrams (the console's UDP video, which has its own recovery) and one reliable byte stream (the
// session's TCP connection: handshake, input, and picture for viewers without UDP video).
internal sealed class Tunel : IAsyncDisposable
{
    const byte Toca = 1, Responde = 2, Elige = 3, Datagrama = 4, Tramo = 5, Recibido = 6, Cierra = 7, Latido = 8;
    const int Puertas = 256, TirosPorVuelta = 20, Trozo = 1150, VentanaRecibe = 2048;
    const long Silencio = 9000;

    readonly Socket s4; readonly Socket? s6;
    // Its two sockets, for a browser guest's door (PuertaWeb), which uses them instead of opening a tunnel.
    internal Socket Por4 => s4; internal Socket? Por6 => s6;
    readonly List<Socket> abanico = new();
    readonly CancellationTokenSource fin;
    readonly object gate = new();
    readonly ECDiffieHellman efimera = ECDiffieHellman.Create(ECCurve.NamedCurves.nistP256);
    internal readonly List<Entrada> Entradas = new();
    internal bool Cambia { get; private set; }
    internal byte[] Publica => efimera.ExportSubjectPublicKeyInfo();
    // Raised for each datagram that arrives, on a receive loop.
    internal Action<byte[]>? LlegaDatagrama;
    internal CancellationToken Cerrado => fin.Token;
    internal string Camino { get; private set; } = "";
    internal bool EnCasa { get; private set; }
    internal IPAddress? Lejos { get { lock (gate) return camino?.Hacia.Address; } }

    AesGcm? manda, recibe;
    readonly object mandaTurno = new();
    long cuentaManda;
    ulong mayor; readonly ulong[] vistos = new ulong[Repeticiones / 64];
    const int Repeticiones = 4096;
    bool invitado, abierto;
    IReadOnlyList<Entrada> suyas = Array.Empty<Entrada>();
    readonly Dictionary<string, (Socket Por, IPEndPoint Hacia, long Cuando)> caminos = new();
    (Socket Por, IPEndPoint Hacia)? camino;
    readonly TaskCompletionSource listo = new(TaskCreationOptions.RunContinuationsAsynchronously);
    long oido = Environment.TickCount64;
    int cerrando;

    Tunel(CancellationToken token)
    {
        fin = CancellationTokenSource.CreateLinkedTokenSource(token);
        s4 = Nuevo(AddressFamily.InterNetwork);
        try { s6 = Nuevo(AddressFamily.InterNetworkV6); } catch (SocketException) { }   // a system without IPv6
    }
    static Socket Nuevo(AddressFamily familia)
    {
        var s = new Socket(familia, SocketType.Dgram, ProtocolType.Udp);
        try
        {
            s.ReceiveBufferSize = 1 << 20; s.SendBufferSize = 1 << 20;
            if (OperatingSystem.IsWindows()) s.IOControl(-1744830452, new byte[] { 0, 0, 0, 0 }, null); // a refused packet must not end the loop
            s.Bind(new IPEndPoint(familia == AddressFamily.InterNetwork ? IPAddress.Any : IPAddress.IPv6Any, 0));
            return s;
        }
        catch { s.Dispose(); throw; }
    }

    // Opens the sockets and finds out how this computer looks from outside.
    internal static async Task<Tunel> Prepara(CancellationToken token)
    {
        var t = new Tunel(token);
        try
        {
            t.Apunta("casa", AddressFamily.InterNetwork, "1.1.1.1", t.s4);
            if (t.s6 is not null) t.Apunta("IPv6", AddressFamily.InterNetworkV6, "2606:4700:4700::1111", t.s6);
            await t.Mira();
            return t;
        }
        catch { await t.DisposeAsync(); throw; }
    }
    void Apunta(string tipo, AddressFamily familia, string lejos, Socket puerta)
    {
        try
        {
            using var s = new Socket(familia, SocketType.Dgram, ProtocolType.Udp);
            s.Connect(IPAddress.Parse(lejos), 53);   // sends nothing: only asks the system which address it would use
            var mia = ((IPEndPoint)s.LocalEndPoint!).Address;
            if (!mia.IsIPv6LinkLocal && !IPAddress.IsLoopback(mia)) Entradas.Add(new(tipo, new IPEndPoint(new IPAddress(mia.GetAddressBytes()), ((IPEndPoint)puerta.LocalEndPoint!).Port)));
        }
        catch (SocketException) { }
    }
    // Asks public STUN servers for the address and port they see. Different ports for different servers = "Cambia".
    async Task Mira()
    {
        var numeros = new List<byte[]>(); var vistas = new List<IPEndPoint>();
        using var limite = CancellationTokenSource.CreateLinkedTokenSource(fin.Token); limite.CancelAfter(1800);
        var envios = ListaRedes.Actual.Espejos.Take(5).Select(async e =>
        {
            try
            {
                var ip = (await Dns.GetHostAddressesAsync(e.Host, AddressFamily.InterNetwork, limite.Token)).FirstOrDefault();
                if (ip is null) return;
                var q = new byte[20]; q[1] = 1; BinaryPrimitives.WriteUInt32BigEndian(q.AsSpan(4), 0x2112A442); RandomNumberGenerator.Fill(q.AsSpan(8));
                lock (numeros) numeros.Add(q);
                for (int i = 0; i < 3 && !limite.IsCancellationRequested; i++) { await s4.SendToAsync(q, SocketFlags.None, new IPEndPoint(ip, e.Puerto), limite.Token); await Task.Delay(400, limite.Token); }
            }
            catch (Exception ex) when (ex is SocketException or OperationCanceledException) { }
        }).ToArray();
        var b = new byte[1024]; var contestados = new HashSet<int>();
        try
        {
            while (vistas.Count < 3)
            {
                SocketReceiveFromResult r;
                try { r = await s4.ReceiveFromAsync(b, SocketFlags.None, new IPEndPoint(IPAddress.Any, 0), limite.Token); }
                catch (SocketException) { continue; }
                int cual = -1; byte[]? q = null;
                lock (numeros) { cual = r.ReceivedBytes < 20 ? -1 : numeros.FindIndex(n => n.AsSpan(8, 12).SequenceEqual(b.AsSpan(8, 12))); if (cual >= 0) q = numeros[cual]; }
                if (q is null || !contestados.Add(cual)) continue;
                for (int i = 20; i + 12 <= r.ReceivedBytes;)
                {
                    int tipo = b[i] << 8 | b[i + 1], largo = b[i + 2] << 8 | b[i + 3];
                    if (tipo == 0x20 && b[i + 5] == 1)
                    {
                        var d = b[(i + 8)..(i + 12)]; for (int z = 0; z < 4; z++) d[z] ^= q[4 + z];
                        vistas.Add(new IPEndPoint(new IPAddress(d), (b[i + 6] << 8 | b[i + 7]) ^ 0x2112)); break;
                    }
                    i += 4 + largo + (-largo & 3);
                }
                if (vistas.Count == 2) limite.CancelAfter(250);   // two answers are enough to compare; a third gets a moment more
            }
        }
        catch (OperationCanceledException) when (!fin.IsCancellationRequested) { }
        limite.Cancel(); await Task.WhenAll(envios);
        if (vistas.Count == 0) return;
        Cambia = vistas.Select(v => v.Port).Distinct().Count() > 1;
        if (!Entradas.Any(e => e.Direccion.Equals(vistas[0]))) Entradas.Add(new("publica", vistas[0]));
    }

    // Finds a way to the other side and leaves the tunnel ready. Throws IOException when there is none.
    internal async Task Abre(CodigoDirecto codigo, Carta otra, string miNumero, bool soyInvitado, CancellationToken token)
    {
        invitado = soyInvitado; suyas = otra.Entradas;
        Llaves(codigo, otra.Publica, soyInvitado ? miNumero : otra.Yo, soyInvitado ? otra.Yo : miNumero);
        Oye(s4); if (s6 is not null) Oye(s6);
        using var limite = CancellationTokenSource.CreateLinkedTokenSource(fin.Token, token);
        limite.CancelAfter(20000);
        var reloj = Stopwatch.StartNew(); int vuelta = 0;
        var publica = suyas.FirstOrDefault(e => e.Tipo == "publica")?.Direccion;
        try
        {
            while (!listo.Task.IsCompleted)
            {
                bool nada; lock (gate) nada = caminos.Count == 0;
                foreach (var e in suyas) if (Para(e.Direccion) is { } por) Manda(por, e.Direccion, Toca, default);
                if (nada && publica is not null && Cambia != otra.Cambia && reloj.ElapsedMilliseconds > 2500)
                {
                    if (Cambia)
                    {
                        if (abanico.Count == 0) for (int i = 0; i < Puertas; i++) { Socket s; try { s = Nuevo(AddressFamily.InterNetwork); } catch (SocketException) { break; } lock (gate) abanico.Add(s); Oye(s); }
                        if (vuelta++ % 10 == 0) foreach (var s in abanico) Manda(s, publica, Toca, default);
                    }
                    else for (int i = 0; i < TirosPorVuelta; i++) Manda(s4, new IPEndPoint(publica.Address, RandomNumberGenerator.GetInt32(1024, 65536)), Toca, default);
                }
                if (invitado) Elegir();
                await Task.WhenAny(listo.Task, Task.Delay(nada ? 150 : 50, limite.Token));
                limite.Token.ThrowIfCancellationRequested();
            }
        }
        catch (OperationCanceledException) when (!token.IsCancellationRequested && !fin.IsCancellationRequested)
        { throw new IOException("The two connections could not reach each other directly."); }
        abierto = true; oido = Environment.TickCount64;
        lock (gate) { foreach (var s in abanico.Where(s => s != camino!.Value.Por).ToArray()) { abanico.Remove(s); s.Dispose(); } }
        _ = Task.Run(Cuida);
    }
    Socket? Para(IPEndPoint d) => d.AddressFamily == AddressFamily.InterNetwork ? s4 : s6;

    // The guest picks: the best path that answered, a moment after the first one did.
    void Elegir()
    {
        (Socket Por, IPEndPoint Hacia, long Cuando) c;
        lock (gate)
        {
            if (caminos.Count == 0 || Environment.TickCount64 - caminos.Values.Min(c => c.Cuando) < 200) return;
            var mejor = new[] { "casa", "IPv6", "publica" }.FirstOrDefault(caminos.ContainsKey) ?? caminos.Keys.First();
            c = caminos[mejor]; camino = (c.Por, c.Hacia); Nombra(mejor, c.Hacia);
        }
        Manda(c.Por, c.Hacia, Elige, default);
    }
    void Nombra(string tipo, IPEndPoint hacia) { Camino = tipo; EnCasa = Bridge.UdpmViewerPlace.IsPrivate(hacia.Address) && tipo == "casa"; }

    // One key per direction, from both sides' one-use keys and the code: someone who learns the code later cannot open an old session.
    void Llaves(CodigoDirecto codigo, byte[] publica, string numeroInvitado, string numeroDueno)
    {
        using var suya = ECDiffieHellman.Create();
        try { suya.ImportSubjectPublicKeyInfo(publica, out _); }
        catch (CryptographicException) { throw new IOException("Invalid key."); }
        if (suya.KeySize != 256) throw new IOException("Invalid key.");
        var comun = efimera.DeriveRawSecretAgreement(suya.PublicKey);
        var k = HKDF.DeriveKey(HashAlgorithmName.SHA256, [.. comun, .. codigo.Clave], 64, Encoding.ASCII.GetBytes(numeroInvitado + numeroDueno), "OQB directo sesion 1"u8.ToArray());
        CryptographicOperations.ZeroMemory(comun);
        manda = new AesGcm(k.AsSpan(invitado ? 0 : 32, 32), 16); recibe = new AesGcm(k.AsSpan(invitado ? 32 : 0, 32), 16);
        CryptographicOperations.ZeroMemory(k);
    }

    // Wire format: 8-byte counter, sealed [type][body], 16-byte tag.
    bool Manda(Socket por, IPEndPoint hacia, byte tipo, ReadOnlySpan<byte> cuerpo)
    {
        Span<byte> claro = stackalloc byte[1 + cuerpo.Length]; claro[0] = tipo; cuerpo.CopyTo(claro[1..]);
        Span<byte> paquete = stackalloc byte[8 + claro.Length + 16]; Span<byte> nonce = stackalloc byte[12]; nonce.Clear();
        lock (mandaTurno)
        {
            if (manda is null || cerrando == 2) return false;
            BinaryPrimitives.WriteUInt64LittleEndian(paquete, (ulong)++cuentaManda); paquete[..8].CopyTo(nonce[4..]);
            manda.Encrypt(nonce, claro, paquete.Slice(8, claro.Length), paquete[(8 + claro.Length)..]);
        }
        try { por.SendTo(paquete, SocketFlags.None, hacia); return true; }
        catch (Exception ex) when (ex is SocketException or ObjectDisposedException) { return false; }
    }
    bool Manda(byte tipo, ReadOnlySpan<byte> cuerpo) { (Socket Por, IPEndPoint Hacia)? c; lock (gate) c = camino; return c is { } v && Manda(v.Por, v.Hacia, tipo, cuerpo); }
    internal void MandaDatagrama(ReadOnlySpan<byte> datos) { if (abierto && datos.Length <= 1440) Manda(Datagrama, datos); }

    void Oye(Socket s) => _ = Task.Run(async () =>
    {
        var b = new byte[2048]; EndPoint cualquiera = new IPEndPoint(s.AddressFamily == AddressFamily.InterNetwork ? IPAddress.Any : IPAddress.IPv6Any, 0);
        while (!fin.IsCancellationRequested)
        {
            SocketReceiveFromResult r;
            try { r = await s.ReceiveFromAsync(b, SocketFlags.None, cualquiera, fin.Token).ConfigureAwait(false); }
            catch (SocketException ex) when (ex.SocketErrorCode is not SocketError.OperationAborted and not SocketError.Interrupted) { continue; }
            catch (Exception) { return; }
            try { Trata(s, (IPEndPoint)r.RemoteEndPoint, b.AsSpan(0, r.ReceivedBytes)); }
            catch (Exception ex) { Program.DebugLog("direct: " + ex.Message); }
        }
    });
    void Trata(Socket por, IPEndPoint de, ReadOnlySpan<byte> paquete)
    {
        if (paquete.Length is < 25 or > 1600) return;
        ulong cuenta = BinaryPrimitives.ReadUInt64LittleEndian(paquete);
        Span<byte> claro = stackalloc byte[paquete.Length - 24], nonce = stackalloc byte[12]; nonce.Clear(); paquete[..8].CopyTo(nonce[4..]);
        byte tipo; bool nuevo;
        lock (gate)
        {
            if (recibe is null || cerrando == 2) return;
            try { recibe.Decrypt(nonce, paquete.Slice(8, claro.Length), paquete[^16..], claro); } catch (CryptographicException) { return; }
            if (!Estrena(cuenta, out nuevo)) return;
            oido = Environment.TickCount64; tipo = claro[0];
            // The other side's router may move it to another port in mid-session: follow the newest authentic packet.
            if (abierto && nuevo && camino is { } c && (c.Por != por || !c.Hacia.Equals(de)) && tipo != Toca && tipo != Responde) camino = (por, de);
        }
        var cuerpo = claro[1..];
        switch (tipo)
        {
            case Toca:
                Manda(por, de, Responde, default);
                if (!abierto && !suyas.Any(e => e.Direccion.Equals(de))) Manda(por, de, Toca, default);   // an address that was not in the letter
                break;
            case Responde:
                lock (gate)
                {
                    string nombre = por != s4 && por != s6 ? "abanico" : suyas.FirstOrDefault(e => e.Direccion.Equals(de))?.Tipo ?? "nueva";
                    caminos.TryAdd(nombre, (por, de, Environment.TickCount64));
                }
                break;
            case Elige:
                if (invitado) { listo.TrySetResult(); break; }
                lock (gate) { camino = (por, de); Nombra(suyas.FirstOrDefault(e => e.Direccion.Equals(de))?.Tipo ?? "nueva", de); }
                Manda(por, de, Elige, default); listo.TrySetResult();
                break;
            case Datagrama: LlegaDatagrama?.Invoke(cuerpo.ToArray()); break;
            case Tramo: LlegaTramo(cuerpo); break;
            case Recibido: LlegaRecibido(cuerpo); break;
            case Cierra: Termina(); break;
        }
    }
    // Each counter is accepted once; anything older than the window is refused.
    bool Estrena(ulong cuenta, out bool nuevo)
    {
        nuevo = cuenta > mayor;
        if (nuevo)
        {
            if (cuenta - mayor >= Repeticiones) Array.Clear(vistos);
            else for (ulong i = mayor + 1; i <= cuenta; i++) vistos[i % Repeticiones / 64] &= ~(1UL << (int)(i % 64));
            mayor = cuenta;
        }
        else if (mayor - cuenta >= Repeticiones) return false;
        ref ulong casilla = ref vistos[cuenta % Repeticiones / 64]; ulong marca = 1UL << (int)(cuenta % 64);
        if ((casilla & marca) != 0) return false;
        casilla |= marca; return true;
    }

    // ---- The reliable stream: numbered pieces, acknowledged with a map of what arrived after the first gap. ----
    sealed class Pieza { internal byte[] Datos = []; internal long Enviada; internal int Veces; }
    readonly SortedDictionary<uint, Pieza> enVuelo = new();
    readonly Dictionary<uint, byte[]> adelantadas = new();
    readonly Channel<byte[]> entrantes = Channel.CreateUnbounded<byte[]>(new UnboundedChannelOptions { SingleReader = true });
    readonly object corriente = new();
    uint siguienteManda, siguienteRecibe; int sinLeer;
    double ventana = 48, umbral = 1024, srtt = 100, varia = 50; double rttMinimo = 1000; int suVentana = VentanaRecibe; long ultimoRecorte, cuentaDesde; int llegaron, perdidas;
    TaskCompletionSource hueco = new(TaskCreationOptions.RunContinuationsAsynchronously);
    static long Ahora => Stopwatch.GetTimestamp();
    static double Ms(long desde) => Stopwatch.GetElapsedTime(desde).TotalMilliseconds;

    internal async Task Escribe(ReadOnlyMemory<byte> datos, CancellationToken token)
    {
        while (datos.Length > 0)
        {
            Task espera; uint numero = 0; Pieza? p = null;
            lock (corriente)
            {
                espera = hueco.Task;
                if (enVuelo.Count < Math.Min((int)ventana, suVentana))
                {
                    int n = Math.Min(Trozo, datos.Length); p = new Pieza { Datos = datos[..n].ToArray(), Enviada = Ahora, Veces = 1 };
                    numero = siguienteManda++; enVuelo.Add(numero, p); datos = datos[n..];
                }
            }
            if (p is not null) MandaTramo(numero, p); else await espera.WaitAsync(token);
        }
    }
    void MandaTramo(uint numero, Pieza p)
    {
        Span<byte> b = stackalloc byte[4 + p.Datos.Length]; BinaryPrimitives.WriteUInt32LittleEndian(b, numero); p.Datos.CopyTo(b[4..]); Manda(Tramo, b);
    }
    // The next bytes in order; null when the tunnel closed.
    internal async ValueTask<byte[]?> Lee(CancellationToken token)
    {
        while (await entrantes.Reader.WaitToReadAsync(token))
            if (entrantes.Reader.TryRead(out var b)) { lock (corriente) sinLeer--; return b; }
        return null;
    }
    void LlegaTramo(ReadOnlySpan<byte> cuerpo)
    {
        if (cuerpo.Length is < 5 or > 4 + Trozo) return;
        uint n = BinaryPrimitives.ReadUInt32LittleEndian(cuerpo); Span<byte> aviso = stackalloc byte[4 + 2 + 32]; aviso.Clear();
        lock (corriente)
        {
            uint lejos = unchecked(n - siguienteRecibe);
            if (lejos < VentanaRecibe && sinLeer + adelantadas.Count < VentanaRecibe) adelantadas.TryAdd(n, cuerpo[4..].ToArray());
            while (adelantadas.Remove(siguienteRecibe, out var d)) { siguienteRecibe++; sinLeer++; entrantes.Writer.TryWrite(d); }
            BinaryPrimitives.WriteUInt32LittleEndian(aviso, siguienteRecibe);
            BinaryPrimitives.WriteUInt16LittleEndian(aviso[4..], (ushort)Math.Max(1, VentanaRecibe - sinLeer - adelantadas.Count));
            foreach (var k in adelantadas.Keys) { uint i = unchecked(k - siguienteRecibe - 1); if (i < 256) aviso[(int)(6 + i / 8)] |= (byte)(1 << (int)(i % 8)); }
        }
        Manda(Recibido, aviso);
    }
    void LlegaRecibido(ReadOnlySpan<byte> cuerpo)
    {
        if (cuerpo.Length != 38) return;
        uint hasta = BinaryPrimitives.ReadUInt32LittleEndian(cuerpo); var otraVez = new List<(uint, Pieza)>(); TaskCompletionSource? abre = null;
        lock (corriente)
        {
            suVentana = Math.Max((int)BinaryPrimitives.ReadUInt16LittleEndian(cuerpo[4..]), 1);
            int antes = enVuelo.Count; uint masAlla = hasta; var salen = new List<uint>();
            foreach (var (n, p) in enVuelo)
            {
                int d = unchecked((int)(n - hasta)); if (d > 256) break; bool llego = d < 0 || d > 0 && d <= 256 && (cuerpo[6 + (d - 1) / 8] & 1 << (d - 1) % 8) != 0;
                if (!llego) continue;
                salen.Add(n); if (d > 0) masAlla = n;
                if (p.Veces == 1 && rttMinimo >= 1000) { srtt = rttMinimo = Ms(p.Enviada); varia = srtt / 2; }
                else if (p.Veces == 1) { double r = Ms(p.Enviada); varia = varia * .75 + Math.Abs(srtt - r) * .25; srtt = srtt * .875 + r * .125; rttMinimo = Math.Min(rttMinimo + .002, r); }
            }
            foreach (var n in salen) enVuelo.Remove(n);
            // Lost: three newer pieces arrived and it had time to arrive too (packets may overtake each other).
            foreach (var (n, p) in enVuelo)
                if (unchecked((int)(masAlla - n)) >= 3 && Ms(p.Enviada) > srtt * 1.25 + 4) { p.Enviada = Ahora; p.Veces++; otraVez.Add((n, p)); }
            // Wi-Fi and mobile networks lose a few packets without being full. Slow down only when many are lost or the delay is growing,
            // which is when the connection really has no more room; otherwise a heavy picture would starve on a good connection.
            llegaron += salen.Count; perdidas += otraVez.Count;
            if (cuentaDesde == 0 || Ms(cuentaDesde) > Math.Max(srtt * 4, 200)) { cuentaDesde = Ahora; llegaron = perdidas = 0; }
            bool lleno = perdidas >= 6 && perdidas > llegaron * .06 || srtt > rttMinimo * 1.5 + 40;
            if (lleno && antes > enVuelo.Count) Recorta(.75);
            else if (antes > enVuelo.Count) ventana = Math.Min(ventana + (ventana < umbral ? antes - enVuelo.Count : (antes - enVuelo.Count) / ventana), 1024);
            if (enVuelo.Count < antes) { abre = hueco; hueco = new(TaskCreationOptions.RunContinuationsAsynchronously); }
        }
        foreach (var (n, p) in otraVez) MandaTramo(n, p);
        abre?.TrySetResult();
    }
    void Recorta(double a) { if (ultimoRecorte != 0 && Ms(ultimoRecorte) < srtt) return; ultimoRecorte = Ahora; ventana = Math.Max(16, ventana * a); umbral = ventana; }

    // Sends again what got no answer in time, keeps both routers open, and notices when the other side is gone.
    async Task Cuida()
    {
        long latido = 0;
        try
        {
            while (!fin.IsCancellationRequested)
            {
                await Task.Delay(10, fin.Token).ConfigureAwait(false);
                var otraVez = new List<(uint, Pieza)>();
                lock (corriente)
                {
                    double plazo = Math.Clamp(Math.Max(srtt + 4 * varia, srtt * 1.25 + 30), 60, 1000);
                    foreach (var (n, p) in enVuelo)
                    {
                        if (Ms(p.Enviada) < plazo * Math.Min(1 << (p.Veces - 1), 8)) continue;
                        p.Enviada = Ahora; p.Veces++; otraVez.Add((n, p)); if (otraVez.Count == 16) break;
                    }
                    if (otraVez.Count >= 8) Recorta(.5);
                }
                foreach (var (n, p) in otraVez) MandaTramo(n, p);
                long t = Environment.TickCount64;
                if (t - latido >= 1000) { latido = t; Manda(Latido, default); }
                if (t - Interlocked.Read(ref oido) > Silencio) { Program.DebugLog("direct: the other side went silent"); Termina(); }
            }
        }
        catch (OperationCanceledException) { }
    }
    // Waits until the other side has everything that was written.
    internal async Task Vacia(int milisegundos)
    {
        for (long hasta = Environment.TickCount64 + milisegundos; Environment.TickCount64 < hasta && !fin.IsCancellationRequested;) { lock (corriente) if (enVuelo.Count == 0) return; await Task.Delay(10); }
    }
    void Termina() { listo.TrySetException(new IOException("The other side closed the connection.")); _ = listo.Task.Exception; entrantes.Writer.TryComplete(); try { fin.Cancel(); } catch (ObjectDisposedException) { } }
    public async ValueTask DisposeAsync()
    {
        if (Interlocked.CompareExchange(ref cerrando, 1, 0) != 0) return;
        if (abierto) for (int i = 0; i < 3; i++) { Manda(Cierra, default); await Task.Delay(15); }
        Termina();
        lock (mandaTurno) lock (gate) { cerrando = 2; manda?.Dispose(); recibe?.Dispose(); }
        s4.Dispose(); s6?.Dispose(); lock (gate) foreach (var s in abanico) s.Dispose();
        efimera.Dispose();
    }
}
