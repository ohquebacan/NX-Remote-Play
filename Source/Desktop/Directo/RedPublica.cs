using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.WebSockets;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace NxRemotePlay.Client.Directo;

// A public network that passes short sealed letters between two apps that share a code. It belongs to neither of them nor to this
// project, and it only ever sees a mailbox name derived from the code and ciphertext (CodigoDirecto). No game data goes through it.
internal abstract class RedPublica(string url) : IDisposable
{
    internal string Nombre { get; } = new Uri(url).Host;
    protected readonly Uri Destino = new(url);
    protected readonly ClientWebSocket Socket = new();
    readonly SemaphoreSlim turno = new(1);
    internal Action<byte[]>? Llega;

    protected async Task Envia(byte[] datos, bool texto, CancellationToken token)
    {
        await turno.WaitAsync(token);
        try { await Socket.SendAsync(datos, texto ? WebSocketMessageType.Text : WebSocketMessageType.Binary, true, token); }
        finally { turno.Release(); }
    }
    protected async Task<byte[]?> Lee(CancellationToken token)
    {
        using var todo = new MemoryStream();
        var parte = new byte[8192];
        while (true)
        {
            var r = await Socket.ReceiveAsync(parte, token);
            if (r.MessageType == WebSocketMessageType.Close) return null;
            todo.Write(parte, 0, r.Count);
            if (todo.Length > 1 << 18) throw new IOException("Oversized message.");
            if (r.EndOfMessage) return todo.ToArray();
        }
    }
    // Connects, subscribes to the mailbox, calls `lista` once letters can arrive, and reads until the network ends the connection.
    internal abstract Task Atiende(string buzon, Action lista, CancellationToken token);
    internal abstract Task Publica(string buzon, byte[] carta, CancellationToken token);
    public void Dispose() { Socket.Dispose(); turno.Dispose(); }

    internal static readonly string[] Conocidas =
    {
        "nostr+wss://nos.lol", "nostr+wss://relay.primal.net", "nostr+wss://offchain.pub", "nostr+wss://nostr.mom", "nostr+wss://relay.damus.io",
        "mqtt+wss://broker.emqx.io:8084/mqtt", "mqtt+wss://broker.hivemq.com:8884/mqtt", "mqtt+wss://test.mosquitto.org:8081/mqtt",
    };
    internal static RedPublica Crea(string direccion, FirmaNostr firma) =>
        direccion.StartsWith("nostr+", StringComparison.Ordinal) ? new RedNostr(direccion[6..], firma)
        : direccion.StartsWith("mqtt+", StringComparison.Ordinal) ? new RedMqtt(direccion[5..])
        : throw new ArgumentException("Unknown network: " + direccion);
}

// MQTT 3.1.1 over WebSocket: the few packets a mailbox needs.
internal sealed class RedMqtt(string url) : RedPublica(url)
{
    static byte[] Texto(string s) { var b = Encoding.UTF8.GetBytes(s); return [(byte)(b.Length >> 8), (byte)b.Length, .. b]; }
    static byte[] Paquete(byte tipo, byte[] cuerpo)
    {
        var salida = new List<byte>(cuerpo.Length + 5) { tipo };
        int n = cuerpo.Length;
        do { int d = n % 128; n /= 128; salida.Add((byte)(n > 0 ? d | 128 : d)); } while (n > 0);
        salida.AddRange(cuerpo);
        return salida.ToArray();
    }
    static string Tema(string buzon) => "oqbdirecto/" + buzon;

    internal override async Task Atiende(string buzon, Action lista, CancellationToken token)
    {
        Socket.Options.AddSubProtocol("mqtt");
        await Socket.ConnectAsync(Destino, token);
        await Envia(Paquete(0x10, [.. Texto("MQTT"), 4, 2, 0, 60, .. Texto("o" + Convert.ToHexString(RandomNumberGenerator.GetBytes(10)))]), false, token);
        using var vivo = CancellationTokenSource.CreateLinkedTokenSource(token);
        var latido = Late(vivo.Token);
        try
        {
            var junto = new List<byte>();
            while (await Lee(token) is { } parte)
            {
                junto.AddRange(parte);
                while (Saca(junto, out int tipo, out var p))
                {
                    if (tipo == 2)
                    {
                        if (p.Length < 2 || p[1] != 0) throw new IOException("The network refused the connection.");
                        await Envia(Paquete(0x82, [0, 1, .. Texto(Tema(buzon)), 0]), false, token);
                    }
                    else if (tipo == 9) { if (p.Length < 3 || p[2] == 0x80) throw new IOException("The network refused the mailbox."); lista(); }
                    else if (tipo == 3 && p.Length >= 2 && 2 + (p[0] << 8 | p[1]) is var inicio && inicio <= p.Length) Llega?.Invoke(p[inicio..]);
                }
            }
        }
        finally { vivo.Cancel(); try { await latido; } catch (Exception) { } }
    }
    static bool Saca(List<byte> junto, out int tipo, out byte[] cuerpo)
    {
        tipo = 0; cuerpo = [];
        int largo = 0, factor = 1, i = 1;
        while (true)
        {
            if (i >= junto.Count) return false;
            if (i > 4) throw new IOException("Invalid packet.");
            byte b = junto[i++]; largo += (b & 127) * factor; factor *= 128;
            if ((b & 128) == 0) break;
        }
        if (junto.Count < i + largo) return false;
        tipo = junto[0] >> 4; cuerpo = junto.GetRange(i, largo).ToArray();
        junto.RemoveRange(0, i + largo);
        return true;
    }
    async Task Late(CancellationToken token) { while (true) { await Task.Delay(25000, token); await Envia([0xC0, 0], false, token); } }
    internal override Task Publica(string buzon, byte[] carta, CancellationToken token) => Envia(Paquete(0x30, [.. Texto(Tema(buzon)), .. carta]), false, token);
}

// Nostr: an ephemeral event (relays pass it on and do not keep it), tagged with the mailbox.
internal sealed class RedNostr(string url, FirmaNostr firma) : RedPublica(url)
{
    internal override async Task Atiende(string buzon, Action lista, CancellationToken token)
    {
        await Socket.ConnectAsync(Destino, token);
        await Envia(Encoding.UTF8.GetBytes("[\"REQ\",\"s\",{\"kinds\":[" + FirmaNostr.Clase + "],\"#x\":[\"" + buzon + "\"],\"limit\":0}]"), true, token);   // limit 0: only letters sent from now on
        while (await Lee(token) is { } mensaje)
        {
            JsonDocument leido;
            try { leido = JsonDocument.Parse(mensaje); } catch (JsonException) { continue; }
            using (leido)
            {
                var r = leido.RootElement;
                if (r.ValueKind != JsonValueKind.Array || r.GetArrayLength() < 2 || r[0].ValueKind != JsonValueKind.String) continue;
                string tipo = r[0].GetString()!;
                if (tipo == "EOSE") lista();
                else if (tipo == "CLOSED") throw new IOException("The network closed the mailbox.");
                else if (tipo == "EVENT" && r.GetArrayLength() > 2 && r[2].ValueKind == JsonValueKind.Object && r[2].TryGetProperty("content", out var c) && c.ValueKind == JsonValueKind.String)
                {
                    var carta = new byte[c.GetString()!.Length];
                    if (Convert.TryFromBase64String(c.GetString()!, carta, out int n)) Llega?.Invoke(carta[..n]);
                }
            }
        }
    }
    internal override Task Publica(string buzon, byte[] carta, CancellationToken token) => Envia(firma.Evento(buzon, carta), true, token);
}

// Signs the events with a throwaway key made for this mailbox: it identifies nobody. The same letter goes to every relay, so it is
// signed once. BIP-340 over secp256k1, written with BigInteger because .NET has no Schnorr; the key protects nothing, so its timing does not matter.
internal sealed class FirmaNostr
{
    internal const int Clase = 21877;
    readonly byte[] secreto = RandomNumberGenerator.GetBytes(32);
    readonly string publica;
    readonly object turno = new();
    (byte[] Carta, byte[] Evento)? ultima;
    internal FirmaNostr() => publica = Hex(B(Por(I(secreto)).X));

    internal byte[] Evento(string buzon, byte[] carta)
    {
        lock (turno)
        {
            if (ultima is { } u && ReferenceEquals(u.Carta, carta)) return u.Evento;
            string texto = Convert.ToBase64String(carta), etiquetas = "[[\"x\",\"" + buzon + "\"]]";
            long hora = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            var id = SHA256.HashData(Encoding.UTF8.GetBytes($"[0,\"{publica}\",{hora},{Clase},{etiquetas},\"{texto}\"]"));
            var evento = Encoding.UTF8.GetBytes($"[\"EVENT\",{{\"id\":\"{Hex(id)}\",\"pubkey\":\"{publica}\",\"created_at\":{hora},\"kind\":{Clase},\"tags\":{etiquetas},\"content\":\"{texto}\",\"sig\":\"{Hex(Firma(id, secreto, RandomNumberGenerator.GetBytes(32)))}\"}}]");
            ultima = (carta, evento);
            return evento;
        }
    }

    static string Hex(byte[] b) => Convert.ToHexString(b).ToLowerInvariant();
    static BigInteger H(string s) => BigInteger.Parse("0" + s, System.Globalization.NumberStyles.HexNumber, System.Globalization.CultureInfo.InvariantCulture);
    static readonly BigInteger P = H("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEFFFFFC2F"), N = H("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEBAAEDCE6AF48A03BBFD25E8CD0364141");
    static readonly (BigInteger X, BigInteger Y) G = (H("79BE667EF9DCBBAC55A06295CE870B07029BFCDB2DCE28D959F2815B16F81798"), H("483ADA7726A3C4655DA4FBFC0E1108A8FD17B448A68554199C47D08FFB10D4B8"));
    static BigInteger M(BigInteger a, BigInteger m) { a %= m; return a < 0 ? a + m : a; }
    static (BigInteger X, BigInteger Y)? Suma((BigInteger X, BigInteger Y)? a, (BigInteger X, BigInteger Y)? b)
    {
        if (a is not { } p) return b;
        if (b is not { } q) return a;
        BigInteger l;
        if (p.X == q.X)
        {
            if (p.Y != q.Y) return null;
            l = M(3 * p.X * p.X * BigInteger.ModPow(2 * p.Y, P - 2, P), P);
        }
        else l = M((q.Y - p.Y) * BigInteger.ModPow(M(q.X - p.X, P), P - 2, P), P);
        var x = M(l * l - p.X - q.X, P);
        return (x, M(l * (p.X - x) - p.Y, P));
    }
    static (BigInteger X, BigInteger Y) Por(BigInteger k)
    {
        (BigInteger, BigInteger)? r = null, q = G;
        while (k > 0) { if (!k.IsEven) r = Suma(r, q); q = Suma(q, q); k >>= 1; }
        return r!.Value;
    }
    static byte[] B(BigInteger v) { var b = v.ToByteArray(true, true); var r = new byte[32]; b.CopyTo(r, 32 - b.Length); return r; }
    static BigInteger I(byte[] b) => new(b, true, true);
    static byte[] Etiqueta(string t, params byte[][] d) { var h = SHA256.HashData(Encoding.UTF8.GetBytes(t)); return SHA256.HashData([.. h, .. h, .. d.SelectMany(x => x)]); }
    internal static byte[] Firma(byte[] mensaje, byte[] secreto, byte[] azar)
    {
        var d = I(secreto); var p = Por(d);
        if (!p.Y.IsEven) d = N - d;
        var t = B(d); var a = Etiqueta("BIP0340/aux", azar);
        for (int i = 0; i < 32; i++) t[i] ^= a[i];
        var k = I(Etiqueta("BIP0340/nonce", t, B(p.X), mensaje)) % N; var r = Por(k);
        if (!r.Y.IsEven) k = N - k;
        var e = I(Etiqueta("BIP0340/challenge", B(r.X), B(p.X), mensaje)) % N;
        return [.. B(r.X), .. B((k + e * d) % N)];
    }
}
