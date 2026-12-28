// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using NxRemotePlay.Client.Bridge;
using System;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Threading;
using System.Threading.Tasks;

namespace NxRemotePlay.Client.Directo;

// Joins the tunnel to the program's ordinary connections, so the session itself (handshake, players, pads, UDP video) is the same one
// used on a local network. Everything here listens on this computer only (127.0.0.1).
internal static class Empalme
{
    // A connected pair on this computer: one end for the session, the other for the tunnel.
    internal static async Task<(TcpClient Sesion, TcpClient Tunel)> Par(CancellationToken token)
    {
        var escucha = new TcpListener(IPAddress.Loopback, 0); escucha.Start(2);
        var uno = new TcpClient(AddressFamily.InterNetwork) { NoDelay = true };
        try
        {
            await uno.ConnectAsync(IPAddress.Loopback, ((IPEndPoint)escucha.LocalEndpoint).Port, token);
            while (true)
            {
                var otro = await escucha.AcceptTcpClientAsync(token);
                if (otro.Client.RemoteEndPoint!.Equals(uno.Client.LocalEndPoint)) { otro.NoDelay = true; return (uno, otro); }
                otro.Dispose();   // another program of this computer
            }
        }
        catch { uno.Dispose(); throw; }
        finally { escucha.Stop(); }
    }
    internal static async Task Pasa(TcpClient socket, Tunel tunel)
    {
        using var fin = CancellationTokenSource.CreateLinkedTokenSource(tunel.Cerrado);
        var flujo = socket.GetStream();
        async Task Sube()
        {
            var b = new byte[32768];
            while (await flujo.ReadAsync(b, fin.Token) is > 0 and var n) await tunel.Escribe(b.AsMemory(0, n), fin.Token);
            await tunel.Vacia(1500);
        }
        async Task Baja() { while (await tunel.Lee(fin.Token) is { } b) await flujo.WriteAsync(b, fin.Token); }
        try { await await Task.WhenAny(Sube(), Baja()); }
        catch (Exception ex) when (ex is IOException or SocketException or OperationCanceledException or ObjectDisposedException) { }
        finally { fin.Cancel(); socket.Dispose(); await tunel.DisposeAsync(); }
    }
    // UDP video between a local socket and the tunnel. `destino` null = answer whoever wrote last (the guest's receiver).
    internal static Socket Video(Tunel tunel, IPEndPoint? destino)
    {
        var s = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp) { ReceiveBufferSize = 1 << 20, SendBufferSize = 1 << 20 };
        if (OperatingSystem.IsWindows()) s.IOControl(-1744830452, new byte[] { 0, 0, 0, 0 }, null);
        s.Bind(new IPEndPoint(IPAddress.Loopback, 0));
        IPEndPoint? hacia = destino;
        tunel.LlegaDatagrama = d => { try { if (Volatile.Read(ref hacia) is { } h) s.SendTo(d, h); } catch (Exception ex) when (ex is SocketException or ObjectDisposedException) { } };
        _ = Task.Run(async () =>
        {
            var b = new byte[2048];
            try
            {
                while (!tunel.Cerrado.IsCancellationRequested)
                {
                    SocketReceiveFromResult r;
                    try { r = await s.ReceiveFromAsync(b, SocketFlags.None, new IPEndPoint(IPAddress.Loopback, 0), tunel.Cerrado); } catch (SocketException) { continue; }
                    var de = (IPEndPoint)r.RemoteEndPoint;
                    if (destino is null) Volatile.Write(ref hacia, de); else if (!de.Equals(destino)) continue;
                    tunel.MandaDatagrama(b.AsSpan(0, r.ReceivedBytes));
                }
            }
            catch (Exception ex) when (ex is OperationCanceledException or ObjectDisposedException) { }
            finally { s.Dispose(); }
        });
        return s;
    }
}

// The computer with the Switch: waits for letters in the code's mailbox and lets each guest in through a tunnel of its own.
internal sealed class DirectoAnfitrion : IAsyncDisposable
{
    // Null when this computer is itself a guest of the room: then it answers browsers only, and the apps are left to the Switch.
    readonly NativeForwarder? nativo; readonly Func<bool> disponible; readonly int video;
    readonly CancellationTokenSource fin;
    readonly object gate = new();
    readonly Dictionary<string, (long Cuando, Task<byte[]?> Respuesta)> invitados = new();
    readonly HashSet<Tunel> tuneles = new();
    readonly SemaphoreSlim abriendo = new(8);
    // Lets in a browser: takes its offer, returns the answer, or null when there is no place left.
    readonly Func<OfertaWeb, Task<string?>>? web;
    readonly Task preparando;
    CodigoDirecto? codigo; Buzon? buzon;
    internal bool Listo => buzon?.Abiertas > 0;
    internal event Action? AlEstarListo;

    internal DirectoAnfitrion(string id, string password, NativeForwarder? nativo, int video, Func<bool> disponible, string redes, CancellationToken token, Func<OfertaWeb, Task<string?>>? web = null)
    {
        this.web = web;
        this.nativo = nativo; this.video = video; this.disponible = disponible;
        fin = CancellationTokenSource.CreateLinkedTokenSource(token);
        preparando = Task.Run(() =>
        {
            codigo = CodigoDirecto.De(id, password);
            buzon = new Buzon(codigo, redes, Llega, fin.Token, _ => AlEstarListo?.Invoke());
        });
    }
    void Llega(Buzon buzon, RedPublica red, Carta carta)
    {
        if ((carta.Tipo != "toca" || nativo is null) && (carta.Tipo != "web" || web is null || carta.Sdp.Length == 0 || carta.Claves.Count == 0) || !disponible()) return;
        Task<byte[]?> respuesta;
        lock (gate)
        {
            long ahora = Environment.TickCount64;
            foreach (var viejo in new List<string>(invitados.Keys)) if (ahora - invitados[viejo].Cuando > 20 * 60000) invitados.Remove(viejo);
            if (invitados.TryGetValue(carta.Yo, out var ya)) respuesta = ya.Respuesta;
            else
            {
                if (invitados.Count >= 256) return;
                respuesta = Task.Run(() => Contesta(carta)); invitados[carta.Yo] = (ahora, respuesta);
            }
        }
        // Every repeated knock gets the same answer again, by the network it came from: the first one may have been lost.
        _ = Task.Run(async () => { try { if (await respuesta is { } r) await buzon.Publica(r, red); else lock (gate) invitados.Remove(carta.Yo); } catch (Exception ex) { Program.DebugLog("direct: " + ex.GetBaseException().Message); } });
    }
    async Task<byte[]?> Contesta(Carta carta)
    {
        string yo = Carta.Numero();
        if (!await abriendo.WaitAsync(0)) return null;   // several are coming in right now: this guest knocks again in a moment
        if (carta.Tipo == "web")
            try
            {
                var respuesta = await web!(new OfertaWeb(carta.Yo, carta.Para, carta.Sdp, carta.Claves));
                return codigo!.Sella(new Carta(respuesta is null ? "lleno" : "webaqui", yo, carta.Yo, false, [], []) { Sdp = respuesta ?? "" }.Escribe());
            }
            finally { abriendo.Release(); }
        if (!nativo!.HasRoom) { abriendo.Release(); return codigo!.Sella(new Carta("lleno", yo, carta.Yo, false, [], []).Escribe()); }
        Tunel? t = null;
        try
        {
            t = await Tunel.Prepara(fin.Token);
            var sellada = codigo!.Sella(new Carta("aqui", yo, carta.Yo, t.Cambia, t.Publica, t.Entradas).Escribe());
            _ = Entra(t, carta, yo); t = null;
            return sellada;
        }
        finally { if (t is not null) { await t.DisposeAsync(); abriendo.Release(); } }
    }
    async Task Entra(Tunel tunel, Carta carta, string yo)
    {
        bool suelto = false; Socket? udp = null;
        lock (gate) tuneles.Add(tunel);
        try
        {
            await tunel.Abre(codigo!, carta, yo, false, fin.Token);
            abriendo.Release(); suelto = true;
            Program.DebugLog("direct: guest connected through " + tunel.Camino);
            var (sesion, lado) = await Empalme.Par(fin.Token);
            if (video > 0) udp = Empalme.Video(tunel, new IPEndPoint(IPAddress.Loopback, video));
            _ = nativo!.AcceptPunched(sesion, "directo:" + (tunel.Lejos?.ToString() ?? carta.Yo), !tunel.EnCasa);
            await Empalme.Pasa(lado, tunel);
        }
        catch (Exception ex) when (ex is IOException or SocketException or OperationCanceledException or ObjectDisposedException) { Program.DebugLog("direct: guest not connected: " + ex.Message); }
        finally
        {
            if (!suelto) abriendo.Release();
            udp?.Dispose(); await tunel.DisposeAsync(); lock (gate) tuneles.Remove(tunel);
        }
    }
    public async ValueTask DisposeAsync()
    {
        Tunel[] abiertos; lock (gate) abiertos = [.. tuneles];
        foreach (var t in abiertos) await t.DisposeAsync();
        fin.Cancel();
        try { await preparando; } catch (Exception) { }
        if (buzon is not null) await buzon.DisposeAsync();
    }
}

// The computer that joins with the code. Starts knocking at once; the caller decides how long to wait for an answer.
internal sealed class DirectoInvitado : IAsyncDisposable
{
    readonly CancellationTokenSource fin;
    readonly string yo = Carta.Numero();
    readonly TaskCompletionSource<Carta> respuesta = new(TaskCreationOptions.RunContinuationsAsynchronously);
    readonly Task tocando;
    CodigoDirecto? codigo; Tunel? tunel; Buzon? buzon; volatile byte[]? carta;
    // The host's answer. Fails with IOException when the host has no place left.
    internal Task<Carta> Respuesta => respuesta.Task;

    internal DirectoInvitado(string id, string password, string redes, CancellationToken token)
    {
        fin = CancellationTokenSource.CreateLinkedTokenSource(token);
        tocando = Task.Run(async () =>
        {
            try
            {
                codigo = CodigoDirecto.De(id, password);
                buzon = new Buzon(codigo, redes, Llega, fin.Token, red => { if (carta is { } c) _ = buzon?.Publica(c, red); });
                tunel = await Tunel.Prepara(fin.Token);
                carta = codigo.Sella(new Carta("toca", yo, "", tunel.Cambia, tunel.Publica, tunel.Entradas).Escribe());
                while (!respuesta.Task.IsCompleted) { await buzon.Publica(carta); await Task.WhenAny(respuesta.Task, Task.Delay(3000, fin.Token)); fin.Token.ThrowIfCancellationRequested(); }
            }
            catch (Exception ex) { respuesta.TrySetException(ex); _ = respuesta.Task.Exception; }
        });
    }
    void Llega(Buzon _, RedPublica red, Carta c)
    {
        if (c.Para != yo) return;
        if (c.Tipo == "aqui") { Program.DebugLog("direct: answered through " + red.Nombre); respuesta.TrySetResult(c); }
        else if (c.Tipo == "lleno") { respuesta.TrySetException(new IOException("The Switch is already connected to another device.")); }
    }
    internal sealed record Conexion(TcpClient Socket, IPEndPoint Video, bool EnCasa);
    // Opens the tunnel and returns this computer's end of the session's connection. The tunnel lives until that connection closes.
    internal async Task<Conexion> Conecta(CancellationToken token)
    {
        var c = await respuesta.Task; await tocando;
        var t = tunel!;
        await t.Abre(codigo!, c, yo, true, token);
        tunel = null;
        try
        {
            Program.DebugLog("direct: connected through " + t.Camino);
            var (sesion, lado) = await Empalme.Par(token);
            var udp = Empalme.Video(t, null); var puerto = (IPEndPoint)udp.LocalEndPoint!;
            _ = Empalme.Pasa(lado, t).ContinueWith(_ => udp.Dispose(), TaskScheduler.Default);
            return new(sesion, puerto, t.EnCasa);
        }
        catch { await t.DisposeAsync(); throw; }
    }
    public async ValueTask DisposeAsync()
    {
        // Once connected the tunnel outlives this object and is still tied to `fin`, so `fin` is cancelled only if there is no tunnel yet.
        respuesta.TrySetCanceled();
        if (!tocando.IsCompleted) { fin.Cancel(); try { await tocando; } catch (Exception) { } }
        if (buzon is not null) await buzon.DisposeAsync();
        if (tunel is not null) await tunel.DisposeAsync();
    }
}
