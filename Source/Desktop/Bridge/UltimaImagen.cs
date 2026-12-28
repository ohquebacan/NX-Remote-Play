// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using NxRemotePlay.Client.Core;
using NxRemotePlay.Client.Sources;

namespace NxRemotePlay.Client.Bridge;

// The console sends video only while something moves on its screen, and does not answer a keyframe request while it is still. A guest
// who joined during a still menu saw nothing until somebody touched the console. This keeps what is needed to draw the current
// picture (everything since the last keyframe) from the start of the console's stream, and plays it to such a guest.
internal sealed class UltimaImagen
{
    const int MaxBytes = 12_000_000, MaxPictures = 600;
    readonly List<(PacketHeader Header, byte[] Data)> pictures = new();
    readonly object own = new();
    int bytes; bool usable, asked; int version; long lastVideo; ulong now;

    // Whether a guest already got this live packet from the kept pictures. Times far below mean the console started again.
    internal static bool Repeated(in PacketHeader header, ulong until) =>
        header.IsVideo && (until == ulong.MaxValue || header.Timestamp <= until && until - header.Timestamp < 10_000_000);

    internal void Note(ReceivedPacket packet)
    {
        if (packet.Header.IsAudio) { lock (own) now = packet.Header.Timestamp; return; }
        if (!packet.Header.IsVideo || packet.Buffer is null || packet.Header.IsError) return;
        bool large;
        lock (own)
        {
            lastVideo = Environment.TickCount64;
            bool fresh = packet.Header.IsScreenshot || ViewerTranscoder.IsKeyframe(packet.Buffer.Span);
            if (fresh) { pictures.Clear(); bytes = 0; usable = true; asked = false; version++; }
            if (!usable) return;
            if (bytes + packet.Buffer.Length > MaxBytes || pictures.Count >= MaxPictures) { pictures.Clear(); bytes = 0; usable = false; version++; return; }
            pictures.Add((packet.Header, packet.Buffer.Span.ToArray())); bytes += packet.Buffer.Length;
            large = bytes > MaxBytes * 2 / 3 && !asked;
            if (large) asked = true;
        }
        // a fresh start keeps the list short; the console answers this because its screen is moving
        if (large) KeyframeRequests.Request("kept picture is getting long");
    }

    // Waits a moment for live video; if none comes, sends the kept pictures one by one with `send` and then lets the live video
    // continue from there. `hold` tells the owner, under its lock, up to which capture time this guest already has the video: live
    // packets up to it are in the list too and must not be sent again (ulong.MaxValue while the pictures are being played).
    internal async Task Play(object gate, long since, Action<ulong> hold, Func<ReceivedPacket, bool> send, CancellationToken token)
    {
        await Task.Delay(600, token).ConfigureAwait(false);
        lock (gate) lock (own) { if (!usable || pictures.Count == 0 || lastVideo >= since) return; hold(ulong.MaxValue); }
        int seen = -1, at = 0; ulong sent = 0, shown = 0;
        try
        {
            while (true)
            {
                int length;
                lock (gate) lock (own)
                {
                    if (seen != version) { seen = version; at = 0; }
                    if (at >= pictures.Count) { hold(sent); return; }
                    var (header, data) = pictures[at++]; length = data.Length; sent = header.Timestamp;
                    // shown at once and as of now (the sound goes on meanwhile), not with the pauses they were captured with
                    ulong last = Math.Max(pictures[^1].Header.Timestamp, now > 200_000 ? now - 200_000 : 0), left = (ulong)(pictures.Count - at) * 1000;
                    header.Timestamp = shown = Math.Max(shown + 1, last > left ? last - left : 0);
                    var buffer = PoolBuffer.Rent(length); data.CopyTo(buffer.Span);
                    try { if (!send(new ReceivedPacket { Header = header, Buffer = buffer })) return; }
                    finally { buffer.Free(); }
                }
                await Task.Delay(Math.Max(3, length / 1500), token).ConfigureAwait(false);   // about 12 Mb/s, so a slow connection keeps up
            }
        }
        finally { lock (gate) hold(sent); }
    }
}
