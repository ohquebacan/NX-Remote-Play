// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Text;
using System.Threading.Tasks;
using NxRemotePlay.Client.Core;
using NxRemotePlay.Client.Platform;

namespace NxRemotePlay.Client.Directo;

// The public networks where both sides find each other, and the STUN servers that tell each its own address. Nobody promises that they
// stay, so the list is published next to the page and can change without a new version. The format and its rules are in
// Source/Host/source/net/network_list.h; the page (Web/directo.js) follows them too.
internal sealed class ListaRedes
{
    const string Direccion = "https://ohquebacan.github.io/NX-Remote-Play/redes.txt", Archivo = "networks.txt";
    const int Maximo = 4096, PorTipo = 8;
    internal const string DeFabrica = """
        OQB-REDES 1
        mqtt broker.emqx.io 1883 8084 /mqtt
        mqtt broker.hivemq.com 1883 8884 /mqtt
        mqtt test.mosquitto.org 1883 8081 /mqtt
        nostr nos.lol 443 /
        nostr relay.primal.net 443 /
        nostr offchain.pub 443 /
        nostr nostr.mom 443 /
        nostr relay.damus.io 443 /
        stun stun.cloudflare.com 3478
        stun stun.l.google.com 19302
        stun stun.nextcloud.com 3478
        stun stun.sipgate.net 3478
        fin
        """;
    // As RedPublica.Crea takes them.
    internal string[] Redes { get; private init; } = [];
    internal (string Host, int Puerto)[] Espejos { get; private init; } = [];
    // False: the text given was not usable, only what is built in.
    internal bool Suya { get; private init; }

    static readonly object gate = new();
    static ListaRedes? actual;
    internal static ListaRedes Actual
    {
        get
        {
            lock (gate)
            {
                if (actual is not null) return actual;
                string? texto = null;
                try { if (Ruta() is { } ruta && File.Exists(ruta) && new FileInfo(ruta).Length <= Maximo) texto = File.ReadAllText(ruta); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { Program.LogError("network list", ex); }
                return actual = Lee(texto);
            }
        }
    }
    static string? Ruta() => Resources.SettingsStorePath() is { Length: > 0 } carpeta ? Path.Combine(carpeta, Archivo) : null;

    // Looks for a newer list, once per start. Rooms and guests that begin afterwards use it.
    internal static void Busca() => _ = Task.Run(async () =>
    {
        try
        {
            using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(10), MaxResponseContentBufferSize = Maximo };
            http.DefaultRequestHeaders.UserAgent.ParseAdd("NX-Remote-Play-Desktop/" + UpdateCheck.Version);
            Guarda(await http.GetStringAsync(Direccion));
        }
        catch (Exception ex) { Program.DebugLog("network list: " + ex.GetBaseException().Message); }
    });
    internal static bool Guarda(string texto)
    {
        var nueva = Lee(texto);
        if (!nueva.Suya) return false;
        lock (gate) actual = nueva;
        if (Ruta() is not { } ruta) return true;
        if (!File.Exists(ruta) || File.ReadAllText(ruta) != texto) { Directory.CreateDirectory(Path.GetDirectoryName(ruta)!); File.WriteAllText(ruta, texto); }
        return true;
    }

    static IEnumerable<string[]> Lineas(string texto) => texto.Split('\n')
        .Select(l => l.Split('#')[0].Split(new[] { ' ', '\t', '\r' }, StringSplitOptions.RemoveEmptyEntries)).Where(p => p.Length > 0);
    internal static ListaRedes Lee(string? texto)
    {
        if (texto is { Length: > 0 } && Encoding.UTF8.GetByteCount(texto) <= Maximo)
        {
            var lineas = Lineas(texto).ToArray();
            if (lineas.Length > 1 && lineas[0] is ["OQB-REDES", "1"] && lineas[^1] is ["fin"])
            {
                var fuera = lineas.Where(p => p is ["fuera", _]).Select(p => p[1]).ToHashSet(StringComparer.Ordinal);
                var (redes, espejos, consola) = Junta(lineas.Concat(Lineas(DeFabrica)), fuera);
                // The console can only call MQTT networks through their plain port.
                if (consola && espejos.Length > 0) return new ListaRedes { Redes = redes, Espejos = espejos, Suya = true };
            }
        }
        var (r, e, _) = Junta(Lineas(DeFabrica), []);
        return new ListaRedes { Redes = r, Espejos = e };
    }
    static (string[] Redes, (string, int)[] Espejos, bool Consola) Junta(IEnumerable<string[]> lineas, HashSet<string> fuera)
    {
        List<string> mqtt = new(), nostr = new(); List<(string, int)> stun = new(); var vistas = new HashSet<string>(StringComparer.Ordinal); bool consola = false;
        foreach (var p in lineas)
        {
            if (p.Length < 3 || !Vale(p[1], 63, "") || fuera.Contains(p[1])) continue;
            if (p.Length == 5 && p[0] == "mqtt" && Puerto(p[2], true) is { } plano && Puerto(p[3]) is { } seguro && p[4][0] == '/' && Vale(p[4], 31, "/_ABCDEFGHIJKLMNOPQRSTUVWXYZ"))
            {
                if (mqtt.Count >= PorTipo) continue;
                consola |= plano != 0;
                if (vistas.Add($"mqtt {p[1]} {seguro}")) mqtt.Add($"mqtt+wss://{p[1]}:{seguro}{p[4]}");
            }
            else if (p.Length == 4 && p[0] == "nostr" && Puerto(p[2]) is { } puerto && p[3][0] == '/' && Vale(p[3], 31, "/_ABCDEFGHIJKLMNOPQRSTUVWXYZ"))
            {
                if (nostr.Count < PorTipo && vistas.Add($"nostr {p[1]} {puerto}")) nostr.Add($"nostr+wss://{p[1]}:{puerto}{p[3]}");
            }
            else if (p.Length == 3 && p[0] == "stun" && Puerto(p[2]) is { } espejo && stun.Count < PorTipo && vistas.Add($"stun {p[1]} {espejo}")) stun.Add((p[1], espejo));
        }
        return ([.. mqtt, .. nostr], stun.ToArray(), consola);
    }
    static bool Vale(string s, int largo, string ademas) => s.Length > 0 && s.Length <= largo && s.All(c => c is >= 'a' and <= 'z' or >= '0' and <= '9' or '.' or '-' || ademas.Contains(c));
    static int? Puerto(string s, bool ninguno = false) =>
        s.Length <= 5 && s.All(char.IsAsciiDigit) && int.TryParse(s, out int n) && n < 65536 && (n > 0 || ninguno) ? n : null;
}
