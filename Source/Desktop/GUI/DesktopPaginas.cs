using ImGuiNET;
using NxRemotePlay.Client.Core;
using System;
using System.Linq;
using System.Numerics;
using static NxRemotePlay.Client.Core.Idioma;

namespace NxRemotePlay.Client.GUI;

// The menu pages: Inicio (home), Entrar (join with an ID and password), Conectar por USB and the connecting screen.
internal sealed partial class DesktopView
{
    // ---- Inicio ----
    void HomePage()
    {
        var (state, color) = EstadoRed();
        Cabecera(L("JUEGO REMOTO", "REMOTE PLAY"), state, color);
        if (TarjetaGrande("Connect card", 56, L("JUGAR POR INTERNET", "PLAY ONLINE"), L("Entra con el ID y la clave que", "Enter the ID and password shown"), L("salen en la otra Switch.", "on the other Switch."), false)) { page = Page.Join; error = ""; }
        if (TarjetaGrande("USB card", 648, L("CONECTAR POR USB", "CONNECT BY USB"), L("Un cable y listo: la mejor imagen", "One cable and you're set: the best"), L("y puedes invitar a otros.", "picture, and you can invite others."), true)) { page = Page.Usb; OpenUsbByHand(); }

        Letrero(L("TUS CONSOLAS", "YOUR CONSOLES"), 56, 502, 24, Blanco, 0, Letra.Pixel);
        var recent = Program.Options.Favorites.OrderByDescending(f => f.LastUsed).Take(3).ToList();
        if (recent.Count == 0)
        {
            Tarjeta(56, 528, 1168, 94);
            Foto("ic_switch", 66, 541, 68, 68, .45f);
            Letrero(L("Aquí salen las consolas que guardes", "The consoles you save show up here"), 148, 563, 20);
            Letrero(L("Entra una vez con su código, toca Guardar y la próxima vez es un clic.", "Join once with its code, choose Save, and next time it takes one click."), 148, 590, 15, Gris);
        }
        for (int i = 0; i < recent.Count; i++)
            if (FilaConsola("casa" + i, recent[i], 56 + i * 394.6f, 528, 378, 94, 68, 20)) { Usar(recent[i]); Join(); }
        if (Pie(false)) { page = Page.Settings; error = ""; }
    }
    bool TarjetaGrande(string name, float x, string title, string line1, string line2, bool usbCard)
    {
        bool pressed = Zona(name, x, 92, 576, 380, out bool hot, out _, !usbCard);
        Ficha(x, 92, 576, 380, x + 390, 210, 250, hot ? 1.18f : 1);
        if (usbCard)
        {
            draw.PushClipRect(En(x + 1, 93), En(x + 575, 471), true);
            Cable(En(x + 345, 262), En(x + 345, 330), En(x + 470, 300), En(x + 470, 350), En(x + 470, 400), En(x + 530, 392), En(x + 582, 380));
            draw.PopClipRect();
            Caja(x + 334, 262, 22, 24, 4, Hex(0x2B2F38)); Caja(x + 338, 256, 14, 10, 2, Hex(0xAEB6C2));
            Foto("consola", x + 160, 102, 370, 161);
        }
        else Foto("eq_switch_3", x + 160, 100, 394, 230);
        Letrero(title, x + 34, 366, 56, Blanco, 0, Letra.Titulo, 1);
        Letrero(line1, x + 34, 410, 18.5f); Letrero(line2, x + 34, 436, 18.5f);
        if (hot) Foco(x, 92, 576, 380, 20);
        return pressed;
    }
    // A saved console: its Joy-Con, name, when it was last used and "Entrar".
    bool FilaConsola(string name, FavoriteConsole console, float x, float y, float w, float h, float icon, float size, float rightRoom = 24)
    {
        bool pressed = Zona(name, x, y, w, h, out bool hot, out _);
        Tarjeta(x, y, w, h);
        if (hot) Caja(x, y, w, h, 16, Hex(0xFFFFFF, .05f));
        Foto("ic_switch", x + 10, y + (h - icon) / 2, icon, icon);
        string enter = L("Entrar", "Join");
        float left = x + icon + 24, right = x + w - rightRoom - Ancho(enter, 17);
        string shown = Program.Options.StreamerMode && console.Name == console.Id ? "•••••" : console.Name;
        Linea(shown, left, y + h / 2 - 12.5f, size, right - left - 14);
        Letrero(Hace(console.LastUsed), left, y + h / 2 + 14.5f, 15, Gris);
        Letrero(enter, x + w - rightRoom, y + h / 2 + 1, 17, Lima, 2);
        if (hot) Foco(x, y, w, h, 16);
        return pressed;
    }
    void Usar(FavoriteConsole console) { id = console.Id; password = console.Password; }

    // ---- Jugar por internet ----
    const int ConsoleRows = 4;
    void JoinPage()
    {
        var (state, color) = EstadoRed();
        Cabecera(L("JUGAR POR INTERNET", "PLAY ONLINE"), state, color);
        Ficha(56, 92, 716, 530, 560, 190, 240);
        Foto("eq_switch_3", 470, 112, 274, 160);
        Letrero(L("ENTRA A LA SALA", "JOIN THE ROOM"), 90, 144, 56, Blanco, 0, Letra.Titulo, 1);
        Letrero(L("Escribe el ID y la clave que", "Type the ID and password shown"), 90, 188, 18);
        Letrero(L("salen en la otra Switch.", "on the other Switch."), 90, 213, 18);

        // The page opens on the first code that is not filled in yet (typing starts at once), or on Entrar when both are.
        bool idDone = id.Length == 5, passwordDone = password.Length == 5, complete = idDone && passwordDone;
        if (lastJoinFrame != drawFrame - 1)
        {
            activeField = ""; joinHighlight = false; focusPending = true;
            if (!idDone) GoTo(JoinSpec(false));
            else if (!passwordDone) GoTo(JoinSpec(true));
            else joinHighlight = true;
        }
        lastJoinFrame = drawFrame;
        Letrero("ID", 92, 294, 15, Celeste, 0, Letra.Texto, 1.5f);
        CodeField(JoinSpec(false), 90, 316, !idDone);
        Letrero(L("CLAVE", "PASSWORD"), 426, 294, 15, Celeste, 0, Letra.Texto, 1.5f);
        CodeField(JoinSpec(true), 424, 316, idDone && !passwordDone);
        Letrero(L("Puedes escribir seguido o pegar los dos códigos juntos.", "Keep typing to fill both, or paste the two codes together."), 90, 436, 16, Gris);

        bool highlighted = joinHighlight && complete && activeField.Length == 0;
        if (highlighted && !kbShown)
        {
            // Both codes are in: Backspace corrects the end of the password and pasting two codes replaces them. Anything else typed is ignored.
            var (text, backspace) = ReadPhysicalKeyboard();
            if (backspace || TextEntry.Typed(text, "", KbKind.Code, 11).Length == 10)
            {
                GoTo(JoinSpec(true)); activeSelectAll = false;
                ApplyEdit(JoinSpec(true), text, backspace, ref activeSelectAll);
                highlighted = joinHighlight && activeField.Length == 0;
            }
        }
        bool enter = highlighted && (ImGui.IsKeyPressed(ImGuiKey.Enter, false) || ImGui.IsKeyPressed(ImGuiKey.KeypadEnter, false));
        bool join = Boton("Join", L("Entrar", "Join"), 90, 492, 320, enabled: complete, first: complete, highlight: highlighted) || enter;
        if (Boton("Save as favorite", L("Guardar", "Save"), 432, 492, 260, tone: Tono.Borde, enabled: complete))
        {
            id = id.Trim().ToUpperInvariant(); password = password.Trim().ToUpperInvariant();
            var known = Program.Options.Favorites.Find(f => f.Id == id);
            AskFor(Campo.FavoriteName, known?.Name ?? "", SaveFavorite);
        }

        // the saved consoles
        var favorites = Program.Options.Favorites;
        Letrero(L("TUS CONSOLAS", "YOUR CONSOLES"), 812, 112, 28, Blanco, 0, Letra.Pixel);
        int shown = Math.Min(ConsoleRows, favorites.Count);
        if (favorites.Count > ConsoleRows) Letrero(L($"{favorites.Count} guardadas", $"{favorites.Count} saved"), 1210, 114, 15, Gris, 2);
        favoriteScroll = Math.Clamp(favoriteScroll, 0, Math.Max(0, favorites.Count - ConsoleRows));
        var mouse = ImGui.GetIO().MousePos;
        if (favorites.Count > ConsoleRows && mouse.X >= En(796, 0).X && mouse.X <= En(1224, 0).X)
            favoriteScroll = Math.Clamp(favoriteScroll - Math.Sign(ImGui.GetIO().MouseWheel), 0, favorites.Count - ConsoleRows);
        int pick = -1, remove = -1, scrollTo = -1;
        for (int row = 0; row < shown; row++)
        {
            int index = favoriteScroll + row;
            float y = 142 + row * 112;
            ImGui.PushID(index);
            // the small × is asked first: it lies on the row
            bool gone = Zona("quitar", 1182, y + 33, 32, 32, out bool hotX, out bool ringX);
            if (FilaConsola("consola", favorites[index], 796, y, 428, 98, 72, 21, 58)) pick = index;
            // A controller or the arrow keys reach the rows that are scrolled out of view one step at a time.
            if (ImGui.IsItemFocused())
            {
                if (row == ConsoleRows - 1 && ImGui.IsKeyPressed(ImGuiKey.DownArrow)) scrollTo = Math.Min(favorites.Count - ConsoleRows, favoriteScroll + 1);
                if (row == 0 && ImGui.IsKeyPressed(ImGuiKey.UpArrow)) scrollTo = Math.Max(0, favoriteScroll - 1);
            }
            if (hotX) { Punto(1198, y + 49, 16, Hex(0xF09595, .18f)); u = Math.Clamp(scale, .72f, 1.6f); Hint(L("Quitar de la lista", "Remove from the list")); }
            if (ringX) Foco(1182, y + 33, 32, 32, 16);
            Ico("x", 1189, y + 40, 18, hotX ? Rojo : Gris);
            if (gone) { remove = index; pick = -1; }
            ImGui.PopID();
        }
        if (favorites.Count < ConsoleRows)
        {
            float y = 142 + shown * 112;
            Caja(796, y, 428, 144, 16, Hex(0x050407, .62f), Hex(0xFFFFFF, .1f));
            Letrero(L("Guarda una consola", "Save a console"), 820, y + 36, 19);
            Letrero(L("La próxima vez entras con un clic,", "Next time you join with one click,"), 820, y + 67, 15.5f, Gris);
            Letrero(L("mientras no cambie su código.", "as long as its code stays the same."), 820, y + 89, 15.5f, Gris);
        }
        if (scrollTo >= 0) favoriteScroll = scrollTo;
        if (remove >= 0) { favorites.RemoveAt(remove); SaveSettings(); }
        if (pick >= 0) { Usar(favorites[pick]); join = true; }
        bool back = Pie(true);
        if (openEditPopup) { openEditPopup = false; ImGui.OpenPopup("Edit setting"); editKeyboardPending = true; }
        if (back) GoHome();
        else if (join) Join();
    }
    void GoHome() { page = Page.Home; error = ""; activeField = ""; joinHighlight = false; usbManual = false; }

    // ---- Conectar por USB ----
    void UsbPage()
    {
        // While this page is open the app keeps looking: usbManual opens a Switch even if automatic opening is off.
        bool looking = usbManual || autoUsb && !usbHold;
        Cabecera(L("CONECTAR POR USB", "CONNECT BY USB"), looking && !usbUnavailable ? L("Buscando", "Looking") : L("En pausa", "Paused"), looking && !usbUnavailable ? Dorado : Gris);
        Ficha(56, 92, 1168, 420, 880, 270, 300);
        Letrero(L("CONECTA EL CABLE", "PLUG IN THE CABLE"), 90, 144, 56, Blanco, 0, Letra.Titulo, 1);
        Letrero(L("La abrimos sola en cuanto aparezca.", "It opens by itself as soon as it shows up."), 90, 188, 18);
        (string, string)[] steps =
        {
            (L("Enciende la Switch", "Turn on the Switch"), L("Con el módulo de Juego remoto instalado.", "With the Remote Play module installed.")),
            (L("Usa un cable USB-C de datos", "Use a USB-C data cable"), L("Los que solo cargan no sirven.", "Charge-only cables don't work.")),
            (L("Conéctala a esta computadora", "Connect it to this computer"), L("Directo, sin pasar por el dock.", "Directly, not through the dock.")),
        };
        for (int i = 0; i < steps.Length; i++)
        {
            float y = 248 + i * 84;
            Punto(110, y + 10, 20, Hex(0x2F6FB0));
            Caja(90, y - 10, 40, 40, 20, 0, Hex(0x6CC4FF, .7f), 1.5f);
            Letrero((i + 1).ToString(), 110, y + 12, 26, Blanco, 1, Letra.Titulo);
            Letrero(steps[i].Item1, 150, y, 21);
            Letrero(steps[i].Item2, 150, y + 27, 16, Hex(0xC4CBD6));
        }
        Foto(OperatingSystem.IsMacOS() ? "laptop_mac" : "laptop_pc", 862, 240, 341, 196);
        Cable(En(745, 292), En(745, 400), En(800, 440), En(852, 418));
        Caja(734, 290, 22, 24, 4, Hex(0x2B2F38)); Caja(738, 284, 14, 10, 2, Hex(0xAEB6C2));
        Caja(848, 408, 24, 17, 4, Hex(0x2B2F38)); Caja(872, 411, 9, 11, 2, Hex(0xAEB6C2));
        Foto("consola_apagada", 600, 160, 290, 126);

        Tarjeta(56, 530, 770, 92);
        if (usbUnavailable || usbError.Length > 0)
        {
            Ico("info", 88, 560, 32, Dorado);
            Letrero(L("No se puede usar el USB", "USB can't be used"), 142, 562, 20);
            Letrero(L("Falta una parte de la app. Vuelve a descargarla completa.", "Part of the app is missing. Download it again in full."), 142, 590, 15.5f, Gris);
        }
        else if (driverInstall is not null)
        {
            Girando(104, 576, 16);
            Letrero(L("Instalando el controlador USB…", "Installing the USB driver…"), 142, 562, 20);
            Letrero(L("Windows te va a pedir permiso.", "Windows will ask for your permission."), 142, 590, 15.5f, Gris);
        }
        else if (looking)
        {
            Girando(104, 576, 16);
            Letrero(L("Buscando tu Switch…", "Looking for your Switch…"), 142, 562, 20);
            Letrero(L("¿Ya está conectada? Desconecta el cable y vuelve a ponerlo.", "Already plugged in? Unplug the cable and plug it back in."), 142, 590, 15.5f, Gris);
        }
        else
        {
            Ico("usb", 88, 560, 32, Gris);
            Letrero(L("La búsqueda está en pausa", "The search is paused"), 142, 562, 20);
            Letrero(L("Toca Buscar cuando el cable esté puesto.", "Choose Search once the cable is in."), 142, 590, 15.5f, Gris);
            if (Boton("buscar", L("Buscar", "Search"), 652, 552, 150, 48, size: 18, first: true)) OpenUsbByHand();
        }
        if (Zona("abrir sola", 842, 530, 382, 92, out bool hot, out _, looking))
        {
            autoUsb = !autoUsb;
            if (autoUsb) { usbUnavailable = false; driverTried = false; usbError = ""; nextScan = 0; }
            SaveSettings();
        }
        Tarjeta(842, 530, 382, 92);
        Letrero(L("Abrirla sola al conectar", "Open it when plugged in"), 866, 562, 19);
        Letrero(L("Sin tocar nada", "Hands-free"), 866, 590, 15.5f, Gris);
        Interruptor(1148, 562, autoUsb);
        if (hot) Foco(842, 530, 382, 92);
        if (Pie(true)) GoHome();
    }

    // ---- while a connection opens ----
    void ConnectingPage()
    {
        Cabecera(usbSession ? L("CONECTAR POR USB", "CONNECT BY USB") : L("JUGAR POR INTERNET", "PLAY ONLINE"), L("Conectando", "Connecting"), Dorado);
        Ficha(56, 92, 1168, 530, 640, 250, 380);
        if (usbSession) Foto("consola", 455, 132, 370, 161); else Foto("eq_switch_3", 443, 104, 394, 230);
        Letrero(usbSession ? L("ABRIENDO TU SWITCH", "OPENING YOUR SWITCH") : L("ENTRANDO A LA SALA", "JOINING THE ROOM"), 640, 366, 56, Blanco, 1, Letra.Titulo, 1);
        Parrafo(usbSession ? L("Tarda unos segundos. No quites el cable.", "It takes a few seconds. Keep the cable in.") : Tr(status), 640, 414, 18.5f, 900, Blanco, 1);
        Girando(640, 474, 18);
        if (Boton("Cancel", L("Cancelar", "Cancel"), 510, 530, 260, tone: Tono.Borde, first: true)) UserDisconnect();
        Pie(true, false);
    }
}
