// Modified by OH! QUÉ BACÁN (https://github.com/ohquebacan) in December 2026 for OQB Remote Play; see CAMBIOS-OQB.md.
using ImGuiNET;
using NxRemotePlay.Client.App;
using NxRemotePlay.Client.Core;
using NxRemotePlay.Client.GUI.Components;
using NxRemotePlay.Client.Sources;
using NxRemotePlay.Client.Targets.Player;
using NxRemotePlay.Client.Targets.FileOutput;
using NxRemotePlay.Client.Targets;
using NxRemotePlay.Client.Platform;
using NxRemotePlay.Client.Platform.Specific.Win;
using NxRemotePlay.Client.Bridge;
using SIPSorcery.Net;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System;
using System.IO;
using System.Numerics;
using System.Threading;
using System.Threading.Tasks;
using static NxRemotePlay.Client.Core.Idioma;

namespace NxRemotePlay.Client.GUI;

// Desktop interface; capture and decoding are handled by the shared player.
internal sealed partial class DesktopView : View
{
    public DesktopView(ClientApp owner) : base(owner) { RenderMode = Program.Options.UncapStreaming ? FramerateCapOptions.Uncapped() : MenuPace; }
    // The menus redraw at most 60 times a second. A stream is drawn in step with the monitor instead: a 60 Hz timer on a 144 Hz
    // screen showed each picture for an uneven number of refreshes. The limit left on is only for a display without vertical sync.
    static readonly FramerateCapOptions MenuPace = FramerateCapOptions.Target(60), StreamPace = FramerateCapOptions.Target(500);
    bool streamPaced;
    string loggedConnectFailure = "";
    long loggedConnectFailureAt;
    enum Page { Home, Join, Usb, Settings }
    Page page;
    string id = Program.Options.LastRelayId, password = Program.Options.LastRelayPassword ?? "", server = NxRemotePlay.Client.Core.ServerAddress.Effective(Program.Options);
    string status = "Ready", error = "";
    string usbError = "";
    bool usbUnavailable;
    PlayerCore? player;
    CancellationTokenSource? session;
    Task<PlayerManager>? connecting;
    Task<DvrUsbDevice?>? scanning;
    Task<string>? driverInstall;
    bool driverTried, driverNoted;
    readonly CancellationTokenSource lifetime = new();
    DvrUsbContext? usb;
    PunchSource? punch;
    PunchController? controller;
    UsbStreamingSource? usbSource;
    VideoBitrateMeter? usbVideoMeter;
    DesktopBridgeSession? bridge;
    Task<DesktopBridgeSession>? bridgeStarting;
    DesktopBrowserSession? browser;
    Task<DesktopBrowserSession>? browserStarting;
    CancellationTokenSource? bridgeLifetime;
    Mp4Output? recorder;
    bool recorderStarting;
    // hideText hides EVERYTHING drawn over the stream (status, links, bitrate, menu, footer, errors) except its own
    // always-visible toggle button; also toggled with the H key.
    bool streamMenu, hideText;
    int rotation;
    bool usbSession, autoUsb = Program.Options.DesktopAutoUsb;
    // After the user ends a USB session on purpose the app must not reopen it by itself: it waits for the USB Switch button, or for the
    // Switch to be unplugged and plugged in again. usbManual = the button was pressed: open a plugged-in Switch even if automatic opening is off.
    bool usbHold, usbHoldUnplugged, usbManual;
   // render checks only: click Disconnect on the first frame
    bool appControlOn;     // the Guide button gave the controller to the interface
    bool wasFullscreen;    // full screen hides the interface, leaving it brings it back
    int drawFrame, settingsLastFrame = -10;
    enum PadZone { Tabs, Items }
    PadZone padZone;       // Settings with a controller: the category list on the left, or the settings of the chosen category
    int padItem;
    bool padScroll;
    bool modalOpen;        // a text box / on-screen keyboard popup is open: it uses ImGui navigation
    List<Item>? lastItems;
    float[] lastHeights = Array.Empty<float>();
    string editLabel = "", editValue = "";
    Action<string>? applyEdit;
    bool openEditPopup;   // set by a row; the popup is opened after the list so OpenPopup and BeginPopupModal share one ID scope
    double nextScan;
    int generation;
    float scale;
    Vector2 origin;
    ImDrawListPtr draw;
    static readonly uint White = Color(1, 1, 1);
    static uint Color(float r, float g, float b, float a = 1) => ImGui.ColorConvertFloat4ToU32(new(r, g, b, a));
    Vector2 At(float x, float y) => origin + new Vector2(x, y) * scale;

    public override void Created()
    {
        unsafe { ImGui.GetIO().NativePtr->FontDefault = Owner.DesktopFont.NativePtr; }
        SDL2.SDL.SDL_InitSubSystem(SDL2.SDL.SDL_INIT_GAMECONTROLLER);
        string assets = Path.Combine(AppContext.BaseDirectory, "runtimes", "Desktop");
        CargarImagenes(assets);
        Owner.OnExit += CancelLifetime;
        {
            UpdateCheck.Start();
            Directo.ListaRedes.Busca();
            ServerAnnouncements.Start(lifetime.Token);
        }
    }
    void CancelLifetime() { Disconnect(); lifetime.Cancel(); }
    public override void ResolutionChanged() => player?.ResolutionChanged();
    // The user ended the connection (Disconnect, Cancel, Esc): end it and stay ended. A USB session is not reopened by itself afterwards.
    void UserDisconnect()
    {
        bool wasUsb = usbSession;
        streamMenu = false; OlvidaRespaldo();
        Disconnect();
        if (!wasUsb) return;
        usbHold = true; usbHoldUnplugged = false; usbManual = false;
        page = Page.Home;
        Notify(L("Desconectada", "Disconnected"), L("Entra a Conectar por USB para volver a jugar", "Choose Connect by USB to play again"), AccentBlue, 6, group: "usb");
    }
    // The USB Switch button on the first page: open a plugged-in Switch now (also when automatic opening is off).
    void OpenUsbByHand()
    {
        usbHold = false; usbHoldUnplugged = false; usbUnavailable = false; usbManual = true; driverTried = false;
        usbInestable = false; usbCortes.Clear(); OlvidaRespaldo();
        usbError = ""; error = ""; nextScan = 0;
    }
    // A setting the console reads at connect time changed (1080p picture over USB): end the USB session and open the Switch again
    // at once, so the new choice applies without unplugging it.
    void ReconnectUsb(string why)
    {
        if (!usbSession || player is null && connecting is null) return;
        Disconnect();
        OpenUsbByHand();
        Notify(L("Volviendo a conectar", "Reconnecting"), why, AccentBlue, 4, group: "usb");
    }
    bool SettingsVisible => connecting is null && page == Page.Settings && (player is null || streamSettings);
    public override bool WantsPadActions => SettingsVisible && !modalOpen;
    void LeaveSettings() { page = Page.Home; streamSettings = false; error = ""; }
    void ActivateItem(Item item)
    {
        if (item.Get is not null) item.Set!(!item.Get()); else item.Activate?.Invoke();
        SaveSettings();
    }
    // Settings works like the Switch's own system settings: the category list on the left is one level, the settings of the chosen
    // category the next. A or Right goes in, B comes back to the list, B on the list leaves Settings.
    public override void OnPadAction(PadAction action)
    {
        if (!SettingsVisible) return;
        int count = lastItems?.Count ?? 0;
        if (padZone == PadZone.Tabs)
        {
            switch (action)
            {
                case PadAction.Up: if (tab > 0) { tab--; tabChanged = true; } break;
                case PadAction.Down: if (tab < TabCount - 1) { tab++; tabChanged = true; } break;
                case PadAction.Right: case PadAction.Accept: if (count > 0) { padZone = PadZone.Items; padItem = 0; padScroll = true; } break;
                case PadAction.Back: LeaveSettings(); break;
            }
            return;
        }
        if (count == 0) { padZone = PadZone.Tabs; return; }
        padItem = Math.Clamp(padItem, 0, count - 1);
        var item = lastItems![padItem];
        switch (action)
        {
            case PadAction.Up: if (padItem > 0) { padItem--; padScroll = true; } break;
            case PadAction.Down: if (padItem < count - 1) { padItem++; padScroll = true; } break;
            case PadAction.Left: if (item.Step is not null) { item.Step(-1); SaveSettings(); } else padZone = PadZone.Tabs; break;
            case PadAction.Right: if (item.Step is not null) { item.Step(1); SaveSettings(); } break;
            case PadAction.Accept: ActivateItem(item); break;
            case PadAction.Back: padZone = PadZone.Tabs; break;
        }
    }
    // Per-client "disconnect controller": off = this computer's gamepad is not forwarded and this viewer holds no player place.
    void ToggleControllerForwarding()
    {
        Program.Options.DesktopGamepad = !Program.Options.DesktopGamepad;
        Program.ControllerInputForwardingActive = Program.Options.DesktopGamepad && !appControlOn;
        Owner.ApplyImguiSettings();
        SaveSettings();
        Notify(Program.Options.DesktopGamepad ? L("Mando encendido", "Controller on") : L("Mando apagado", "Controller off"), Program.Options.DesktopGamepad ? L("El de esta computadora juega en la Switch", "This computer's controller plays on the Switch") : L("Dejas libre tu puesto de jugador", "Your player place is free"), Program.Options.DesktopGamepad ? Good : AccentBlue, 3, group: "pad");
    }
    // Until a controller is played with, the keyboard plays. Its letters are then the game's, and the app's own shortcuts ask for Ctrl.
    bool KeyboardPlays => player is not null && controller is { PadInUse: false } && Program.Options.DesktopGamepad && Program.Options.DesktopKeyboard;
    // ...unless a page or window of the app is in front of the game.
    bool KeyboardInGame => KeyboardPlays && !streamSettings && !modalOpen && !inviteOpen && !viewersOpen && !kbShown && !editShown;
    bool? keyboardSaid;      // what the player was last told: true the keyboard plays, false a controller does
    double keyboardSince;
    void KeyboardTurn()
    {
        controller!.Keyboard = KeyboardInGame ? KeyboardPad.Read : null;
        // Said only once it has settled.
        if (KeyboardPlays == keyboardSaid) { keyboardSince = 0; return; }
        if (keyboardSince == 0) keyboardSince = ImGui.GetTime();
        if (ImGui.GetTime() - keyboardSince < 1.5) return;
        bool? before = keyboardSaid;
        keyboardSaid = KeyboardPlays; keyboardSince = 0;
        if (KeyboardPlays) Notify(L("Juegas con el teclado", "You play with the keyboard"), L("WASD mueve, Espacio es A, Q y E son L y R", "WASD moves, Space is A, Q and E are L and R"), Good, 6, group: "pad");
        else if (before == true && controller.PadInUse) Notify(L("Juegas con el mando", "You play with the controller"), L("El teclado vuelve a sus atajos", "The keyboard goes back to its shortcuts"), Good, 3, group: "pad");
    }
    // The controller's Guide button handed the controller to this interface (or took it back for the Switch).
    void SetAppControl(bool on, bool announce)
    {
        appControlOn = on;
        Program.AppControlActive = on;
        Program.ControllerInputForwardingActive = Program.Options.DesktopGamepad && !on;
        Owner.ApplyImguiSettings();
        if (announce)
            Notify(on ? L("El mando mueve la app", "The controller moves the app") : L("El mando juega en la Switch", "The controller plays on the Switch"), on ? L("Toca el botón central para volver al juego", "Press the centre button to go back to the game") : "", on ? AccentBlue : Good, 3, group: "pad", top: true);
    }
    // Esc / the controller's back button leave full screen. They never end a stream: only the Disconnect button does that.
    public override void BackPressed()
    {
        if (kbShown) { kbBackRequest = true; return; }      // B closes the on-screen keyboard first
        if (editShown) { editClose = true; return; }        // then the settings text dialog
        if (inviteOpen || viewersOpen || infoOpen || upscaleOpen) { inviteOpen = viewersOpen = infoOpen = upscaleOpen = false; return; }
        if (Program.SdlCtx.IsFullscreen) { Program.SdlCtx.SetFullScreen(false); return; }
        if (player is not null) { if (streamSettings) { streamSettings = false; page = Page.Home; } return; }
        if (connecting is not null) UserDisconnect();
        else GoHome();
    }
    public override void Destroy()
    {
        Disconnect();
        lifetime.Cancel();
        // All pending results must be reclaimed even if the window closes mid-connection.
        if (scanning is not null)
        {
            try { scanning.GetAwaiter().GetResult()?.Dispose(); } catch { }
            scanning = null;
        }
        SoltarImagenes();
        Owner.OnExit -= CancelLifetime;
        unsafe { ImGui.GetIO().NativePtr->FontDefault = Owner.FontText.NativePtr; }
        lifetime.Dispose();
    }
    // Ending a connection must never hold the window for more than this, however the far side behaves.
    // Anything still unwinding after the budget finishes in the background (its tokens are already cancelled).
    const int DisconnectBudgetMilliseconds = 3000;
    internal static void WithinBudget(Task task, System.Diagnostics.Stopwatch budget, int totalMilliseconds = DisconnectBudgetMilliseconds)
    {
        int left = totalMilliseconds - (int)budget.ElapsedMilliseconds;
        try { if (left > 0) task.Wait(left); } catch (Exception) { }
    }
    static Task DisposeWhenStarted<T>(Task<T> starting) where T : IAsyncDisposable =>
        starting.ContinueWith(t => t.IsCompletedSuccessfully ? t.Result.DisposeAsync().AsTask() : Task.CompletedTask, TaskScheduler.Default).Unwrap();

    void Disconnect()
    {
        var budget = System.Diagnostics.Stopwatch.StartNew();
        generation++;
        if (usbVideoMeter is not null && player is not null) player.Manager.OnMediaPacket -= usbVideoMeter.Observe;
        usbVideoMeter = null;
        controller?.Dispose(); controller = null;
        appControlOn = false; Program.AppControlActive = false;
        bridgeLifetime?.Cancel();
        if (browserStarting is not null)
        {
            WithinBudget(DisposeWhenStarted(browserStarting), budget);
            browserStarting = null;
        }
        if (browser is not null)
        {
            WithinBudget(browser.DisposeAsync().AsTask(), budget);
            browser = null;
        }
        if (bridgeStarting is not null)
        {
            WithinBudget(DisposeWhenStarted(bridgeStarting), budget);
            bridgeStarting = null;
        }
        if (bridge is not null)
        {
            WithinBudget(bridge.DisposeAsync().AsTask(), budget);
            bridge = null;
        }
        bridgeLifetime?.Dispose(); bridgeLifetime = null;
        session?.Cancel();
        punch?.Dispose(); usbSource = null;
        Program.ControllerInputForwardingActive = false;
        Owner.ApplyImguiSettings();
        if (connecting is not null)
        {
            WithinBudget(connecting.ContinueWith(t => { if (t.IsCompletedSuccessfully) try { t.Result.Dispose(); } catch (Exception) { } }, TaskScheduler.Default), budget);
            connecting = null;
        }
        if (recorder is not null && player is not null)
        {
            try { StopRecording(); } catch (Exception ex) { error = L("La grabación no se pudo terminar: ", "The recording could not finish: ") + ex.Message; }
        }
        player?.Destroy(Math.Max(0, DisconnectBudgetMilliseconds - (int)budget.ElapsedMilliseconds)); player = null;
        session?.Dispose(); session = null; punch = null; puestos = null;
        status = "Ready";
        rotation = 0; streamMenu = false; infoOpen = inviteOpen = viewersOpen = upscaleOpen = false;
        nextScan = ImGui.GetTime() + 2;
    }
    void BeginConnection(Func<CancellationTokenSource, Task<PlayerManager>> connect, bool viaUsb)
    {
        if (viaUsb) usbDesde = ImGui.GetTime(); else wifiEn = 0;
        error = ""; usbSession = viaUsb; focusPending = true;   // the connecting screen's Cancel takes the focus
        session = CancellationTokenSource.CreateLinkedTokenSource(lifetime.Token);
        session.CancelAfter(65000);
        status = viaUsb ? "" : L("Conectando…", "Connecting…");
        connecting = Task.Run(() => connect(session));
    }
    FieldSpec? joinIdSpec, joinPasswordSpec;
    int lastJoinFrame = -10;   // the frame the Join page was last drawn: a gap means it has just been opened

    // The two code boxes. A full Session ID moves on to the Password; a full Password hides the keyboard and highlights Join.
    FieldSpec JoinSpec(bool password)
    {
        if (joinIdSpec is null || joinPasswordSpec is null)
        {
            joinIdSpec = new() { Id = "Session ID", Title = "ID", Get = () => id, Set = value => id = value, Kind = KbKind.Code, Max = 5 };
            joinPasswordSpec = new() { Id = "Password", Title = L("Clave", "Password"), Get = () => this.password, Set = value => this.password = value, Kind = KbKind.Code, Max = 5 };
            joinIdSpec.Next = () => GoTo(joinPasswordSpec);
            joinPasswordSpec.Previous = () => GoTo(joinIdSpec);
            joinPasswordSpec.Next = () => { CloseKeyboard(); activeField = ""; joinHighlight = true; };
        }
        joinIdSpec.Masked = joinPasswordSpec.Masked = () => Program.Options.StreamerMode;
        return password ? joinPasswordSpec : joinIdSpec;
    }

    // Saved consoles. The Join page lists them beside the two code boxes; choosing one joins at once.
    int favoriteScroll;

    void SaveFavorite(string name)
    {
        var list = Program.Options.Favorites;
        name = name.Trim();
        if (name.Length == 0) name = id;
        var existing = list.Find(f => f.Id == id);
        if (existing is null) list.Add(new FavoriteConsole { Name = name, Id = id, Password = password });
        else { existing.Name = name; existing.Password = password; }
    }

    void Join()
    {
        try
        {
            id = id.Trim().ToUpperInvariant(); password = password.Trim().ToUpperInvariant();
            PunchSource.ValidateCredentials(id, password);
            if (Uri.TryCreate(server.Trim(), UriKind.Absolute, out var secure) && secure.Scheme == "https")
            {
                Program.Options.LastRelayServer = server; Program.Options.LastRelayId = id; Program.Options.LastRelayPassword = password;
                SystemUtil.StoreSettingsString(Program.Options.SerializeToJson());
                int secureGeneration = generation;
                BeginConnection(async token =>
                {
                    punch = await BridgeJoinConnector.Connect(secure, id, password,
                        new StreamingOptions { Kind = StreamKind.Both, AudioBatching = 1, UseNALReplay = false }, token.Token,
                        message: text => Owner.PostAction(() => { if (generation == secureGeneration && connecting is not null) status = text; }));
                    return new PlayerManager(punch, token);
                }, false);
                return;
            }
            string serverHost = ""; int port = 0;   // none: the code is enough
            if (server.Length > 0 && !NxRemotePlay.Client.Core.ServerAddress.TryParse(server, out serverHost, out port))
                throw new ArgumentException(L("Pon la dirección de tu servidor en Ajustes, Conexión.", "Set your server's address in Settings, Connection."));
            var address = new[] { serverHost, port.ToString() };
            Program.Options.LastRelayServer = server;
            Program.Options.LastRelayId = id;
            Program.Options.LastRelayPassword = password;
            SystemUtil.StoreSettingsString(Program.Options.SerializeToJson());
            int current = generation;
            BeginConnection(async token =>
            {
                var source = new PunchSource(address[0], port, id, password,
                    new StreamingOptions { Kind = StreamKind.Both, AudioBatching = 1, UseNALReplay = false, UseNALReplayOnlyOnKeyframes = false }, token.Token);
                punch = source;
                source.OnMessage += message => Owner.PostAction(() => { if (generation == current && connecting is not null) status = message; });
                await source.Connect();
                return new PlayerManager(source, token);
            }, false);
        }
        catch (Exception ex) { error = ex.Message; }
    }
    void Poll()
    {
        PollRespaldo();
        if (recorder?.Failure is { } recordingFailure)
        {
            StopRecording();
            Notify(L("Se paró la grabación", "Recording stopped"), L("No se pudo escribir: ", "It could not be written: ") + recordingFailure, Bad, 8, sidebar: true);
        }
        if (player is not null && !usbSession && punch is not null) status = punch.Route;
        if (connecting?.IsCompleted == true)
        {
            var result = connecting; connecting = null;
            try
            {
                var manager = result.GetAwaiter().GetResult();
                if (session!.IsCancellationRequested) { manager.Dispose(); session.Token.ThrowIfCancellationRequested(); }
                session!.CancelAfter(Timeout.Infinite);
                int current = generation;
                void Failed(string text) => Owner.PostAction(() =>
                {
                    Program.LogError("session", text);
                    if (generation != current || player is null) return;
                    bool wasUsb = usbSession;
                    Disconnect();
                    if (wasUsb && CorteUsb()) return;
                    if (wasUsb)
                    {
                        error = "";
                        Notify(L("Se desconectó la Switch", "The Switch disconnected"), autoUsb ? L("Se abre sola cuando la vuelvas a conectar", "It opens again when you plug it back in") : L("Entra a Conectar por USB para volver a jugar", "Choose Connect by USB to play again"), Bad, 8, group: "usb");
                    }
                    else
                    {
                        error = text;
                        var (ft, fd) = SplitNotice(text);
                        Notify(L("Se cortó la conexión", "Connection ended"), Tr(fd.Length > 0 ? fd : ft), Bad, 8);
                    }
                });
                manager.OnFatalError += ex => { Program.LogError("session", ex); Failed(L("Se cortó la conexión. ", "The connection ended. ") + Tr(ex.Message)); };
                if (usbSession)
                {
                    // StreamManager reports a failed USB read before calling Source.Flush(),
                    // which owns the reconnect attempt. Treating that warning as fatal here
                    // cancelled the attempt before the device could be reopened.
                    int recoveryPending = 0;
                    manager.OnErrorMessage += message =>
                    {
                        bool reconnecting = message.StartsWith("Error reading next packet:", StringComparison.Ordinal)
                            || message.StartsWith("USB warning:", StringComparison.Ordinal);
                        if (reconnecting) Interlocked.Exchange(ref recoveryPending, 1);
                        Owner.PostAction(() =>
                        {
                            if (generation != current || player is null) return;
                            if (reconnecting) { status = "USB Viewer: reconnecting"; Notify(L("Se desconectó la Switch", "The Switch disconnected"), L("Volviendo a conectar…", "Trying to reconnect…"), Warn, 6, group: "usb", top: true); }
                            else error = message;
                        });
                    };
                    manager.OnMediaPacket += packet =>
                    {
                        if (packet.Header.IsError || Interlocked.Exchange(ref recoveryPending, 0) != 1) return;
                        Owner.PostAction(() =>
                        {
                            if (generation != current || player is null) return;
                            error = "";
                            Notify(L("Ya volvió", "It's back"), L("Sigue jugando", "Keep playing"), Good, 3, group: "usb", top: true);
                            status = bridge?.Available == true ? "Bridge Mode • " + usbSource!.SessionId
                                : browser is not null ? "USB • Browser sharing ready" : "USB Viewer";
                        });
                    };
                }
                if (usbSession) usbSala = Codigo(); else wifiIntentos = 0;
                if (usbSession) { usbVideoMeter = new VideoBitrateMeter(); manager.OnMediaPacket += usbVideoMeter.Observe; }
                try { player = new PlayerCore(manager, false); player.ResolutionChanged(); player.Start(); }
                catch { manager.Dispose(); throw; }
                status = usbSession ? "USB Viewer" : punch!.Route;
                if (usbSession) Notify(L("Switch conectada", "Switch connected"), "", Good, 3, group: "usb", top: true);
                else if (Program.Options.Favorites.Find(f => f.Id == id) is { } joined) { joined.LastUsed = DateTimeOffset.UtcNow.ToUnixTimeSeconds(); joined.Password = password; SaveSettings(); }
                if (usbSession) bridgeLifetime = CancellationTokenSource.CreateLinkedTokenSource(session.Token);
                if (usbSession && usbSource is { } source && (source.SupportsDelegation || source.CanEnroll))
                {
                    var token = bridgeLifetime.Token;
                    status = source.CanEnroll ? "USB Viewer: setting up bridge ownership (first time)" : "USB Viewer: connecting bridge";
                    bridgeStarting = Task.Run(async () =>
                    {
                        // Only for a server of the user's own: a console with no owner key yet gets one the first time it is plugged in.
                        if (server.Length > 0) try
                        {
                        if (source.CanEnroll)
                            await OwnerKeyEnrollment.Run(source, server, token, text => Owner.PostAction(() => { if (generation == current && player is not null) status = text; }));
                        var destination = Uri.TryCreate(server.Trim(), UriKind.Absolute, out var secure) && secure.Scheme == "https" ? secure : NativeOwnerClient.ParseAddress(server);
                        await Dns.GetHostAddressesAsync(destination.Host, AddressFamily.InterNetwork, token);
                        }
                        // Without the server the room still opens for guests who join with the code directly.
                        catch (Exception ex) when (Program.Options.DirectConnection && !token.IsCancellationRequested) { Program.LogError("bridge", "server: " + ex.GetBaseException().Message); }
                        using var routeSocket = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp);
                        try { routeSocket.Connect(IPAddress.Parse("1.1.1.1"), 53); } catch (SocketException) { routeSocket.Bind(new IPEndPoint(IPAddress.Loopback, 0)); }   // sends nothing: asks which address this computer uses
                        var address = ((IPEndPoint)routeSocket.LocalEndPoint!).Address;
                        var next = new DesktopBridgeSession(source, manager, server, address, new RTCConfiguration(), token);
                        next.Status += text => Owner.PostAction(() => { if (generation == current && player is not null) status = text; });
                        return next;
                    }, token);
                }
                else if (usbSession) error = L("Todavía no se puede invitar. Actualiza OQB Remote Play en la Switch.", "Inviting isn't available yet. Update OQB Remote Play on the Switch.");
                if (manager.InputSink is { SupportsInput: true } input)
                {
                    controller = new PunchController(input);
                    Program.ControllerInputForwardingActive = Program.Options.DesktopGamepad;
                    Owner.ApplyImguiSettings();
                }
                // With the Switch in this same home, the page with the ID and password works right away, as it does by cable.
                if (usbSession ? bridgeStarting is null : punch!.Route == "Local network") StartBrowser(manager);
            }
            catch (Exception ex)
            {
                // the reason with its cause, once per distinct reason a minute: a USB attempt is repeated every few seconds
                string reason = ex.GetBaseException().Message;
                if (ex is not OperationCanceledException && (reason != loggedConnectFailure || Environment.TickCount64 - loggedConnectFailureAt > 60000))
                {
                    loggedConnectFailure = reason; loggedConnectFailureAt = Environment.TickCount64;
                    Program.LogError("connect", (usbSession ? "USB: " : "network: ") + ex);
                }
                bool cutUsb = usbSession, cancelled = ex is OperationCanceledException;
                Disconnect();
                if (!cancelled && (cutUsb ? CorteUsb() : ReintentaWifi())) return;
                error = ex is OperationCanceledException ? L("La conexión se canceló o tardó demasiado.", "The connection was cancelled or took too long.") : ex.Message;
            }
        }
        if (bridgeStarting?.IsCompleted == true)
        {
            var started = bridgeStarting; bridgeStarting = null;
            try
            {
                bridge = started.GetAwaiter().GetResult();
                controller?.Dispose(); controller = new PunchController(bridge.Input);
                status = bridge.Available ? "Bridge Mode • " + usbSource!.SessionId : "USB Viewer: connecting bridge";
            }
            catch (Exception ex) { status = "USB Viewer"; error = L("No se pudo abrir la sala: ", "The room could not open: ") + Tr(ex.GetBaseException().Message); }
            if (player is not null) StartBrowser(player.Manager);
        }
        if (browserStarting?.IsCompleted == true)
        {
            var started = browserStarting; browserStarting = null;
            try
            {
                browser = started.GetAwaiter().GetResult();
                controller?.Dispose(); controller = new PunchController(browser.Input);
                if (usbSession) status = bridge?.Available == true ? "Bridge Mode • " + usbSource!.SessionId : "USB • Browser sharing ready";
            }
            // Opened by itself, nobody is waiting for it: Invitar tries again and says why.
            catch (Exception ex) when (!usbSession && !inviteOpen) { Program.LogError("browser", ex.GetBaseException().Message); }
            catch (Exception ex) { enlaceFallo = true; error = L("No se puede jugar desde el navegador: ", "Playing from a browser isn't available: ") + Tr(ex.GetBaseException().Message); }
        }
        NombreEnSala();
        if (browser is not null && !browser.Active)
        {
            _ = browser.DisposeAsync().AsTask().ContinueWith(t => _ = t.Exception, TaskScheduler.Default); browser = null; // never block the UI thread on the shutdown (three-second rule)
            controller?.Dispose(); controller = bridge is not null ? new PunchController(bridge.Input) : usbSource is not null ? new PunchController(usbSource) : punch is not null ? new PunchController(punch) : null;
            enlaceFallo = true;
            Notify(L("Se cerró la entrada por navegador", "Browser access closed"), usbSession ? L("Vuelve a conectar el USB para abrirla", "Reconnect USB to open it again") : L("Toca Invitar para abrirla otra vez", "Choose Invite to open it again"), Warn, 6, group: "usb", top: true);
        }
        if (scanning?.IsCompleted == true)
        {
            var result = scanning; scanning = null;
            try
            {
                var device = result.GetAwaiter().GetResult();
                bool busy = usbSession && (player is not null || connecting is not null);
                if (device is not null)
                {
                    bool open = !busy && (usbManual || autoUsb && !usbInestable && (!usbHold || usbHoldUnplugged));
                    if (!open) { device.Dispose(); if (busy) usbManual = false; }
                    else
                    {
                        usbHold = false; usbHoldUnplugged = false; usbManual = false;
                        if (player is not null || connecting is not null) Disconnect();
                        BeginConnection(async token =>
                        {
                            var source = new UsbStreamingSource(device, Program.Options.Streaming.Clone(), token.Token, negotiateControls: true, negotiateOwner: true, failFast: true);
                            try { await source.Connect(); usbSource = source; return new PlayerManager(source, token); }
                            catch { source.Dispose(); throw; }
                        }, true);
                    }
                }
                else
                {
                    if (usbHold) usbHoldUnplugged = true;
                    if (page != Page.Usb) usbManual = false;   // the USB page keeps looking for as long as it is open
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine("USB detection failed: " + ex);
                usbError = L("No se puede usar el USB. Falta una parte de la app: descárgala completa.", "USB can't be used. Part of the app is missing: download it in full.");
                usbUnavailable = true;
            }
            nextScan = ImGui.GetTime() + 2;
        }
        if (driverInstall is not null)
        {
            if (!driverNoted) { driverNoted = true; Notify(L("Instalando el controlador USB", "Installing the USB driver"), L("Windows te va a pedir permiso", "Windows will ask for your permission"), Warn, 10, group: "usb"); }
            if (driverInstall.IsCompleted)
            {
                var finished = driverInstall; driverInstall = null; driverNoted = false; nextScan = 0;
                string note = finished.IsCompletedSuccessfully ? finished.Result : L("No se pudo instalar: ", "It could not be installed: ") + (finished.Exception?.GetBaseException().Message ?? "unknown error");
                Console.WriteLine(note);
                Notify(L("Controlador USB", "USB driver"), Tr(note), Warn, 10, group: "usb");
            }
        }
        if ((autoUsb || usbHold || usbManual) && !usbUnavailable && driverInstall is null && !(usbSession && (player is not null || connecting is not null)) && scanning is null && ImGui.GetTime() >= nextScan)
            scanning = Task.Run(() =>
            {
                usb ??= new DvrUsbContext(UsbLogLevel.None);
                using var devices = usb.FindNxRemotePlayDevices();
                if (devices.Count == 0)
                {
                    // A Switch that Windows can see but has no driver for never reaches libusb: install the driver once.
                    if (!driverTried && WinUsbDriver.GetState() == UsbDriverState.Missing)
                    {
                        driverTried = true;
                        driverInstall = WinUsbDriver.InstallAsync(lifetime.Token);
                    }
                    return null;
                }
                var selected = devices[0]; devices.ExcludeFromDispose(selected); return selected;
            }, lifetime.Token);
    }

    // The browser's way in opens with the session by USB and with a Switch in this same home. In a room joined over the internet, which may be
    // someone else's, it opens when Invitar is chosen, never by itself.
    bool enlaceFallo;   // it could not open: not tried again until the invitation is opened again
    void StartBrowser(StreamManager manager)
    {
        IInputSink? source = usbSession ? usbSource : punch;
        if (!Program.Options.DesktopBrowserSharing || source is null || session is null || browserStarting is not null || browser is not null) return;
        bridgeLifetime ??= CancellationTokenSource.CreateLinkedTokenSource(session.Token);
        var (code, pass) = Codigo();
        if (!usbSession && punch is { Console: { } console } first)
            source = puestos = new OwnPlaces(first, console, token => new PunchSource("", 0, code, pass,
                new StreamingOptions(), token),
                index => browser?.Viewers.Kick(index), bridgeLifetime.Token);
        browserStarting = DesktopBrowserSession.Start(source, code, pass, manager, Program.Options.DesktopBrowserPort,
            bridgeLifetime.Token, bridge?.Input, server, Program.Options.DesktopBrowserPublicSharing,
            Program.Options.DesktopBrowserRouterMapping, Program.Options.DesktopBrowserMediaPort, Program.Options.DesktopBrowserCertificatePath,
            Program.Options.DesktopBrowserAutomaticCertificate, Program.Options.DesktopBrowserCertificateAgreementAccepted, bridge?.Viewers,
            !usbSession && Program.Options.DirectConnection ? Program.Options.DirectNetworks : null);
    }
    // The size of a text in the shared menus' own units (Tx, Ui and the cards over the stream): made for the old typeface, so scaled.
    const float Nominal = .76f;
    void Text(string text, float x, float y, float size, bool bold = false, uint? color = null)
    {
        if (string.IsNullOrEmpty(text)) return;
        draw.AddText(bold ? Owner.DesktopBold : Owner.DesktopFont, size * Nominal * scale, At(x, y), color ?? White, text);
    }
    void CenterText(string text, float x, float y, float width, float size, bool bold = false, uint? color = null) =>
        Text(text, x + (width - Measure(text, size, bold).X) / 2, y, size, bold, color);
    Vector2 Measure(string text, float size, bool bold = false)
    {
        if (string.IsNullOrEmpty(text)) return Vector2.Zero;
        ImGui.PushFont(bold ? Owner.DesktopBold : Owner.DesktopFont);
        var measured = ImGui.CalcTextSize(text) * (size * Nominal / ImGui.GetFontSize());
        ImGui.PopFont(); return measured;
    }
    // One highlight at a time: while a keyboard or controller moves the focus only the focused item is highlighted; while the mouse is
    // in use only the hovered one is.
    // With a controller the focused item is shown from the start, before any stick or D-pad movement.
    bool FocusRingOn => ImGui.GetIO().NavVisible || padMode;
    bool Highlighted(bool hovered, bool focused) => FocusRingOn ? focused : hovered;

    // A new page has no focused item (the one that was focused is gone): the page's first item asks for the focus once, so a controller
    // sees it at once. Items call this just before they are drawn.
    bool focusPending;
    Page shownPage = Page.Home;
    void TakeFocusIfPending(bool wanted)
    {
        if (!wanted || !focusPending) return;
        focusPending = false;
        ImGui.SetKeyboardFocusHere();
    }

    // ImGui only acts on A after the first D-pad press, so A on the item that is already shown as focused is handled here.
    bool PadPressed(bool focused) =>
        focused && padMode && !ImGui.GetIO().NavVisible && (ImGui.IsKeyPressed(ImGuiKey.Space, false) || ImGui.IsKeyPressed(ImGuiKey.Enter, false));

    public override void Draw()
    {
        Poll();
        drawFrame++;
        // Full screen is full screen: no interface until it is asked for (H, or the Guide button in app mode); leaving it brings the interface back.
        if (!Program.Options.UncapStreaming && (player is not null) != streamPaced) { streamPaced = player is not null; Owner.SetRenderPace(streamPaced ? StreamPace : MenuPace); }
        if (player is not null && Program.SdlCtx.IsFullscreen != wasFullscreen) { wasFullscreen = Program.SdlCtx.IsFullscreen; hideText = wasFullscreen; }
        var size = ImGui.GetIO().DisplaySize;
        ImGui.GetStyle().Colors[(int)ImGuiCol.ModalWindowDimBg] = Vector4.Zero;   // pop-ups that dim the page draw their own scrim
        UpdatePadMode();
        if (shownPage != page) { shownPage = page; focusPending = true; }
        scale = Math.Min(size.X / 1280, size.Y / 720);
        origin = (size - new Vector2(1280, 720) * scale) / 2;
        ImGui.SetNextWindowPos(Vector2.Zero); ImGui.SetNextWindowSize(size);
        ImGui.PushStyleColor(ImGuiCol.WindowBg, new Vector4(0, 0, 0, 0));
        ImGui.PushStyleVar(ImGuiStyleVar.WindowBorderSize, 0);
        ImGui.Begin("OQB Remote Play", ImGuiWindowFlags.NoDecoration | ImGuiWindowFlags.NoMove | ImGuiWindowFlags.NoSavedSettings | ImGuiWindowFlags.NoScrollbar);
        ImGui.PopStyleVar();
        ImGui.PopStyleColor(); draw = ImGui.GetWindowDrawList();
        PollFolderPick();
        RememberVolume();
        SyncUsbBitrate();
        if (player is not null)
        {
            if (controller is not null)
            {
                controller.GuideMode = Program.Options.GuideButton;
                KeyboardTurn();
                controller.Poll(ImGui.GetTime(), Program.Options.DesktopGamepad);
                if (controller.AppControl != appControlOn) SetAppControl(controller.AppControl, true);
            }
            else if (appControlOn) SetAppControl(false, false);
            if (streamSettings)
            {
                // Settings opened from the stream screen: a full-window page over the (hidden) picture; Back returns to the stream.
                draw.AddRectFilled(Vector2.Zero, size, Fondo);
                Settings();
            }
            else StreamScreen(size);
        }
        else
        {
            draw.AddRectFilled(Vector2.Zero, size, Fondo);
            EnLienzo();
            bool wasConnecting = connecting is not null;
            Page drawn = page;
            if (wasConnecting) ConnectingPage();
            else if (page == Page.Home) HomePage();
            else if (page == Page.Join) JoinPage();
            else if (page == Page.Usb) UsbPage();
            else Settings();
            if (!wasConnecting && drawn != Page.Settings)
            {
                // Errors are centred cards in the pop-up style (one at a time), over the footer; the server's announcements scroll there
                // on the first page while there is none.
                string shown = error.Length > 0 ? error : drawn == Page.Usb ? "" : usbError;
                if (drawn == Page.Home && shown.Length == 0) Banner(At(pieIzquierda + 24, 0).X, At(pieDerecha - 24, 0).X, At(0, 682.5f).Y, 20 * scale);
                if (shown.Length > 0) ErrorCard(Tr(shown), 640, 652);
            }
            u = Math.Clamp(scale, .72f, 1.6f);
            DrawToasts(size, 8 * scale);   // pop-ups (USB events, folder saved) sit over the header
        }
        EditPopup();
        UpdatePopup();
        modalOpen = ImGui.IsPopupOpen("Edit setting") || ImGui.IsPopupOpen("OnScreenKeyboard") || ImGui.IsPopupOpen(UpdatePopupId);
        if (controller is not null && player is not null && !streamSettings)
        {
            // Touch follows the picture wherever the viewport puts it (rotation included).
            var shown = player.ScreenRect;
            var local = ImGui.GetIO().MousePos - new Vector2(shown.X, shown.Y);
            bool inside = shown.W > 0 && shown.H > 0 && local.X >= 0 && local.Y >= 0 && local.X < shown.W && local.Y < shown.H;
            bool pressed = ImGui.IsMouseDown(ImGuiMouseButton.Left) && !streamMenu && !inviteOpen && !viewersOpen && !ImGui.IsAnyItemHovered() && inside;
            float nx = inside ? local.X / shown.W : 0, ny = inside ? local.Y / shown.H : 0;
            (float x, float y) = rotation switch { 1 => (ny, 1 - nx), 2 => (1 - nx, 1 - ny), 3 => (1 - ny, nx), _ => (nx, ny) };
            controller.Touch(pressed, (ushort)Math.Clamp((int)(x * 1280), 0, 1279), (ushort)Math.Clamp((int)(y * 720), 0, 719));
        }
        DrawHoverHint();
        // While it plays, Space, Enter and the arrows must not press the buttons of this window.
        if (KeyboardInGame) ImGui.GetIO().ConfigFlags &= ~ImGuiConfigFlags.NavEnableKeyboard;
        else ImGui.GetIO().ConfigFlags |= ImGuiConfigFlags.NavEnableKeyboard;
        if (player is null) keyboardSaid = null;
        ImGui.End();
    }
    // Once per start, outside a stream: a newer release is out. The Mac app installs it by itself (SelfUpdate); elsewhere, and where it
    // can't, the button opens the downloads page.
    const string UpdatePopupId = "Update available";
    bool updatePopupShown, updateEnded;
    double updateFrom = -1;
    void ShowUpdate() => updatePopupShown = false;
    void UpdatePopup()
    {
        if (!updateEnded && ImGui.GetTime() > .5)
        {
            updateEnded = true;
            var ended = SelfUpdate.Finished();
            if (ended == SelfUpdate.Outcome.Updated) Notify(L("Listo, ya tienes la ", "Done, you now have ") + UpdateCheck.Short(UpdateCheck.FullVersion), L("Tus consolas y ajustes siguen igual.", "Your consoles and settings are unchanged."), Good, 8);
            else if (ended == SelfUpdate.Outcome.WentBack) { updatePopupShown = true; Notify(L("La versión nueva no abrió", "The new version did not open"), L("Volviste a la ", "You are back on ") + UpdateCheck.Short(UpdateCheck.FullVersion) + ".", Bad, 12); }
        }
        if (updateEnded && !updatePopupShown && UpdateCheck.Current == UpdateCheck.State.Available && player is null && connecting is null && !ImGui.IsPopupOpen("Edit setting"))
        {
            updatePopupShown = true;
            ImGui.OpenPopup(UpdatePopupId);
        }
        var size = ImGui.GetIO().DisplaySize;
        ImGui.SetNextWindowPos(Vector2.Zero); ImGui.SetNextWindowSize(size);
        ImGui.PushStyleColor(ImGuiCol.PopupBg, new Vector4(0, 0, 0, 0));
        ImGui.PushStyleVar(ImGuiStyleVar.PopupBorderSize, 0); ImGui.PushStyleVar(ImGuiStyleVar.WindowPadding, Vector2.Zero);
        bool open = ImGui.BeginPopupModal(UpdatePopupId, ImGuiWindowFlags.NoDecoration | ImGuiWindowFlags.NoMove | ImGuiWindowFlags.NoSavedSettings | ImGuiWindowFlags.NoScrollbar);
        ImGui.PopStyleVar(2); ImGui.PopStyleColor();
        if (!open) return;
        var saved = draw; draw = ImGui.GetWindowDrawList();
        EnLienzo();
        draw.AddRectFilled(Vector2.Zero, size, Hex(0x05040A, .72f));
        Caja(240, 190, 800, 320, 24, Hex(0x100E15)); Ficha(240, 190, 800, 320, 900, 250, 200, .7f);
        Foto("ic_switch", 830, 215, 150, 150);
        string mine = UpdateCheck.Short(UpdateCheck.FullVersion), next = UpdateCheck.Short(UpdateCheck.Latest);
        uint soft = Hex(0xC4CBD6);
        bool leave = false;
        void Title(string text) => Letrero(text, 282, 248, 50, Blanco, 0, Letra.Titulo, 1);
        if (SelfUpdate.Busy)
        {
            bool loading = SelfUpdate.Current == SelfUpdate.Step.Downloading;
            float part = loading ? (float)(SelfUpdate.Done / (double)UpdateCheck.MacDownload!.Size) : 1;
            Title(L("ACTUALIZANDO", "UPDATING"));
            Letrero(loading ? L("Descargando la ", "Downloading ") + next : L("Instalando la ", "Installing ") + next, 282, 304, 18.5f);
            Letrero(L("Al terminar, la app se cierra y se abre sola.", "When it finishes, the app closes and opens by itself."), 282, 336, 16, soft);
            Caja(282, 368, 716, 14, 7, Hex(0xFFFFFF, .14f));
            if (part > .02f) Caja(282, 368, 716 * part, 14, 7, Lima);
            if (loading)
            {
                Letrero($"{SelfUpdate.Done / 1_000_000} {L("de", "of")} {UpdateCheck.MacDownload!.Size / 1_000_000} MB", 998, 438, 18, soft, 2);
                if (Boton("Cancel update", L("Cancelar", "Cancel"), 282, 412, 190, tone: Tono.Borde, first: true)) { SelfUpdate.Cancel(); leave = true; }
            }
            // The window closes like with its own button, once the bar has been seen full; the helper does the rest.
            if (SelfUpdate.Current == SelfUpdate.Step.Restarting)
            {
                if (updateFrom < 0) updateFrom = ImGui.GetTime();
                else if (ImGui.GetTime() - updateFrom > .6) { var quit = new SDL2.SDL.SDL_Event { type = SDL2.SDL.SDL_EventType.SDL_QUIT }; SDL2.SDL.SDL_PushEvent(ref quit); updateFrom = double.MaxValue; }
            }
        }
        else if (SelfUpdate.Current == SelfUpdate.Step.Failed)
        {
            Title(L("NO SE PUDO ACTUALIZAR", "COULD NOT UPDATE"));
            float told = Parrafo(SelfUpdate.Problem, 282, 304, 18.5f, 540);
            Letrero(L("Sigues con la ", "You still have ") + mine + L(", que funciona igual.", ", which works as before."), 282, 310 + told, 16, soft);
            if (Boton("Try the update again", L("Reintentar", "Try again"), 282, 412, 210, first: true)) SelfUpdate.Start();
            if (Boton("Open releases page", L("Ver la descarga", "See the download"), 512, 412, 230, tone: Tono.Borde)) { SystemUtil.OpenURL(UpdateCheck.ReleasesPage); leave = true; }
            if (Boton("Later", L("Después", "Later"), 762, 412, 170, tone: Tono.Borde) || ImGui.IsKeyPressed(ImGuiKey.Escape)) leave = true;
            if (leave) SelfUpdate.Forget();
        }
        else
        {
            bool alone = SelfUpdate.Possible;
            Title(L("HAY UNA VERSIÓN NUEVA", "A NEW VERSION IS OUT"));
            Letrero(L("Tienes la ", "You have ") + mine + L(" y ya salió la ", " and ") + next + L(".", " is out."), 282, 304, 18.5f);
            if (alone) Parrafo(L("Se instala y se vuelve a abrir sola. Tus consolas y ajustes quedan igual.", "It installs and opens again by itself. Your consoles and settings stay."), 282, 336, 16, 530, soft);
            else Letrero(UpdateCheck.ReleasesPageLabel, 282, 336, 16, soft);
            if (alone ? Boton("Update now", L("Actualizar ahora", "Update now"), 282, 412, 280, first: true) : Boton("Open releases page", L("Ver la descarga", "See the download"), 282, 412, 280, first: true))
            {
                if (alone) SelfUpdate.Start();
                else { SystemUtil.OpenURL(UpdateCheck.ReleasesPage); leave = true; }
            }
            if (Boton("Later", L("Después", "Later"), 582, 412, 190, tone: Tono.Borde) || ImGui.IsKeyPressed(ImGuiKey.Escape)) leave = true;
        }
        if (leave) ImGui.CloseCurrentPopup();
        draw = saved;
        ImGui.EndPopup();
    }
    static void Icon(ImDrawListPtr d, string kind, Vector2 c, float s, uint col)
    {
        float u = s / 2, t = Math.Max(1.5f, s * .075f), dot = .1f * u + t * .4f;
        Vector2 P(float x, float y) => c + new Vector2(x * u, y * u);
        switch (kind)
        {
            case "wifi":
                var o = P(0, .6f);
                d.AddCircleFilled(o, dot * 1.3f, col);
                foreach (var r in new[] { .5f, .9f, 1.3f }) { d.PathArcTo(o, r * u, -MathF.PI * .75f, -MathF.PI * .25f, 16); d.PathStroke(col, ImDrawFlags.None, t); }
                break;
            case "pad":
                d.AddRect(P(-1.15f, -.65f), P(1.15f, .65f), col, .6f * u, ImDrawFlags.RoundCornersAll, t);
                d.AddLine(P(-.85f, 0), P(-.25f, 0), col, t); d.AddLine(P(-.55f, -.3f), P(-.55f, .3f), col, t);
                d.AddCircleFilled(P(.45f, .15f), dot, col); d.AddCircleFilled(P(.8f, -.15f), dot, col);
                break;
            case "globe":
                d.AddCircle(c, 1.05f * u, col, 32, t);
                d.AddLine(P(-1.05f, 0), P(1.05f, 0), col, t);
                Vector2 prev = default;
                for (int i = 0; i <= 24; i++)
                {
                    float a = i * MathF.PI * 2 / 24; var p = P(MathF.Cos(a) * .45f, MathF.Sin(a) * 1.05f);
                    if (i > 0) d.AddLine(prev, p, col, t);
                    prev = p;
                }
                break;
            case "lock":
                d.AddRect(P(-.8f, -.1f), P(.8f, 1f), col, .25f * u, ImDrawFlags.RoundCornersAll, t);
                d.PathArcTo(P(0, -.1f), .5f * u, MathF.PI, MathF.PI * 2, 16); d.PathStroke(col, ImDrawFlags.None, t);
                d.AddCircleFilled(P(0, .45f), dot, col);
                break;
            case "window":
                d.AddRect(P(-1.05f, -.8f), P(1.05f, .8f), col, .22f * u, ImDrawFlags.RoundCornersAll, t);
                d.AddLine(P(-1.05f, -.35f), P(1.05f, -.35f), col, t);
                break;
            case "plug":
                d.AddRect(P(-.6f, -.15f), P(.6f, .6f), col, .15f * u, ImDrawFlags.RoundCornersAll, t);
                d.AddLine(P(-.3f, -.15f), P(-.3f, -.85f), col, t); d.AddLine(P(.3f, -.15f), P(.3f, -.85f), col, t);
                d.AddLine(P(0, .6f), P(0, 1.05f), col, t);
                break;
            case "doc":
                d.AddRect(P(-.75f, -1f), P(.75f, 1f), col, .2f * u, ImDrawFlags.RoundCornersAll, t);
                d.AddLine(P(-.4f, -.4f), P(.4f, -.4f), col, t); d.AddLine(P(-.4f, 0), P(.4f, 0), col, t); d.AddLine(P(-.4f, .4f), P(.1f, .4f), col, t);
                break;
            case "ext":
                d.AddRect(P(-1f, -.7f), P(.5f, 1f), col, .2f * u, ImDrawFlags.RoundCornersAll, t);
                d.AddLine(P(-.1f, .1f), P(1f, -1f), col, t);
                d.AddLine(P(.2f, -1f), P(1f, -1f), col, t); d.AddLine(P(1f, -1f), P(1f, -.2f), col, t);
                break;
            case "router":
                d.AddRect(P(-1.1f, .05f), P(1.1f, .85f), col, .25f * u, ImDrawFlags.RoundCornersAll, t);
                d.AddLine(P(-.6f, .05f), P(-.9f, -.9f), col, t); d.AddLine(P(.6f, .05f), P(.9f, -.9f), col, t);
                d.AddCircleFilled(P(-.55f, .45f), dot, col); d.AddCircleFilled(P(-.15f, .45f), dot, col);
                break;
            case "sliders":
                for (int i = 0; i < 3; i++)
                {
                    float y = -.7f + i * .7f, k = i == 0 ? -.4f : i == 1 ? .5f : -.1f;
                    d.AddLine(P(-1f, y), P(1f, y), col, t); d.AddCircleFilled(P(k, y), .26f * u + t * .3f, col);
                }
                break;
            case "chip":
                d.AddRect(P(-.65f, -.65f), P(.65f, .65f), col, .15f * u, ImDrawFlags.RoundCornersAll, t);
                foreach (var k in new[] { -.3f, .3f })
                {
                    d.AddLine(P(k, -.65f), P(k, -1f), col, t); d.AddLine(P(k, .65f), P(k, 1f), col, t);
                    d.AddLine(P(-.65f, k), P(-1f, k), col, t); d.AddLine(P(.65f, k), P(1f, k), col, t);
                }
                break;
            default: // "ring"
                d.AddCircle(c, 1.05f * u, col, 32, t); d.AddCircle(c, .45f * u, col, 24, t);
                break;
        }
    }
    // The volume set in a stream becomes the one streams start at, kept across restarts. It is saved once it has stayed the
    // same for a second, so a slider drag writes the settings file once.
    int volumeSeen = -1;
    double volumeSeenAt;
    void RememberVolume()
    {
        if (player?.Manager.AudioTarget is not { } audio) return;
        int volume = (int)MathF.Round(audio.Volume * 100);
        double now = ImGui.GetTime();
        if (volume != volumeSeen) { volumeSeen = volume; volumeSeenAt = now; return; }
        if (volume != Program.Options.DefaultVolume && now - volumeSeenAt >= 1)
        {
            Program.Options.DefaultVolume = volume;
            SaveSettings();
        }
    }
    // The USB bitrate choice goes to the console once the stream shows pictures (the console reads control frames from then
    // on) and again whenever it changes, at most four times a second while the slider is dragged.
    int usbBitrateSent = -1;
    double usbBitrateSentAt;
    object? usbBitrateSession;   // the source the choice and the report request went to; a new attachment starts at Auto again
    void SyncUsbBitrate()
    {
        if (usbSource is not { SupportsVideoBitrate: true } source || player?.HasDecodedFrame != true) { if (usbSource is null) usbBitrateSent = -1; return; }
        if (!ReferenceEquals(usbBitrateSession, source))
        {
            usbBitrateSession = source; usbBitrateSent = -1;
            _ = source.RequestRateReports().ContinueWith(t => Program.LogError("usb", "bitrate reports not requested: " + t.Exception?.GetBaseException().Message), TaskContinuationOptions.OnlyOnFaulted);
        }
        int wanted = Program.Options.UsbBitrateKbps;
        double now = ImGui.GetTime();
        if (wanted == usbBitrateSent || now - usbBitrateSentAt < .25) return;
        usbBitrateSent = wanted; usbBitrateSentAt = now;
        _ = source.SendVideoBitrate((uint)Math.Max(0, wanted)).ContinueWith(t => Program.LogError("usb", "bitrate not sent: " + t.Exception?.GetBaseException().Message), TaskContinuationOptions.OnlyOnFaulted);
    }
    // The bitrate as words for the slider and Stream info: "Auto (18 Mb/s now)", "Auto" before the console reports, "25 Mb/s".
    string UsbBitrateText(bool withNow)
    {
        int kbps = Program.Options.UsbBitrateKbps;
        if (kbps > 0) return $"{kbps / 1000} Mb/s";
        uint reported = usbSource is { SupportsRateReport: true } s && s.ReportedAuto ? s.ReportedBps : 0;
        return reported == 0 ? "Auto" : withNow ? L($"Auto (ahora {reported / 1000000.0:F0} Mb/s)", $"Auto ({reported / 1000000.0:F0} Mb/s now)") : $"Auto {reported / 1000000.0:F0}";
    }
    // from Settings: also the running stream, which RememberVolume would otherwise copy back
    void SetVolume(int volume)
    {
        Program.Options.DefaultVolume = volume;
        if (player?.Manager.AudioTarget is { } audio) audio.Volume = volume / 100f;
    }
    void SaveSettings()
    {
        Program.Options.LastRelayServer = server;
        Program.Options.DesktopAutoUsb = autoUsb;
        try { SystemUtil.StoreSettingsString(Program.Options.SerializeToJson()); Owner.ApplyImguiSettings(); }
        catch (Exception ex) { error = L("No se pudieron guardar los ajustes: ", "Could not save the settings: ") + ex.Message; }
    }
    // A centred notice card on the connect / settings pages (same look as the pop-ups); coordinates in the 1280x720 design grid.
    void ErrorCard(string text, float designCx, float designTop)
    {
        u = Math.Clamp(scale, .72f, 1.6f);
        var (title, detail) = SplitNotice(text);
        var (w, h) = NoticeSize(title, detail, 900 * scale, 18, 14, 300);
        var p = At(designCx, designTop);
        DrawNotice(p.X - w / 2, p.Y, w, h, title, detail, Warn, 1, 18, 14);
    }
    public override void RawDraw()
    {
        Program.SdlCtx.ClearScreen();
        player?.DrawAsync(false);
    }
    public override void OnAppBackgrounded() { if (!usbSession && (player is not null || connecting is not null)) Disconnect(); }
    public override void OnKeyPressed(SDL2.SDL.SDL_Keysym key)
    {
        // H works even when the other player hotkeys are disabled: hide/show all text over the stream.
        if (KeyboardInGame && (key.mod & SDL2.SDL.SDL_Keymod.KMOD_CTRL) == 0) return;
        if (player is not null && key.sym == SDL2.SDL.SDL_Keycode.SDLK_h) { hideText = !hideText; return; }
        if (player is null || !Program.Options.PlayerHotkeys) return;
        HandlePlayerKey(key.sym);
    }
    void HandlePlayerKey(SDL2.SDL.SDL_Keycode key)
    {
        if (key == SDL2.SDL.SDL_Keycode.SDLK_s) Screenshot();
        if (key == SDL2.SDL.SDL_Keycode.SDLK_r) ToggleRecording();
        if (key == SDL2.SDL.SDL_Keycode.SDLK_t) Rotate();
        if (key == SDL2.SDL.SDL_Keycode.SDLK_u) CycleUpscaling();
        if (key == SDL2.SDL.SDL_Keycode.SDLK_f) Program.SdlCtx.SetFullScreen(!Program.SdlCtx.IsFullscreen);
        if (player!.Manager.AudioTarget is { } audio)
        {
            if (key == SDL2.SDL.SDL_Keycode.SDLK_UP) audio.Volume = Math.Min(1, audio.Volume + .1f);
            if (key == SDL2.SDL.SDL_Keycode.SDLK_DOWN) audio.Volume = Math.Max(0, audio.Volume - .1f);
        }
    }

    void Screenshot()
    {
        try
        {
            if (player?.Video is null) return;
            bool clipboard = Program.Options.Windows_ScreenToClip ^ Owner.ShiftDown;
            if (clipboard)
            {
                if (OperatingSystem.IsMacOS()) Platform.Specific.Mac.MacDesktop.CopyCapture(player.Video.TargetTexture);
                else
                {
                    using var capture = SDLCapture.CaptureTexture(player.Video.TargetTexture);
                    Platform.Specific.Win.WinClipboard.CopyCapture(capture);
                }
                Notify(L("Captura copiada", "Screenshot copied"), L("Pégala donde quieras", "Paste it anywhere"), Good, 4, sidebar: true);
            }
            else
            {
                Directory.CreateDirectory(Program.Options.ScreenshotsPath);
                string file = Program.Options.GetFilePathForScreenshot();
                SDLCapture.ExportTexture(player.Video.TargetTexture, file);
                Notify(L("Captura guardada", "Screenshot saved"), file, Good, 4, sidebar: true);
            }
            error = "";
        }
        catch (Exception ex) { Notify(L("No se pudo hacer la captura", "The screenshot failed"), ex.Message, Bad, 6, sidebar: true); }
    }
    void Rotate() { player!.RotateClockwise(); rotation = (rotation + 1) % 4; }
    // The recording file and its encoder are opened beside the interface (a hardware encoder takes about half a second to open).
    void ToggleRecording()
    {
        if (player is null || recorderStarting) return;
        if (recorder is not null)
        {
            try { StopRecording(); }
            catch (Exception ex) { error = L("La grabación no se pudo terminar: ", "The recording could not finish: ") + ex.Message; }
            return;
        }
        string path;
        try { Directory.CreateDirectory(Program.Options.RecordingsPath); path = Program.Options.GetFilePathForVideo(); }
        catch (Exception ex) { Notify(L("No se pudo grabar", "The recording failed"), ex.Message, Bad, 6, sidebar: true); return; }
        var manager = player.Manager;
        bool hasVideo = manager.HasVideo, hasAudio = manager.HasAudio, shown = hasVideo && !Program.Options.RecordReceivedStream;
        var area = player.ScreenRect;
        int w = (int)(area.W * Program.SdlCtx.DpiScale.X), h = (int)(area.H * Program.SdlCtx.DpiScale.Y);
        int current = generation;
        recorderStarting = true;
        Task.Run(() =>
        {
            Mp4Output? output = null;
            string? fallback = null, failure = null;
            try
            {
                if (shown)
                {
                    output = new Mp4Output(path, null, hasAudio ? new Mp4AudioTarget() : null, new Mp4ShownVideoTarget(w, h));
                    try { output.Start(); }
                    catch (Exception ex) { output.Dispose(); output = null; fallback = ex.Message; Program.LogError("recording", ex); }
                }
                if (output is null)
                {
                    output = new Mp4Output(path, hasVideo ? new Mp4VideoTarget() : null, hasAudio ? new Mp4AudioTarget() : null);
                    output.Start();
                }
            }
            catch (Exception ex) { output?.Dispose(); output = null; failure = ex.Message; }
            Owner.PostAction(() =>
            {
                recorderStarting = false;
                if (output is null) { Notify(L("No se pudo grabar", "The recording failed"), failure ?? "", Bad, 6, sidebar: true); return; }
                if (generation != current || player is null) { output.Dispose(); return; }
                recorder = output;
                recordingPath = path;
                player.Manager.ChainTargets(output.VideoTarget, output.AudioTarget);
                Mp4ShownVideoTarget.Current = output.ShownTarget;
                recordingStart = ImGui.GetTime();
                Notify(L("Grabando", "Recording"), fallback is null ? path : L("Tal como llega, sin las mejoras de imagen", "As received, without the picture enhancements"), Bad, fallback is null ? 4 : 8, sidebar: true);
            });
        });
    }
    void StopRecording()
    {
        var output = recorder; recorder = null;
        if (output is null) return;
        Mp4ShownVideoTarget.Current = null;
        if (output.ShownTarget is { } shown)
            VideoFlowStats.Append($"recording of the shown picture: {shown.EncoderName}, {shown.Captured} pictures, {shown.Dropped} not recorded, slowest read-back {shown.WorstCaptureMs:F1} ms");
        player!.Manager.UnchainTargets(output.VideoTarget, output.AudioTarget);
        try { output.Stop(); } finally { output.Dispose(); }
        Notify(L("Grabación guardada", "Recording saved"), recordingPath, Good, 4, sidebar: true);
    }
}
