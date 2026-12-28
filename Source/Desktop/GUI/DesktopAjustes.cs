// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Contains code of NX Remote Play, by ElectroTamp and the projects it credits (see README.md).
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using ImGuiNET;
using NxRemotePlay.Client.Core;
using NxRemotePlay.Client.Platform;
using NxRemotePlay.Client.Sources;
using NxRemotePlay.Client.Targets;
using NxRemotePlay.Client.Upscaling;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Numerics;
using static NxRemotePlay.Client.Core.Idioma;

namespace NxRemotePlay.Client.GUI;

// Settings: the six categories on the left, the settings of the chosen one on the right. Also shown over a stream.
internal sealed partial class DesktopView
{
    const int TabCount = 6;
    static (string Icon, string Name, string Desc, string Title) About(int which) => which switch
    {
        0 => ("aj", L("General", "General"), L("Idioma, nombre y carpetas", "Language, name and folders"), L("GENERAL", "GENERAL")),
        1 => ("usb", L("Conexión", "Connection"), L("USB e internet", "USB and internet"), L("CONEXIÓN", "CONNECTION")),
        2 => ("pad", L("Imagen y controles", "Picture and controls"), L("Calidad, sonido y mandos", "Quality, sound and controllers"), L("IMAGEN Y CONTROLES", "PICTURE AND CONTROLS")),
        3 => ("web", L("Navegador", "Browser"), L("Para iPhone, iPad y otros", "For iPhone, iPad and others"), L("NAVEGADOR", "BROWSER")),
        4 => ("chip", L("Avanzado", "Advanced"), L("Casi nunca hace falta", "Rarely needed"), L("AVANZADO", "ADVANCED")),
        _ => ("doc", L("Ayuda", "Help"), L("Versión y más información", "Version and more information"), L("AYUDA", "HELP")),
    };
    int tab;
    bool tabChanged;
    // One row. Get/Set: a switch. Step: a value with an arrow on each side. Activate: what a click does. Value: shown on the right.
    sealed record Item(string Name, string Desc, Func<bool>? Get = null, Action<bool>? Set = null, string Value = "", Action? Activate = null, Action<int>? Step = null);

    List<Item> SettingsItems(int which)
    {
        var opt = Program.Options;
        var items = new List<Item>();
        void Toggle(string name, string desc, Func<bool> get, Action<bool> set) => items.Add(new(name, desc, get, set));
        void Open(string name, string desc, string value, Action activate) => items.Add(new(name, desc, Value: value, Activate: activate));
        void Choice<T>(string name, string desc, Func<T> get, Action<T> set, Func<T, string> label) where T : struct, Enum
        {
            void Move(int by) { var values = Enum.GetValues<T>(); set(values[(Array.IndexOf(values, get()) + by + values.Length) % values.Length]); }
            items.Add(new(name, desc, Value: label(get()), Activate: () => Move(1), Step: Move));
        }
        void Number(Campo field, string desc, int value, int min, int max, int by, Action<int> set, string suffix = "", string zero = "", bool even = false) =>
            items.Add(new(AboutField(field).Title, desc, Value: value == 0 && zero.Length > 0 ? zero : value + suffix,
                Activate: () => AskFor(field, value.ToString(), text =>
                {
                    if (!int.TryParse(text.Trim(), out int typed) || typed < min || typed > max || even && typed % 2 != 0)
                        throw new ArgumentException(even ? L($"Escribe un número par entre {min} y {max}.", $"Enter an even number from {min} to {max}.") : L($"Escribe un número entre {min} y {max}.", $"Enter a number from {min} to {max}."));
                    set(typed);
                }),
                Step: direction => set(Math.Clamp(value + direction * by, min, max))));
        void ApplyCustomServer(string value)
        {
            if (!ServerAddress.TryParse(value, out _, out _)) throw new ArgumentException(L("Escribe una dirección o un nombre, con :puerto si hace falta.", "Enter an address or a name, with :port if needed."));
            opt.CustomServer = value.Trim();
            server = ServerAddress.Effective(opt);
        }
        string next = L(" Al volver a conectar.", " After you reconnect."), restart = L(" Al reiniciar la app.", " After restarting the app.");
        string change = L("Cambiar", "Change"), open = L("Abrir", "Open"), notSet = L("Sin poner", "Not set");
        switch (which)
        {
            case 0:
                {
                    string[] codes = { "", "es", "en" };
                    void Move(int by)
                    {
                        opt.Language = codes[(Math.Max(0, Array.IndexOf(codes, opt.Language ?? "")) + by + codes.Length) % codes.Length];
                        Aplicar(opt.Language);
                        Program.SdlCtx.RefreshTitle();
                    }
                    items.Add(new(L("Idioma", "Language"), L("El de esta computadora, español o inglés.", "This computer's own, Spanish or English."),
                        Value: opt.Language switch { "es" => "Español", "en" => "English", _ => L("Automático", "Automatic") }, Activate: () => Move(1), Step: Move));
                }
                items.Add(new(AboutField(Campo.Nickname).Title, L("Así te ven en la consola a la que entras.", "How you appear on the console you join."), Value: ViewerName.Local(),
                    Activate: () => AskFor(Campo.Nickname, ViewerName.Local(), value => opt.ViewerNickname = ViewerName.Clean(value))));
                Toggle(L("Modo streamer", "Streamer mode"), L("Tapa el ID, la clave y los enlaces mientras transmites o grabas.", "Hides the ID, password and links while you stream or record."), () => opt.StreamerMode, value => opt.StreamerMode = value);
                Toggle(L("Ocultar el número de serie", "Hide the serial number"), L("No muestra el de tu consola en ninguna parte.", "Your console's never shows anywhere."), () => opt.HideSerials, value => opt.HideSerials = value);
                Open(L("Carpeta de capturas", "Screenshots folder"), PathLabel(opt.ScreenshotsPath), change, () => PickFolder(L("Elige la carpeta para las capturas", "Choose the folder for screenshots"), opt.ScreenshotsPath, path => opt.ScreenshotsPath = path));
                Open(L("Carpeta de grabaciones", "Recordings folder"), PathLabel(opt.RecordingsPath), change, () => PickFolder(L("Elige la carpeta para las grabaciones", "Choose the folder for recordings"), opt.RecordingsPath, path => opt.RecordingsPath = path));
                Toggle(L("Copiar las capturas", "Copy screenshots"), L("Van al portapapeles en vez de a la carpeta. Con Mayús haces lo contrario por una vez.", "They go to the clipboard instead of the folder. Hold Shift to do the opposite once."), () => opt.Windows_ScreenToClip, value => opt.Windows_ScreenToClip = value);
                Toggle(L("Grabar tal como llega", "Record as received"), L("Sin las mejoras de imagen. Pesa menos para la computadora.", "Without the picture enhancements. Lighter on the computer."), () => opt.RecordReceivedStream, value => opt.RecordReceivedStream = value);
                break;
            case 1:
                Toggle(L("Abrir sola la Switch", "Open the Switch by itself"), L("En cuanto conectas el cable USB.", "As soon as you plug in the USB cable."), () => autoUsb, value =>
                {
                    autoUsb = value;
                    if (value) { usbUnavailable = false; driverTried = false; usbError = ""; nextScan = 0; }
                });
                Toggle(L("Imagen 1080p por USB", "1080p picture over USB"), L("La consola trabaja como en el dock: su pantalla se apaga y los Joy-Con pegados no responden (en la Lite sí). Al desconectar vuelve a la normalidad.",
                    "The console works as if docked: its screen turns off and attached Joy-Con stop responding (not on the Lite). It goes back to normal when you disconnect."), () => opt.Streaming.UsbDockedPicture, value =>
                {
                    opt.Streaming.UsbDockedPicture = value;
                    ReconnectUsb(value ? L("Imagen 1080p activada", "1080p picture on") : L("Imagen 1080p desactivada", "1080p picture off"));
                });
                Choice(L("Qué recibes por USB", "What you get over USB"), L("Imagen y sonido es lo normal.", "Picture and sound is the usual choice.") + next, () => opt.Streaming.Kind, value => opt.Streaming.Kind = value,
                    kind => kind switch { StreamKind.Video => L("Solo imagen", "Picture only"), StreamKind.Audio => L("Solo sonido", "Sound only"), _ => L("Imagen y sonido", "Picture and sound") });
                Toggle(L("Apagar la pantalla de la consola", "Turn off the console's screen"), L("Mientras juegas aquí. Si no vuelve, toca el botón de encendido de la consola.", "While you play here. If it stays dark, press the console's power button.") + next, () => opt.Streaming.TurnOffConsoleScreen, value => opt.Streaming.TurnOffConsoleScreen = value);
                Toggle(L("Conectar por internet", "Connect over the internet"), L("Los equipos se encuentran con el código, por redes públicas. Apagado, solo en tu red.", "The devices find each other with the code, through public networks. Off: only on your network."), () => opt.DirectConnection, value =>
                {
                    opt.DirectConnection = value;
                    if (usbSession) ReconnectUsb(value ? L("Conexión por internet activada", "Connecting over the internet is on") : L("Conexión por internet desactivada", "Connecting over the internet is off"));
                });
                Toggle(L("Usar un servidor propio", "Use your own server"), L("No hace falta. Solo si tú o un amigo tienen uno.", "Not needed. Only if you or a friend run one."), () => ServerAddress.UsesOwn(opt), value =>
                {
                    opt.UseDefaultServer = !value;
                    server = ServerAddress.Effective(opt);
                    if (value && string.IsNullOrWhiteSpace(opt.CustomServer)) AskFor(Campo.Server, "", ApplyCustomServer);
                });
                items.Add(new(AboutField(Campo.Server).Title, L("Se usa cuando lo de arriba está encendido.", "Used when the switch above is on."),
                    Value: string.IsNullOrEmpty(opt.CustomServer) ? notSet : opt.CustomServer, Activate: () => AskFor(Campo.Server, opt.CustomServer ?? "", ApplyCustomServer)));
                break;
            case 2:
                Toggle(L("Imagen fluida", "Smooth picture"), L("Muestra los cuadros a ritmo parejo. Suma un poquito de retraso.", "Shows the frames at an even pace. Adds a tiny delay."), () => opt.SmoothPlayback, value => opt.SmoothPlayback = value);
                items.Add(new(L("Mejorar la imagen", "Enhance the picture"), L("Más nítida en ventanas grandes. Usa la tarjeta gráfica. Encenderla o apagarla pide reiniciar la app.", "Sharper in large windows. Uses the graphics card. Turning it on or off needs an app restart."),
                    Value: UpscaleName(opt.UpscaleMethod), Activate: () => opt.UpscaleMethod = UpscaleEngine.Cycle(opt.UpscaleMethod, 1), Step: direction => opt.UpscaleMethod = UpscaleEngine.Cycle(opt.UpscaleMethod, direction)));
                Number(Campo.Sharpness, L("Cuánto marca los bordes al mejorar la imagen.", "How strongly it marks edges when enhancing the picture."), opt.UpscaleStrength, 0, 100, 5, value => opt.UpscaleStrength = value);
                Number(Campo.Denoise, L("Calma los bloques y el parpadeo del video. Solo al mejorar la imagen.", "Calms blocks and flicker in the video. Only when enhancing the picture."), opt.UpscaleDenoise, 0, 100, 5, value => opt.UpscaleDenoise = value, zero: L("No", "Off"));
                Choice(L("Ajuste a la ventana", "Fit to the window"), L("Cómo se estira la imagen.", "How the picture is stretched.") + restart, () => opt.RendererScale, value => opt.RendererScale = value,
                    mode => mode switch { SDLScaleMode.Nearest => L("Píxeles", "Pixels"), SDLScaleMode.Best => L("La mejor", "Best"), _ => L("Suave", "Smooth") });
                Number(Campo.Volume, L("Recordamos el último que pusiste.", "We remember the last one you set."), opt.DefaultVolume, 0, 100, 5, SetVolume, " %");
                Choice(L("Salida de sonido", "Sound output"), L("Prueba Compatible si se corta o no se oye.", "Try Compatible if it breaks up or stays silent.") + next, () => opt.AudioPlayerMode, value => opt.AudioPlayerMode = value,
                    mode => mode switch { SDLAudioMode.Compatible => "Compatible", SDLAudioMode.Default => L("Normal", "Normal"), _ => L("Automática", "Automatic") });
                Toggle(L("Ver los FPS en pantalla", "Show FPS on screen"), L("Los cuadros por segundo, en una esquina de la imagen.", "Frames per second, in a corner of the picture."), () => opt.ShowFpsOverlay, value => opt.ShowFpsOverlay = value);
                Toggle(L("Usar el mando de esta computadora", "Use this computer's controller"), L("Lo que conectes aquí juega en la Switch.", "Whatever you connect here plays on the Switch."), () => opt.DesktopGamepad, value => opt.DesktopGamepad = value);
                Toggle(L("Jugar con el teclado", "Play with the keyboard"), L("Mientras no uses un mando. WASD es la palanca, TFGH la cámara y las flechas, la cruz. Espacio o L es A, K es B, I es X y J es Y. Q y E son L y R; U y O son ZL y ZR. Enter es +, Borrar es - y 0 es HOME.",
                    "While you are not using a controller. WASD is the stick, TFGH the camera and the arrows the D-pad. Space or L is A, K is B, I is X and J is Y. Q and E are L and R; U and O are ZL and ZR. Enter is +, Backspace is - and 0 is HOME."), () => opt.DesktopKeyboard, value => opt.DesktopKeyboard = value);
                Toggle(L("Mover la app con el mando", "Move the app with the controller"), L("Para usar los menús sin el ratón.", "To use the menus without a mouse."), () => opt.ControllerInput, value => opt.ControllerInput = value);
                Choice(L("Botón central del mando", "Controller's centre button"), L("HOME, pasar el mando a la app, o las dos: toque corto HOME, medio segundo cambia.", "HOME, hand the controller to the app, or both: a tap is HOME, half a second switches."), () => opt.GuideButton, value => opt.GuideButton = value,
                    mode => mode switch { GuideButtonMode.Home => "HOME", GuideButtonMode.AppControl => L("Cambiar a la app", "Switch to the app"), _ => L("Las dos", "Both") });
                Toggle(L("Atajos del teclado", "Keyboard shortcuts"), L("F pantalla, S captura, R grabar, T girar, U mejorar, H ocultar. Si juegas con el teclado, con Ctrl.", "F screen, S screenshot, R record, T rotate, U enhance, H hide. With Ctrl while you play with the keyboard."), () => opt.PlayerHotkeys, value => opt.PlayerHotkeys = value);
                if (OperatingSystem.IsWindows())
                {
                    Toggle(L("Cámara virtual", "Virtual camera"), L("Tu juego como cámara en OBS, Discord o Zoom. Instálala una vez abajo.", "Your game as a camera in OBS, Discord or Zoom. Install it once below."), () => opt.VirtualCamera, value => { opt.VirtualCamera = value; VirtualCameraFeed.Apply(value); });
                    Open(VirtualCameraFeed.IsInstalled ? L("Quitar la cámara virtual", "Remove the virtual camera") : L("Instalar la cámara virtual", "Install the virtual camera"), L("Solo para tu cuenta. Reinicia los programas que ya estaban abiertos.", "For your account only. Restart programs that were already open."), Tr(VirtualCameraFeed.Status), VirtualCameraFeed.InstallOrRemoveInBackground);
                    Open(VirtualCameraFeed.IsInstalledAllUsers ? L("Quitarla para administrador", "Remove it for administrator") : L("Instalarla para administrador", "Install it for administrator"), L("Si OBS corre como administrador y no la ve. Windows pide permiso.", "If OBS runs as administrator and can't see it. Windows asks for permission."), Tr(VirtualCameraFeed.AllUsersStatus), VirtualCameraFeed.InstallAllUsersOrRemoveInBackground);
                }
                break;
            case 3:
                Toggle(L("Jugar desde el navegador", "Play from a browser"), L("Un iPhone o cualquier equipo entra con tu enlace, sin instalar nada.", "An iPhone or any device joins with your link, with nothing to install.") + next, () => opt.DesktopBrowserSharing, value => opt.DesktopBrowserSharing = value);
                Toggle(L("También por internet", "Over the internet too"), L("El enlace funciona fuera de tu casa. Quien lo tenga entra sin clave: dalo solo a gente conocida.", "The link works away from home. Whoever has it joins without a password: give it only to people you know.") + next, () => opt.DesktopBrowserPublicSharing, value => opt.DesktopBrowserPublicSharing = value);
                Toggle(L("Abrir los puertos del router", "Open the router's ports"), L("Lo pide por ti. Si tu router no puede, ábrelos tú a mano.", "Asks for you. If your router can't, open them by hand."), () => opt.DesktopBrowserRouterMapping, value => opt.DesktopBrowserRouterMapping = value);
                Number(Campo.WebPort, L("El número al final del enlace.", "The number at the end of the link.") + next, opt.DesktopBrowserPort, 1, 65535, 1, value => opt.DesktopBrowserPort = value);
                Number(Campo.MediaPort, L("Por donde viajan la imagen y el sonido (UDP). Número par.", "Where picture and sound travel (UDP). Even number.") + next, opt.DesktopBrowserMediaPort, 2, 65534, 2, value => opt.DesktopBrowserMediaPort = value / 2 * 2, even: true);
                Toggle(L("Quitar el aviso de «no seguro»", "Remove the “not secure” warning"), L("Pide un certificado gratis a Let's Encrypt. Necesita internet, los puertos abiertos y aceptar su acuerdo abajo.", "Gets a free certificate from Let's Encrypt. Needs internet sharing, open ports and the agreement below."), () => opt.DesktopBrowserAutomaticCertificate, value => opt.DesktopBrowserAutomaticCertificate = value);
                Open(L("Acuerdo de Let's Encrypt", "Let's Encrypt agreement"), L("Se abre en tu navegador para que lo leas.", "Opens in your browser so you can read it."), open, () => SystemUtil.OpenURL(Rendezvous.AcmeIpCertificate.AgreementUrl));
                Toggle(L("Acepto el acuerdo", "I accept the agreement"), L("Sin esto no pedimos el certificado.", "Without this we don't request the certificate."), () => opt.DesktopBrowserCertificateAgreementAccepted, value => opt.DesktopBrowserCertificateAgreementAccepted = value);
                items.Add(new(AboutField(Campo.Certificate).Title, L("Opcional: un archivo .pfx tuyo.", "Optional: a .pfx file of your own.") + next, Value: string.IsNullOrEmpty(opt.DesktopBrowserCertificatePath) ? notSet : Path.GetFileName(opt.DesktopBrowserCertificatePath),
                    Activate: () => AskFor(Campo.Certificate, opt.DesktopBrowserCertificatePath ?? "", value => opt.DesktopBrowserCertificatePath = value.Trim())));
                break;
            case 4:
                Toggle(L("Dibujar sin la tarjeta gráfica", "Draw without the graphics card"), L("Si la ventana sale negra o parpadea.", "If the window is black or flickers.") + restart, () => opt.ForceSoftwareRenderer, value => opt.ForceSoftwareRenderer = value);
                Toggle(L("Menús sin límite de cuadros", "Menus without a frame limit"), L("Gasta más. Rara vez se nota.", "Uses more power. Rarely noticeable.") + restart, () => opt.UncapGUI, value => opt.UncapGUI = value);
                items.Add(new(AboutField(Campo.Decoder).Title, L("Auto sirve para casi todos. Es un nombre de FFmpeg.", "Auto suits almost everyone. It is an FFmpeg name.") + next, Value: string.IsNullOrEmpty(opt.DecoderName) ? "Auto" : opt.DecoderName,
                    Activate: () => AskFor(Campo.Decoder, opt.DecoderName ?? "Auto", value => opt.DecoderName = value.Trim() is var typed && (typed.Length == 0 || typed.Equals("Auto", StringComparison.OrdinalIgnoreCase) || typed.Equals("Automatic", StringComparison.OrdinalIgnoreCase)) ? null : typed)));
                Number(Campo.AudioBatching, L("Más alto si el USB se traba, más bajo si el sonido llega tarde.", "Higher if USB stutters, lower if the sound lags.") + next, opt.Streaming.AudioBatching, 0, StreamInfo.MaxAudioBatching, 1, value => opt.Streaming.AudioBatching = value);
                Toggle(L("Reusar video repetido", "Reuse repeated video"), L("Ahorra datos por USB. Apágalo si ves la imagen dañada.", "Saves USB data. Turn it off if the picture looks broken.") + next, () => opt.Streaming.UseNALReplay, value => opt.Streaming.UseNALReplay = value);
                Toggle(L("Solo en cuadros completos", "Only on full frames"), L("Lo de arriba, pero solo donde más ahorra.", "The one above, but only where it saves the most.") + next, () => opt.Streaming.UseNALReplayOnlyOnKeyframes, value => opt.Streaming.UseNALReplayOnlyOnKeyframes = value);
                Toggle(L("No emparejar imagen y sonido", "Don't match picture and sound"), L("El sonido nunca se salta, aunque llegue tarde. Para pruebas.", "Sound is never skipped, even when late. For testing.") + next, () => opt.Debug.NoSync, value => opt.Debug.NoSync = value);
                Toggle(L("Acelerar el sonido al grabar", "Speed up sound when recording"), L("Déjalo encendido salvo que una grabación suene mal.", "Leave it on unless a recording sounds wrong."), () => opt.UseSIMDAcceleration, value => opt.UseSIMDAcceleration = value);
                break;
            default:
                Open(L("Buscar una versión nueva", "Look for a new version"), L("Tienes la ", "You have ") + UpdateCheck.FullVersion + ".", UpdateCheck.Current == UpdateCheck.State.Available ? L("Ver la ", "See ") + UpdateCheck.Short(UpdateCheck.Latest) : Tr(UpdateCheck.StatusText), () => { if (UpdateCheck.Current == UpdateCheck.State.Available) ShowUpdate(); else UpdateCheck.Start(); });
                Open(L("Página de descargas", "Downloads page"), UpdateCheck.ReleasesPageLabel, open, () => SystemUtil.OpenURL(UpdateCheck.ReleasesPage));
                Open(L("Proyecto original", "Original project"), L("NX Remote Play, de ElectroTamp", "NX Remote Play, by ElectroTamp") + "  ·  " + UpdateCheck.OriginalPageLabel, open, () => SystemUtil.OpenURL(UpdateCheck.OriginalPage));
                Open(L("Más información", "More information"), L("OQB Remote Play está basada en su trabajo. Las dos son libres, con licencia GPL-2.0.", "OQB Remote Play is based on their work. Both are free software under the GPL-2.0 license."), open, () => SystemUtil.OpenURL(UpdateCheck.ProjectPage));
                Open(L("Guardar los registros", "Save the logs"), L("Un archivo para pedir ayuda. Puede llevar direcciones: revísalo antes de mandarlo.", "A file for getting help. It may hold addresses: check it before you send it."), L("Guardar", "Save"), () =>
                {
                    try { var path = SupportReport.SaveBundle(); Notify(L("Registros guardados", "Logs saved"), Path.GetFileName(path), Good, 8); SystemUtil.OpenURL(Path.GetDirectoryName(path)!); }
                    catch (Exception ex) { Program.LogError("export logs", ex); Notify(L("No se pudieron guardar los registros", "Could not save the logs"), ex.Message, Bad, 8); }
                });
                Toggle(L("Datos de dibujo", "Drawing data"), L("Una ventana con el ritmo de los menús. No es la imagen del juego.", "A window with the menus' frame rate. Not the game's picture."), () => opt.Debug.GuiDebug, value => opt.Debug.GuiDebug = value);
                Toggle(L("Registro detallado", "Detailed log"), L("Escribe más en la consola. Puede ir un poco más lento.", "Writes more to the console. May run slightly slower."), () => opt.Debug.Log, value => opt.Debug.Log = value);
                Toggle(L("Teclas y mandos en el registro", "Keys and controllers in the log"), L("Para saber si un botón llega a la app.", "To see whether a button reaches the app."), () => opt.Debug.SDLEvents, value => opt.Debug.SDLEvents = value);
                Toggle(L("Cuadros completos en el registro", "Full frames in the log"), L("Cada cuánto manda la consola una imagen completa.", "How often the console sends a full picture."), () => opt.Debug.Keyframe, value => opt.Debug.Keyframe = value);
                Toggle(L("Todo el video en el registro", "All video in the log"), L("Una línea por paquete. Escribe muchísimo.", "One line per packet. Writes a great deal."), () => opt.Debug.Nal, value => opt.Debug.Nal = value);
                break;
        }
        return items;
    }

    // "IA para juegos: nivel 3", with "(no disponible)" when this graphics card cannot run it.
    static string UpscaleName(UpscaleMethodId method)
    {
        string name = method == UpscaleMethodId.Auto ? "Auto" : UpscaleLadder.Find(method) is { } found
            ? Tr(found.Family.Name) + (found.Family.Levels.Length > 1 ? ": " + LevelText(found.Level.Name) : "") : Tr(UpscaleLadder.Name(method));
        return UpscaleEngine.WhyUnavailable(method) is null ? name : name + L(" (no disponible)", " (not available)");
    }
    static string LevelText(string level) => char.IsDigit(level[0]) ? L("nivel ", "level ") + level : Tr(level).ToLowerInvariant();

    const float RowWidth = 782, RowGap = 10;
    void Settings()
    {
        EnLienzo();
        if (settingsLastFrame != drawFrame - 1) { padZone = PadZone.Tabs; padItem = 0; focusPending = false; }
        settingsLastFrame = drawFrame;
        // rings for the controller's own position are only drawn while a controller is being used (the keyboard/mouse have their own)
        bool padRing = WantsPadActions && Owner.Pads is { } pn && pn.RecentlyUsed(ImGui.GetTime());
        Cabecera(L("AJUSTES", "SETTINGS"), L("Todo se guarda solo", "Everything saves by itself"), Verde);

        for (int i = 0; i < TabCount; i++)
        {
            float y = 92 + i * 89.6f;
            var (icon, name, desc, _) = About(i);
            bool pressed = Zona("tab" + i, 56, y, 330, 82, out bool hot, out bool ring);
            bool selected = i == tab;
            if (selected) ImGui.SetItemDefaultFocus();
            Tarjeta(56, y, 330, 82);
            if (hot && !selected) Caja(56, y, 330, 82, 16, Hex(0xFFFFFF, .05f));
            if (selected && (padZone == PadZone.Tabs || !padRing) || ring && !WantsPadActions) Foco(56, y, 330, 82);
            else if (selected) Caja(56, y, 330, 82, 16, 0, Lima, 2);
            Ico(icon, 76, y + 27, 28, selected ? Lima : Blanco);
            Linea(name, 122, y + 31, 19.5f, 250);
            Linea(desc, 122, y + 56, 14.5f, 250, Gris);
            if (pressed && tab != i) { tab = i; tabChanged = true; }
        }

        Degradado(406, 92, 818, 530, 20, Mezcla(Panel, Hex(0x8F9BB0), .16f), Mezcla(Panel, Hex(0x8F9BB0), .04f));
        Caja(406, 92, 818, 530, 20, 0, Hex(0x8F9BB0, .35f), 2);
        Letrero(About(tab).Title, 438, 142, 50, Blanco, 0, Letra.Titulo, 1);

        var items = SettingsItems(tab);
        lastItems = items;
        if (items.Count > 0) padItem = Math.Clamp(padItem, 0, items.Count - 1);
        // the room each row's right-hand side needs, and its wrapped description
        const float listTop = 172, listHeight = 442, inset = 8;
        var rows = new (float Control, float Height, List<string> Lines)[items.Count];
        float total = inset;
        for (int i = 0; i < items.Count; i++)
        {
            var item = items[i];
            float control = item.Get is not null ? 24 + 52 : item.Step is not null ? 28 + Math.Clamp(Ancho(item.Value, 17), 90, 250) + 44 : 24 + Math.Min(Ancho(item.Value, 17), 260);
            var lines = item.Desc.Contains(' ') && !item.Desc.Contains('/') ? Partir(item.Desc, 15, RowWidth - 24 - control - 24) : new List<string> { item.Desc };
            rows[i] = (control, 76 + (lines.Count - 1) * 20, lines);
            total += rows[i].Height + RowGap;
        }
        lastHeights = rows.Select(r => r.Height + RowGap).ToArray();
        ImGui.SetCursorScreenPos(At(424 - inset, listTop));
        ImGui.PushStyleColor(ImGuiCol.ChildBg, new Vector4(0, 0, 0, 0));
        ImGui.PushStyleVar(ImGuiStyleVar.WindowPadding, Vector2.Zero);
        ImGui.PushStyleVar(ImGuiStyleVar.ItemSpacing, Vector2.Zero);
        ImGui.BeginChild("SettingsList", new Vector2(RowWidth + inset * 2, listHeight) * scale, false, ImGuiWindowFlags.NoScrollbar);
        if (tabChanged) { ImGui.SetScrollY(0); tabChanged = false; padScroll = false; }
        float scrolled = ImGui.GetScrollY() / scale;
        if (padScroll && padZone == PadZone.Items)
        {
            // keep the row the controller is on inside the card
            padScroll = false;
            float rowTop = lastHeights.Take(padItem).Sum(), rowBottom = rowTop + inset + (padItem < lastHeights.Length ? lastHeights[padItem] : 0);
            if (rowTop < scrolled) ImGui.SetScrollY(rowTop * scale);
            else if (rowBottom > scrolled + listHeight) ImGui.SetScrollY((rowBottom - listHeight) * scale);
        }
        var page = draw;
        draw = ImGui.GetWindowDrawList();
        baseUnidad = At(424, listTop + inset - scrolled);
        float top = 0;
        for (int i = 0; i < items.Count; i++)
        {
            var item = items[i];
            float height = rows[i].Height, middle = top + height / 2;
            ImGui.SetCursorScreenPos(En(0, top));
            bool pressed = ImGui.InvisibleButton(i + item.Name, new Vector2(RowWidth, height) * scale);
            bool hovered = ImGui.IsItemHovered(), padRow = padRing && padZone == PadZone.Items && i == padItem;
            bool chosen = padRow || !padRing && Highlighted(hovered, ImGui.IsItemFocused() && FocusRingOn) && !WantsPadActionsOnly;
            Caja(0, top, RowWidth, height, 14, Hex(0x050407, .6f), Hex(0xFFFFFF, .1f));
            if (chosen) { Caja(0, top, RowWidth, height, 14, Hex(0xFFFFFF, .05f)); Caja(1, top + 1, RowWidth - 2, height - 2, 13, 0, Lima, 2); }
            float text = RowWidth - 24 - rows[i].Control - 24;
            Linea(item.Name, 24, top + 27, 19, text);
            for (int l = 0; l < rows[i].Lines.Count; l++) Linea(rows[i].Lines[l], 24, top + 52 + l * 20, 15, text, Gris);
            float valueLeft = 0;
            if (item.Get is not null) Interruptor(RowWidth - 24 - 52, middle - 14, item.Get());
            else if (item.Step is not null)
            {
                float valueWidth = rows[i].Control - 28 - 44, right = RowWidth - 28;
                valueLeft = right - 22 - valueWidth;
                var mouse = (ImGui.GetMousePos() - En(0, 0)) / scale;
                void Arrow(float x, int direction)
                {
                    if (hovered && Math.Abs(mouse.X - x) < 20) Punto(x, middle, 17, Hex(0xD0FF00, .16f));
                    Flecha(x, middle, direction, Lima);
                }
                Arrow(right, 1); Arrow(valueLeft - 22, -1);
                Linea(item.Value, valueLeft + valueWidth / 2, middle + .5f, 17, valueWidth, Blanco, 1);
            }
            else Linea(item.Value, RowWidth - 24, middle + .5f, 17, rows[i].Control - 24, Lima, 2);
            if (pressed)
            {
                float x = (ImGui.GetMousePos().X - En(0, 0).X) / scale;
                if (item.Get is not null) item.Set!(!item.Get());
                else if (item.Step is not null && !padMode && ImGui.IsMouseReleased(ImGuiMouseButton.Left) && x >= RowWidth - 50) item.Step(1);
                else if (item.Step is not null && !padMode && ImGui.IsMouseReleased(ImGuiMouseButton.Left) && x >= valueLeft - 44 && x < valueLeft) item.Step(-1);
                else item.Activate?.Invoke();
                SaveSettings();
            }
            top += height + RowGap;
        }
        ImGui.SetCursorScreenPos(En(0, top));
        ImGui.Dummy(new Vector2(1, 1));
        ImGui.EndChild();
        ImGui.PopStyleVar(2);
        ImGui.PopStyleColor();
        draw = page;
        EnLienzo();
        if (total > listHeight)
        {
            // how far down the list is
            float bar = listHeight * listHeight / total, at = scrolled / (total - listHeight) * (listHeight - 16 - bar);
            Caja(1212, listTop + 8 + Math.Clamp(at, 0, listHeight - 16 - bar), 4, bar, 2, Hex(0xFFFFFF, .28f));
        }
        if (openEditPopup) { openEditPopup = false; ImGui.OpenPopup("Edit setting"); editKeyboardPending = true; }

        if (Pie(true)) LeaveSettings();
        string problem = error.Length > 0 ? error : usbError;
        if (problem.Length > 0) ErrorCard(problem, 640, 652);
    }
    // The controller moves through the rows by itself (OnPadAction); ImGui's own focus is then only a leftover.
    bool WantsPadActionsOnly => padMode;
}
