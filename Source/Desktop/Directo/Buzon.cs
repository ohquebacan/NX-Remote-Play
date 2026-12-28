// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace NxRemotePlay.Client.Directo;

// What two apps derive from the code (session ID and password): the name of their mailbox and the key that seals the letters. The code
// itself never leaves the computer. The derivation is slow on purpose, so a network cannot try codes against a mailbox name.
// The same steps exist in every platform's standard library (PBKDF2-SHA256, AES-256-GCM, P-256), for the phone and browser versions.
internal sealed class CodigoDirecto
{
    internal readonly string Buzon;
    internal readonly byte[] Clave;
    CodigoDirecto(byte[] k) { Buzon = Convert.ToHexString(k, 0, 16).ToLowerInvariant(); Clave = k[32..]; }
    internal static CodigoDirecto De(string id, string password) =>
        new(Rfc2898DeriveBytes.Pbkdf2(id.Trim().ToUpperInvariant() + password.Trim().ToUpperInvariant(), "OQB Remote Play directo 1"u8, 600000, HashAlgorithmName.SHA256, 64));

    internal byte[] Sella(byte[] datos)
    {
        var salida = new byte[28 + datos.Length];
        RandomNumberGenerator.Fill(salida.AsSpan(0, 12));
        using var a = new AesGcm(Clave, 16);
        a.Encrypt(salida.AsSpan(0, 12), datos, salida.AsSpan(28), salida.AsSpan(12, 16), Encoding.ASCII.GetBytes(Buzon));
        return salida;
    }
    internal byte[]? Abre(byte[] carta)
    {
        if (carta.Length is < 29 or > 49152) return null;
        var salida = new byte[carta.Length - 28];
        try { using var a = new AesGcm(Clave, 16); a.Decrypt(carta.AsSpan(0, 12), carta.AsSpan(28), carta.AsSpan(12, 16), salida, Encoding.ASCII.GetBytes(Buzon)); return salida; }
        catch (CryptographicException) { return null; }
    }
}

// toca = someone with the code wants to join; aqui = the host's answer to that guest; lleno = the host has no place left.
// web = a browser wants to join (Sdp = its WebRTC offer, Claves = user and password of each connection it opened); webaqui = the answer.
internal sealed record Carta(string Tipo, string Yo, string Para, bool Cambia, byte[] Publica, IReadOnlyList<Entrada> Entradas)
{
    internal string Sdp { get; init; } = "";
    internal IReadOnlyDictionary<string, string> Claves { get; init; } = new Dictionary<string, string>();
    const long MargenHora = 15 * 60;   // computers' clocks are not exact; a repeated letter is also refused by its sender's number
    internal static string Numero() => Convert.ToHexString(RandomNumberGenerator.GetBytes(12)).ToLowerInvariant();
    internal byte[] Escribe()
    {
        using var m = new MemoryStream();
        using (var j = new Utf8JsonWriter(m))
        {
            j.WriteStartObject();
            j.WriteNumber("v", 1); j.WriteString("t", Tipo); j.WriteString("yo", Yo); j.WriteString("para", Para);
            j.WriteNumber("hora", DateTimeOffset.UtcNow.ToUnixTimeSeconds()); j.WriteBoolean("cambia", Cambia); j.WriteBase64String("pub", Publica);
            j.WriteStartArray("dir");
            foreach (var e in Entradas) { j.WriteStartArray(); j.WriteStringValue(e.Tipo); j.WriteStringValue(e.Direccion.Address.ToString()); j.WriteNumberValue(e.Direccion.Port); j.WriteEndArray(); }
            j.WriteEndArray(); if (Sdp.Length > 0) j.WriteString("sdp", Sdp); j.WriteEndObject();
        }
        return m.ToArray();
    }
    internal static Carta? Lee(byte[] datos)
    {
        try
        {
            using var d = JsonDocument.Parse(datos); var r = d.RootElement;
            if (r.GetProperty("v").GetInt32() != 1 || Math.Abs(DateTimeOffset.UtcNow.ToUnixTimeSeconds() - r.GetProperty("hora").GetInt64()) > MargenHora) return null;
            var entradas = new List<Entrada>();
            foreach (var e in r.GetProperty("dir").EnumerateArray().Take(8))
                if (IPAddress.TryParse(e[1].GetString(), out var ip) && e[2].GetInt32() is > 0 and <= 65535 and var puerto && !ip.Equals(IPAddress.Any) && !ip.IsIPv6Multicast && !(ip.GetAddressBytes() is { Length: 4 } b && b[0] >= 224))
                    entradas.Add(new Entrada(e[0].GetString() ?? "", new IPEndPoint(ip, puerto)));
            string yo = r.GetProperty("yo").GetString() ?? "";
            if (yo.Length != 24) return null;
            var claves = new Dictionary<string, string>();
            if (r.TryGetProperty("claves", out var cs)) foreach (var c in cs.EnumerateArray().Take(128)) claves[c[0].GetString() ?? ""] = c[1].GetString() ?? "";
            string sdp = r.TryGetProperty("sdp", out var sd) ? sd.GetString() ?? "" : "";
            return new Carta(r.GetProperty("t").GetString() ?? "", yo, r.GetProperty("para").GetString() ?? "", r.GetProperty("cambia").GetBoolean(), r.GetProperty("pub").GetBytesFromBase64(), entradas) { Sdp = sdp, Claves = claves };
        }
        catch (Exception ex) when (ex is JsonException or KeyNotFoundException or InvalidOperationException or FormatException or IndexOutOfRangeException) { return null; }
    }
}
internal sealed record Entrada(string Tipo, IPEndPoint Direccion);

// The same mailbox kept open in several public networks at once. One that fails is tried again later, further and further apart.
internal sealed class Buzon : IAsyncDisposable
{
    readonly CodigoDirecto codigo;
    readonly CancellationTokenSource fin;
    readonly FirmaNostr firma = new();
    readonly object gate = new();
    readonly List<RedPublica> abiertas = new();
    readonly Task[] tareas;
    readonly Action<Buzon, RedPublica, Carta> llega;
    readonly Action<RedPublica>? alAbrir;
    readonly TaskCompletionSource primera = new(TaskCreationOptions.RunContinuationsAsynchronously);
    internal int Abiertas { get { lock (gate) return abiertas.Count; } }
    // Completes when the first network is ready.
    internal Task Lista => primera.Task;

    internal Buzon(CodigoDirecto codigo, string redes, Action<Buzon, RedPublica, Carta> llega, CancellationToken token, Action<RedPublica>? alAbrir = null)
    {
        this.codigo = codigo; this.llega = llega; this.alAbrir = alAbrir;
        fin = CancellationTokenSource.CreateLinkedTokenSource(token);
        var lista = redes.Split(new[] { ',', ' ', ';' }, StringSplitOptions.RemoveEmptyEntries);
        tareas = (lista.Length > 0 ? lista : ListaRedes.Actual.Redes).Select(d => Task.Run(() => Mantiene(d))).ToArray();
    }
    async Task Mantiene(string direccion)
    {
        int espera = 4000;
        while (!fin.IsCancellationRequested)
        {
            RedPublica? red = null; long desde = Environment.TickCount64;
            try
            {
                red = RedPublica.Crea(direccion, firma);
                var esta = red;
                red.Llega = b => { if (codigo.Abre(b) is { } datos && Carta.Lee(datos) is { } carta) llega(this, esta, carta); };
                using var limite = CancellationTokenSource.CreateLinkedTokenSource(fin.Token); limite.CancelAfter(15000);
                await red.Atiende(codigo.Buzon, () =>
                {
                    limite.CancelAfter(Timeout.Infinite);
                    lock (gate) { if (abiertas.Contains(esta)) return; abiertas.Add(esta); }
                    primera.TrySetResult(); alAbrir?.Invoke(esta);
                }, limite.Token);
            }
            catch (ArgumentException ex) { Program.DebugLog("direct: " + ex.Message); return; }
            catch (Exception ex) when (!fin.IsCancellationRequested) { Program.DebugLog($"direct: {red?.Nombre}: {ex.GetBaseException().Message}"); }
            catch (Exception) { }
            finally { if (red is not null) { lock (gate) abiertas.Remove(red); red.Dispose(); } }
            if (Environment.TickCount64 - desde > 60000) espera = 4000;
            try { await Task.Delay(espera + RandomNumberGenerator.GetInt32(espera / 2), fin.Token); } catch (OperationCanceledException) { return; }
            espera = Math.Min(espera * 2, 300000);
        }
    }
    // `por`: only through that network (an answer goes back the way the question came); null = through all of them.
    internal async Task Publica(byte[] sellada, RedPublica? por = null)
    {
        RedPublica[] destino; lock (gate) destino = por is null ? abiertas.ToArray() : abiertas.Contains(por) ? [por] : [];
        await Task.WhenAll(destino.Select(async r => { try { using var limite = CancellationTokenSource.CreateLinkedTokenSource(fin.Token); limite.CancelAfter(5000); await r.Publica(codigo.Buzon, sellada, limite.Token); } catch (Exception) { } }));
    }
    public async ValueTask DisposeAsync() { fin.Cancel(); primera.TrySetCanceled(); try { await Task.WhenAll(tareas); } catch (Exception) { } fin.Dispose(); }
}
