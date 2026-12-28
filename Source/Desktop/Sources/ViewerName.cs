// Modified by OH! QUÉ BACÁN (https://github.com/ohquebacan) in December 2026 for OQB Remote Play; see CAMBIOS-OQB.md.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;

namespace NxRemotePlay.Client.Sources;

// The name a receiver gives itself so the host can show and kick it. It travels as one optional message after the stream handshake
// (every bit of request byte 9 is already taken, so the receiver asks for nothing): a host that understands names writes Ack into
// response bytes 36..39, and only a receiver that sees it sends [PacketType][byte count][UTF-8 name]. An older host leaves those
// bytes zero and never receives the message.
internal static class ViewerName
{
    internal const uint Ack = 0x4d414e4e;
    internal const int AckOffset = 36;
    internal const byte PacketType = 0x7d;
    internal const int MaxChars = 24, MaxBytes = 96;

    // Printable text only, at most MaxChars characters; empty when nothing usable is left.
    internal static string Clean(string? name)
    {
        if (string.IsNullOrWhiteSpace(name)) return "";
        var text = new StringBuilder();
        foreach (char c in name.Trim())
        {
            if (char.IsControl(c)) continue;
            if (text.Length >= MaxChars) break;
            text.Append(c);
        }
        return text.ToString().TrimEnd();
    }

    // This computer's name unless the user chose another one in Settings.
    internal static string Local() => Clean(Program.Options.ViewerNickname) is { Length: > 0 } chosen ? chosen : Clean(Environment.MachineName);

    // The same, with who plays through this computer: "Mac + iPhone". They share its place on the console, so its room lists them together.
    internal static string With(IReadOnlyList<string> guests)
    {
        if (guests.Count == 0) return Local();
        string own = Clean(Program.Options.ViewerNickname) is { Length: > 0 } chosen ? chosen : OperatingSystem.IsMacOS() ? "Mac" : "PC";
        string all = string.Concat(guests.Select(g => " + " + (g.Length > 14 ? g[..14].TrimEnd() : g)));
        if (guests.Count > 1 && Math.Min(own.Length, 7) + all.Length > MaxChars) all = " + " + guests.Count;
        return (own.Length + all.Length > MaxChars ? own[..(MaxChars - all.Length)].TrimEnd(' ', '-') : own) + all;
    }

    internal static byte[] Packet(string name)
    {
        var bytes = Encoding.UTF8.GetBytes(Clean(name));   // 24 characters are at most 96 bytes
        var packet = new byte[2 + bytes.Length];
        packet[0] = PacketType; packet[1] = (byte)bytes.Length;
        bytes.CopyTo(packet, 2);
        return packet;
    }
}
