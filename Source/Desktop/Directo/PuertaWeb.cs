// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;

namespace NxRemotePlay.Client.Directo;

// What a browser sends in its sealed letter: its WebRTC offer and, when it opened many connections at once (`Claves`: user -> password
// of each), all of them. `Deja` is an earlier attempt of the same page that this one replaces.
internal sealed record OfertaWeb(string Yo, string Deja, string Sdp, IReadOnlyDictionary<string, string> Claves);

// The outside door of one browser guest. The WebRTC library only talks to this computer (127.0.0.1); this passes its packets to and
// from the internet through sockets whose outside address is known, and opens the router from the inside: a home router only lets in
// packets from an address something was sent to. It never reads the packets, which WebRTC encrypts itself (DTLS-SRTP).
//
// A phone on mobile data uses another, unknown port for every destination. Its page then opens many connections at once and this
// tries random ports of the phone's address until one matches; the first connection that gets through is the one used.
internal sealed class PuertaWeb : IAsyncDisposable
{
    const int TirosPorVuelta = 100, Vuelta = 200, MaxLados = 32;
    readonly Tunel mirada;
    readonly CancellationTokenSource fin;
    readonly object gate = new();
    readonly Dictionary<IPEndPoint, Socket> lados = new();
    readonly Dictionary<int, IPEndPoint> lejos = new();
    readonly List<Task> tareas = new();
    IPEndPoint interior = new(IPAddress.Loopback, 9);
    string usuario = ""; string? elegida;
    IReadOnlyDictionary<string, string> claves = new Dictionary<string, string>();
    Action<string, string>? alElegir;
    bool cerrada;

    PuertaWeb(Tunel mirada, CancellationToken token) { this.mirada = mirada; fin = CancellationTokenSource.CreateLinkedTokenSource(token); }
    internal static async Task<PuertaWeb> Prepara(CancellationToken token) => new(await Tunel.Prepara(token), token);

    static readonly Regex Candidata = new(@"^a=candidate:\S+ 1 udp \d+ (\S+) (\d+) typ (\w+)", RegexOptions.Multiline | RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    static string SinDirecciones(string sdp) => string.Concat(sdp.Replace("\r\n", "\n").Split('\n')
        .Where(l => l.Length > 0 && !l.StartsWith("a=candidate", StringComparison.Ordinal) && !l.StartsWith("a=end-of-candidates", StringComparison.Ordinal)).Select(l => l + "\r\n"));
    // The offer without addresses: the library must wait for this door instead of trying them itself.
    internal static string Oferta(OfertaWeb o) => SinDirecciones(o.Sdp);
    // The library's answer, with this door's addresses in place of its own.
    internal string Respuesta(string sdp, bool muchas)
    {
        var texto = new StringBuilder(); bool puestas = false; int secciones = 0;
        void Pon()
        {
            if (puestas || secciones == 0) return;
            puestas = true; int n = 0;
            foreach (var e in mirada.Entradas)
            {
                bool publica = e.Tipo == "publica";
                if (muchas && !publica) continue;
                texto.Append($"a=candidate:{++n} 1 udp {(publica ? 1694498815 : 2130706431 - n)} {e.Direccion.Address} {e.Direccion.Port} typ {(publica ? "srflx raddr 0.0.0.0 rport 0" : "host")} generation 0\r\n");
            }
            texto.Append("a=end-of-candidates\r\n");
        }
        foreach (var linea in SinDirecciones(sdp).Split("\r\n", StringSplitOptions.RemoveEmptyEntries))
        {
            if (linea.StartsWith("m=", StringComparison.Ordinal)) { Pon(); secciones++; }
            texto.Append(linea).Append("\r\n");
        }
        Pon();
        return texto.ToString();
    }
    // The guest's address behind one of this door's own.
    internal IPEndPoint? Lejos(IPEndPoint dentro) { lock (gate) return lejos.GetValueOrDefault(dentro.Port); }

    // The guest is on this same network: a home address, or this network's own IPv6 (its first half is the network).
    internal bool EnCasa(IPEndPoint dentro) => Lejos(dentro)?.Address is { } a && (Bridge.UdpmViewerPlace.IsPrivate(a)
        || a.AddressFamily == AddressFamily.InterNetworkV6 && mirada.Entradas.Any(e => e.Tipo == "IPv6" && e.Direccion.Address.GetAddressBytes().AsSpan(0, 8).SequenceEqual(a.GetAddressBytes().AsSpan(0, 8))));

    // `puerto`: where the library listens; `usuario`: its ICE user. `alElegir` tells which of the page's connections got through.
    internal void Abre(OfertaWeb oferta, int puerto, string usuario, Action<string, string> alElegir)
    {
        interior = new IPEndPoint(IPAddress.Loopback, puerto); this.usuario = usuario; claves = oferta.Claves; this.alElegir = alElegir;
        lock (gate)
        {
            tareas.Add(Task.Run(() => Oye(mirada.Por4))); if (mirada.Por6 is { } s6) tareas.Add(Task.Run(() => Oye(s6)));
            tareas.Add(Task.Run(() => Abriendo(oferta)));
        }
    }
    async Task Abriendo(OfertaWeb oferta)
    {
        var hacia = new List<IPEndPoint>();
        foreach (Match m in Candidata.Matches(oferta.Sdp))
            if (IPAddress.TryParse(m.Groups[1].Value, out var ip) && int.TryParse(m.Groups[2].Value, out int p) && p is > 0 and <= 65535 && Vale(ip) && hacia.Count < 12)
                if (new IPEndPoint(ip, p) is var e && !hacia.Contains(e)) hacia.Add(e);
        // Mobile networks: every port of the guest's public address, in random order and never twice.
        var publicas = oferta.Claves.Count > 1 ? hacia.Where(e => e.AddressFamily == AddressFamily.InterNetwork && !Bridge.UdpmViewerPlace.IsPrivate(e.Address)).Select(e => e.Address).Distinct().Take(2).ToArray() : [];
        var puertos = publicas.Length == 0 ? [] : Enumerable.Range(1024, 65536 - 1024).ToArray(); RandomNumberGenerator.Shuffle(puertos.AsSpan());
        int siguiente = 0; long desde = Environment.TickCount64;
        // A STUN "indication": valid, asks for nothing, and browsers ignore it.
        var toque = new byte[20]; toque[1] = 0x11; BinaryPrimitives.WriteUInt32BigEndian(toque.AsSpan(4), 0x2112A442);
        try
        {
            while (Environment.TickCount64 - desde < 25000)
            {
                lock (gate) if (elegida is not null && Environment.TickCount64 - desde > 4000) return;
                RandomNumberGenerator.Fill(toque.AsSpan(8));
                foreach (var e in hacia) Lanza(e, toque);
                bool tirar; lock (gate) tirar = elegida is null;
                if (tirar) foreach (var ip in publicas)
                    for (int i = 0; i < TirosPorVuelta / publicas.Length && siguiente < puertos.Length * publicas.Length; i++) Lanza(new IPEndPoint(ip, puertos[siguiente++ % puertos.Length]), toque);
                await Task.Delay(Vuelta, fin.Token);
            }
        }
        catch (OperationCanceledException) { }
    }
    static bool Vale(IPAddress ip) => !IPAddress.IsLoopback(ip) && !ip.IsIPv6Multicast && !ip.IsIPv6LinkLocal && !ip.Equals(IPAddress.Any) && !ip.Equals(IPAddress.IPv6Any)
        && !(ip.GetAddressBytes() is { Length: 4 } b && (b[0] == 0 || b[0] >= 224));
    void Lanza(IPEndPoint hacia, ReadOnlySpan<byte> datos)
    {
        if ((hacia.AddressFamily == AddressFamily.InterNetwork ? mirada.Por4 : mirada.Por6) is { } s) Manda(s, datos, hacia);
    }
    static void Manda(Socket s, ReadOnlySpan<byte> datos, IPEndPoint hacia)
    {
        try { s.SendTo(datos, SocketFlags.None, hacia); } catch (Exception ex) when (ex is SocketException or ObjectDisposedException) { }
    }
    async Task Oye(Socket fuera)
    {
        var b = new byte[2048]; var nadie = new IPEndPoint(fuera.AddressFamily == AddressFamily.InterNetwork ? IPAddress.Any : IPAddress.IPv6Any, 0);
        while (!fin.IsCancellationRequested)
        {
            SocketReceiveFromResult r;
            try { r = await fuera.ReceiveFromAsync(b, SocketFlags.None, nadie, fin.Token); }
            catch (SocketException) { continue; }
            catch (Exception ex) when (ex is OperationCanceledException or ObjectDisposedException) { return; }
            var de = (IPEndPoint)r.RemoteEndPoint; Socket? lado;
            lock (gate) lados.TryGetValue(de, out lado);
            if (lado is null && (lado = Deja(fuera, de, b.AsSpan(0, r.ReceivedBytes))) is null) continue;
            Manda(lado, b.AsSpan(0, r.ReceivedBytes), interior);
        }
    }
    // A new address gets in only with a WebRTC check that names this session's user, which was sent sealed with the code.
    Socket? Deja(Socket fuera, IPEndPoint de, ReadOnlySpan<byte> d)
    {
        if (Usuario(d) is not { } par) return null;
        int dos = par.IndexOf(':'); if (dos < 1 || par[..dos] != usuario) return null;
        string suyo = par[(dos + 1)..];
        if (!claves.TryGetValue(suyo, out var clave)) return null;
        lock (gate)
        {
            if (cerrada || lados.Count >= MaxLados || elegida is not null && elegida != suyo) return null;
            if (elegida is null) { elegida = suyo; alElegir?.Invoke(suyo, clave); Program.DebugLog("direct: browser reached from " + de.AddressFamily); }
            var s = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp) { ReceiveBufferSize = 1 << 20, SendBufferSize = 1 << 20 };
            if (OperatingSystem.IsWindows()) s.IOControl(-1744830452, new byte[] { 0, 0, 0, 0 }, null);
            s.Bind(new IPEndPoint(IPAddress.Loopback, 0));
            lados[de] = s; lejos[((IPEndPoint)s.LocalEndPoint!).Port] = de;
            tareas.Add(Task.Run(() => Vuelve(s, fuera, de)));
            return s;
        }
    }
    async Task Vuelve(Socket lado, Socket fuera, IPEndPoint hacia)
    {
        var b = new byte[2048];
        while (!fin.IsCancellationRequested)
        {
            SocketReceiveFromResult r;
            try { r = await lado.ReceiveFromAsync(b, SocketFlags.None, new IPEndPoint(IPAddress.Loopback, 0), fin.Token); }
            catch (SocketException) { continue; }
            catch (Exception ex) when (ex is OperationCanceledException or ObjectDisposedException) { return; }
            if (r.RemoteEndPoint.Equals(interior)) Manda(fuera, b.AsSpan(0, r.ReceivedBytes), hacia);
        }
    }
    // The user name of a STUN binding request; null for anything else.
    internal static string? Usuario(ReadOnlySpan<byte> d)
    {
        if (d.Length < 24 || d[0] != 0 || d[1] != 1 || BinaryPrimitives.ReadUInt32BigEndian(d[4..]) != 0x2112A442) return null;
        for (int i = 20; i + 4 <= d.Length;)
        {
            int tipo = BinaryPrimitives.ReadUInt16BigEndian(d[i..]), largo = BinaryPrimitives.ReadUInt16BigEndian(d[(i + 2)..]);
            if (i + 4 + largo > d.Length) return null;
            if (tipo == 6) return Encoding.UTF8.GetString(d.Slice(i + 4, largo));
            i += 4 + largo + (-largo & 3);
        }
        return null;
    }
    public async ValueTask DisposeAsync()
    {
        Task[] todas; lock (gate) { if (cerrada) return; cerrada = true; todas = [.. tareas]; }
        fin.Cancel(); await Task.WhenAll(todas);
        lock (gate) foreach (var s in lados.Values) s.Dispose();
        await mirada.DisposeAsync(); fin.Dispose();
    }
}
