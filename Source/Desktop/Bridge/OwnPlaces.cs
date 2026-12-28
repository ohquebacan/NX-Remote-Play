// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using NxRemotePlay.Client.Core;
using NxRemotePlay.Client.Sources;
using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Net;
using System.Threading;
using System.Threading.Tasks;

namespace NxRemotePlay.Client.Bridge;

// In a room joined over the home network, gives every browser guest a place of its own on the console: this computer joins once more
// for each of them, with the guest's name, so the console lists it (P2, P3) and plays it with its own controller. The picture still
// comes from this computer's own connection; that place carries only the controller.
//
// Without a free place on the console, or with a module that does not have control places, the guest shares this computer's, as before:
// its input goes through `main`. A full place is never taken instead: its threads and its video are what a console running a game lacks.
internal sealed class OwnPlaces(PunchSource main, IPAddress console, Func<CancellationToken, PunchSource> another, Action<int> kick, CancellationToken lifetime) : ISlotInputSink
{
    internal const int Places = 2;   // the console holds three viewers and this computer is one of them
    const int ShortMs = 10_000, MaxShortCuts = 3, RetryMs = 5_000;
    enum State { Opening, Own, Shared, Gone }
    sealed class Place(string name)
    {
        internal readonly CancellationTokenSource Cancel = new();
        internal volatile string Name = name;
        internal volatile State State = State.Opening;
        internal volatile PunchSource? Source;
        internal long HeldAt = long.MinValue / 2;   // when a shared guest last held something
    }
    readonly object gate = new();
    readonly Place?[] places = new Place?[Places + 1];
    readonly bool[] mainHeld = new bool[3];   // what this computer's own controller holds: pad, HOME, touch

    public bool SupportsInput => main.SupportsInput;
    public bool TakesPadRelease => main.TakesPadRelease;
    public int ExtraSlotCapacity => Places;

    // Called twice a second with the guests that are in now. Returns the names of those who play in this computer's place.
    internal List<string> Sync(IReadOnlyList<ViewerInfo> guests)
    {
        var sharing = new List<string>();
        lock (gate)
        {
            for (int slot = 1; slot <= Places; slot++)
            {
                string? name = null;
                foreach (var guest in guests) if (guest.Index == slot - 1) name = guest.Name.Length > 0 ? guest.Name : "web";
                var place = places[slot];
                if (name is null)
                {
                    if (place is not null) { place.Cancel.Cancel(); places[slot] = null; }
                    continue;
                }
                if (place is null)
                {
                    var next = places[slot] = new Place(name); int at = slot;
                    _ = Task.Run(() => Keep(next, at));
                }
                else if (place.Name != name)
                {
                    place.Name = name;
                    if (place.Source is { } source) _ = source.Rename(name).ContinueWith(t => _ = t.Exception, TaskScheduler.Default);
                }
                if (place?.State == State.Shared) sharing.Add(name);
            }
        }
        return sharing;
    }

    internal bool HasOwn(int index) { lock (gate) return index >= 0 && index < Places && places[index + 1]?.State == State.Own; }
    internal bool Shares(int index) { lock (gate) return index >= 0 && index < Places && places[index + 1]?.State == State.Shared; }

    async Task Keep(Place place, int slot)
    {
        using var linked = CancellationTokenSource.CreateLinkedTokenSource(lifetime, place.Cancel.Token);
        var token = linked.Token; int shortCuts = 0;
        try
        {
            while (true)
            {
                using (var source = another(token))
                {
                    string name = place.Name;
                    try { await source.ConnectPlace(name, console); }
                    catch (Exception error) when (!token.IsCancellationRequested)
                    {
                        PadFlowLog.Event("own_place_failed", slot, error.GetBaseException().GetType().Name);
                        // The console's owner took this guest out: it must not come back through this computer's place.
                        if (error is UnauthorizedAccessException) { place.State = State.Gone; kick(slot - 1); return; }
                        // A place may come free later: until then the guest plays in this computer's.
                        place.State = State.Shared;
                        await Task.Delay(RetryMs, token);
                        continue;
                    }
                    if (place.State == State.Shared) await LetGoOfMain(place);
                    long since = Environment.TickCount64;
                    place.Source = source; place.State = State.Own;
                    PadFlowLog.Event("own_place", slot);
                    if (place.Name != name) await source.Rename(place.Name);
                    try { await source.PlaceEnds(); }
                    catch (Exception) when (!token.IsCancellationRequested) { }
                    finally { place.Source = null; }
                    place.State = State.Opening;
                    shortCuts = Environment.TickCount64 - since < ShortMs ? shortCuts + 1 : 0;
                    PadFlowLog.Event("own_place_lost", slot);
                }
                if (shortCuts >= MaxShortCuts) { place.State = State.Shared; return; }
                await Task.Delay(700, token);
            }
        }
        catch (Exception) when (token.IsCancellationRequested) { }
        catch (Exception error) { Program.LogError("place", error.GetBaseException().Message); place.State = State.Shared; }
    }

    // The guest is about to get its own place: whatever it still holds in this computer's must not stay pressed.
    async Task LetGoOfMain(Place place)
    {
        place.State = State.Opening;
        if (mainHeld[0] || Environment.TickCount64 - Interlocked.Read(ref place.HeldAt) >= 600) return;
        try { await main.SendInput(PunchController.Packet(0, 0, 0, 0, 0)); await main.SendInput(new byte[] { 3, 0, 0, 0, 0 }); }
        catch (Exception) { }
    }

    static int KindOf(byte[] packet) => packet.Length == 17 ? 0 : packet[0] == 3 ? 1 : 2;
    static bool Holds(byte[] packet) => packet.Length == 17
        ? BinaryPrimitives.ReadUInt64LittleEndian(packet.AsSpan(1)) != 0 || BinaryPrimitives.ReadUInt64LittleEndian(packet.AsSpan(9)) != 0
        : packet[0] == 3 ? packet[1] != 0 : packet[0] == 1;

    // This computer's own controller. While a guest that shares its place holds something, an idle controller does not let go of it.
    public Task SendInput(byte[] packet)
    {
        if (packet.Length == 17 || packet.Length == 5 && packet[0] is 0 or 1 or 3)
        {
            int kind = KindOf(packet); bool holds = Holds(packet), held = mainHeld[kind];
            mainHeld[kind] = holds;
            if (!holds && !held) lock (gate) foreach (var place in places)
                if (place?.State == State.Shared && Environment.TickCount64 - Interlocked.Read(ref place.HeldAt) < 600) return Task.CompletedTask;
        }
        return main.SendInput(packet);
    }

    public async Task SendInput(int slot, byte[] packet)
    {
        Place? place; lock (gate) place = places[slot];
        if (place is null) return;
        if (place.State == State.Shared)
        {
            if (Holds(packet)) Interlocked.Exchange(ref place.HeldAt, Environment.TickCount64);
            await main.SendInput(packet);
        }
        else if (place.Source is { } source)
        {
            // A place that is going away is Keep's to notice; it must not count as this computer's own connection failing.
            try { await source.SendInput(packet); } catch (Exception) { }
        }
    }

    public async Task ReleaseSlot(int slot)
    {
        Place? place; lock (gate) place = places[slot];
        if (place is null) return;
        if (place.Source is { TakesPadRelease: true }) { await SendInput(slot, PadRelease.Packet()); return; }
        await SendInput(slot, PunchController.Packet(0, 0, 0, 0, 0));
        await SendInput(slot, new byte[] { 3, 0, 0, 0, 0 });
        await SendInput(slot, PunchController.TouchPacket(false, 0, 0));
    }
}
