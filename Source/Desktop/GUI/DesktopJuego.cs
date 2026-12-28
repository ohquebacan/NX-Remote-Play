// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Contains code of NX Remote Play, by ElectroTamp and the projects it credits (see README.md).
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using ImGuiNET;
using NxRemotePlay.Client.Bridge;
using NxRemotePlay.Client.Core;
using NxRemotePlay.Client.Platform;
using NxRemotePlay.Client.Sources;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Numerics;
using System.Threading.Tasks;
using static NxRemotePlay.Client.Core.Idioma;

namespace NxRemotePlay.Client.GUI;

// The stream screen: a slim bar on top, the picture, the three player places under it and the controls on the right; and the "Invita a
// jugar" window over it. Laid out in units of `u` window pixels, so it grows with the window while the picture takes the rest.
internal sealed partial class DesktopView
{
    const float PanelWidth = 312;
    bool inviteOpen, inviteOutside;   // the invitation is open; showing the link for outside the home

    // ---- what the screen shows of the session ----
    // Everyone this computer lets in: the USB session's room, or only the browser link's guests in a room joined over the network.
    ViewerRegistry? Registro => bridge?.Viewers ?? browser?.Viewers;
    List<ViewerInfo> Invitados() => Registro?.Snapshot() ?? new List<ViewerInfo>();
    bool SalaAbierta => bridge?.Available == true;
    // In a room joined over the network each guest of the browser gets its own place on the console (Bridge/OwnPlaces.cs). One that found none
    // plays in this computer's, and the console's room says so ("Mac + iPhone").
    OwnPlaces? puestos;
    string LugarDe(ViewerInfo guest) => usbSession || puestos?.HasOwn(guest.Index) == true ? "" : (puestos is null ? guest.Index == 0 : puestos.Shares(guest.Index)) ? L("  ·  Juega en tu lugar", "  ·  Playing in your place")
        : puestos is not null && guest.Index < OwnPlaces.Places ? "" : L("  ·  Solo mira", "  ·  Only watching");
    string? nombreEnSala; double nombreRevisado;
    void NombreEnSala()
    {
        if (usbSession || punch is null || player is null) { nombreEnSala = null; return; }
        double now = ImGui.GetTime();
        if (now - nombreRevisado < .5 && now >= nombreRevisado) return;
        nombreRevisado = now;
        // A guest says its name just after coming in: one that has none yet waits a moment.
        var quienes = puestos is not null ? puestos.Sync(Invitados())
            : Invitados().Where(g => g.Name.Length > 0 || (DateTime.Now - g.Joined).TotalSeconds > 4).Select(g => g.Name.Length > 0 ? g.Name : "web").ToList();
        string name = ViewerName.With(quienes);
        if (name == (nombreEnSala ?? ViewerName.Local())) return;
        nombreEnSala = name;
        _ = punch.Rename(name).ContinueWith(t => _ = t.Exception, TaskScheduler.Default);
    }
    (string Id, string Password) Codigo() => usbSession ? (usbSource?.SessionId ?? "", usbSource?.SessionPassword ?? "") : (id, password);
    // The published copy of the page (Source/Rendezvous/pagina-publica.py): it joins with the code alone, so the link works from any
    // network whatever this home's router and provider allow.
    static readonly Uri PaginaPublica = new("https://ohquebacan.github.io/NX-Remote-Play/");
    Uri? Enlace(bool outside) => !outside ? browser?.Link : (usbSession ? bridge?.DirectReady : browser?.DirectReady) == true ? PaginaPublica : browser?.PublicLink;
    // The link with this session's join token: whoever has it joins without the password.
    // One link for home and away: at home the two still talk over the Wi-Fi, and the browser has nothing to warn about.
    bool EnlaceUnico => Enlace(true) == PaginaPublica;
    // The published page takes the ID and password after the "#", which browsers never send to the site.
    Uri EnlaceCompleto(Uri link) => link == PaginaPublica ? new Uri(link, "#s=" + Codigo().Id + Codigo().Password) : browser?.SessionLink(link) ?? link;

    void StreamScreen(Vector2 size)
    {
        float W = size.X, H = size.Y;
        // The interface scales with the window's height, and with its width once the panel on the right would no longer fit beside the
        // picture: Desconectar and the rest are always in reach.
        u = Math.Clamp(Math.Min(H / 720f, W / 1000f), .5f, 1.6f);
        EnVentana();
        if (player is null) return;
        float wide = W / u, tall = H / u;
        bool ui = !hideText, panelOn = ui && wide >= 900, places = ui && usbSession;
        panelVisible = ui;
        float left = 24, top = 76, right = wide - 24 - (panelOn ? PanelWidth + 16 : 0), bottom = tall - 24 - (places ? 112 : 0);
        Vector2 vmin = ui ? En(left, top) : Vector2.Zero, vmax = ui ? En(right, bottom) : size;
        if (ui) player.SetViewport((int)vmin.X, (int)vmin.Y, (int)(vmax.X - vmin.X), (int)(vmax.Y - vmin.Y)); else player.ClearViewport();

        // The picture itself is drawn beneath the interface: everything around it is painted, with round corners.
        if (ui)
        {
            var shown = player.ScreenRect;
            bool framed = player.HasDecodedFrame && shown.W > 0 && shown.H > 0;
            Vector2 a = framed ? new(shown.X, shown.Y) : vmin, b = framed ? new(shown.X + shown.W, shown.Y + shown.H) : vmax;
            draw.AddRectFilled(Vector2.Zero, new Vector2(W, a.Y), Fondo); draw.AddRectFilled(new Vector2(0, b.Y), size, Fondo);
            draw.AddRectFilled(new Vector2(0, a.Y), new Vector2(a.X, b.Y), Fondo); draw.AddRectFilled(new Vector2(b.X, a.Y), new Vector2(W, b.Y), Fondo);
            if (!framed) draw.AddRectFilled(a, b, Panel);
            Esquinas(a, b, 14 * u);
            draw.AddRect(a, b, Hex(0x6CC4FF, .45f), 14 * u, ImDrawFlags.RoundCornersAll, 1.5f * u);
        }
        if (!player.HasDecodedFrame)
        {
            if (!ui) draw.AddRectFilled(vmin, vmax, Fondo);
            float cx = (vmin.X + vmax.X) / 2 / u, cy = (vmin.Y + vmax.Y) / 2 / u;
            Girando(cx, cy - 34, 18);
            Letrero(player.Manager.HasVideo ? L("Esperando la imagen…", "Waiting for the picture…") : L("Solo sonido", "Sound only"), cx, cy + 14, 21, Blanco, 1);
            if (player.Manager.HasVideo) Letrero(L("Abre un juego en la Switch.", "Open a game on the Switch."), cx, cy + 44, 16, Gris, 1);
        }
        // shown frame rate over the picture (also with the interface hidden / fullscreen)
        if (Program.Options.ShowFpsOverlay)
        {
            string fps = $"{ShownFps():F0} FPS";
            var shown = player.ScreenRect;
            bool framed = player.HasDecodedFrame && shown.W > 0;
            float x = (framed ? shown.X : vmin.X) / u + 14, y = (framed ? shown.Y : vmin.Y) / u + 14;
            Caja(x, y, Ancho(fps, 17) + 54, 36, 18, Hex(0x08060B, .78f));
            Ico("cal", x + 12, y + 8, 20, Verde); Letrero(fps, x + 40, y + 18.5f, 17);
        }
        // Behind a window or card of this screen nothing answers the mouse.
        bool covered = inviteOpen || viewersOpen;
        if (ui)
        {
            if (covered) ImGui.BeginDisabled();
            TopBar(wide);
            if (places) Puestos(left, tall - 120, right - left);
            if (panelOn) Controles(wide - 24 - PanelWidth, top, tall - 24);
            if (covered) ImGui.EndDisabled();
            if (player is null) return;   // Desconectar ended the session in the middle of this frame
            if (infoOpen) StreamInfoCard(W, 66 * u);
            if (upscaleOpen) UpscaleCard(W, 66 * u);
        }
        else if (appControlOn) QuickSidebar(size);
        else if (!Program.SdlCtx.IsFullscreen) FloatingShow(size);   // full screen has no interface at all (H or the controller's Guide button bring it up)
        if (player is null) return;
        EnVentana();

        // screenshots, recordings and problems: over the bottom of the picture
        float noticeBottom = vmax.Y - 16 * u, noticeCenter = (vmin.X + vmax.X) / 2;
        void Over(string title, string detail, uint accent, float fade)
        {
            var (w, h) = NoticeSize(title, detail, vmax.X - vmin.X - 40 * u, 19, 14, 260);
            noticeBottom -= h;
            DrawNotice(noticeCenter - w / 2, noticeBottom, w, h, title, detail, accent, fade, 19, 14);
            noticeBottom -= 8 * u;
        }
        if (ui && error.Length > 0) { var (et, ed) = SplitNotice(Tr(error)); Over(et, ed, Warn, 1); }
        double remaining = sidebarNotice.Until - ImGui.GetTime();
        if (remaining > 0 && sidebarNotice.Text is not null)
        {
            string detail = sidebarNotice.Detail;
            if (detail.Contains('\\') || detail.Contains('/')) detail = Path.GetFileName(detail);
            Over(sidebarNotice.Text, detail, sidebarNotice.Accent, (float)Math.Clamp(remaining / .4, 0, 1));
        }
        if (!ui) { inviteOpen = viewersOpen = false; }
        if (viewersOpen) ViewerList(vmin, vmax); else trustedOpen = false;
        if (inviteOpen) Invitacion(size); else enlaceFallo = false;
        DrawToasts(size, ui ? 58 * u : 0);
    }

    // Paints what a rounded rectangle leaves outside in the four corners.
    void Esquinas(Vector2 a, Vector2 b, float r)
    {
        foreach (var (corner, cx, cy, from) in new[] { (a, a.X + r, a.Y + r, MathF.PI), (new Vector2(b.X, a.Y), b.X - r, a.Y + r, MathF.PI * 1.5f), (b, b.X - r, b.Y - r, 0f), (new Vector2(a.X, b.Y), a.X + r, b.Y - r, MathF.PI * .5f) })
        {
            Vector2 previous = default;
            for (int i = 0; i <= 10; i++)
            {
                float angle = from + MathF.PI / 2 * i / 10;
                var point = new Vector2(cx + MathF.Cos(angle) * r, cy + MathF.Sin(angle) * r);
                if (i > 0) draw.AddTriangleFilled(corner, previous, point, Fondo);
                previous = point;
            }
        }
    }

    // ---- the bar on top: the connection on the left (a click shows its numbers), what can be opened on the right ----
    void TopBar(float wide)
    {
        bool compact = wide < 860;
        float right = wide - 24;
        var pills = new List<(string Id, string Icon, string Label, string Hint, bool On, bool Main)>
        {
            ("hide", "ojo", L("Ocultar", "Hide"), L("Deja solo la imagen (H)", "Leaves only the picture (H)"), false, false),
            ("settings", "aj", L("Ajustes", "Settings"), "", false, false),
        };
        pills.Add(("invite", "inv", L("Invitar", "Invite"), "", inviteOpen, true));
        // by USB the three places below show who is in; in a room joined over the network this button does
        if (!usbSession && Invitados().Count is > 0 and var inside) pills.Add(("guests", "inv", inside == 1 ? L("1 invitado", "1 guest") : inside + L(" invitados", " guests"), L("Ver quién juega", "See who is playing"), viewersOpen, false));
        pills.Add(("upscale", "chi", "", L("Mejorar la imagen", "Enhance the picture"), upscaleOpen, false));
        foreach (var (id, icon, label, hint, on, main) in pills)
        {
            bool round = compact || label.Length == 0;
            float w = round ? 40 : 44 + Ancho(label, 16.5f) + 20;
            right -= w;
            bool hit = Zona("top_" + id, right, 18, w, 40, out bool hot, out bool ring);
            uint ink = main ? Hondo : on ? Lima : Blanco;
            if (main) Caja(right, 18, w, 40, 20, hot ? Hex(0xE2FF5C) : Lima);
            else Caja(right, 18, w, 40, 20, hot ? Hex(0x26222E) : Panel, on ? Lima : Borde, on ? 1.5f : 1);
            if (ring) Foco(right - 4, 14, w + 8, 48, 24);
            Ico(icon, right + (round ? 10 : 16), 28, 20, ink);
            if (!round) Letrero(label, right + 44, 38.5f, 16.5f, ink);
            if (hot && ImGui.IsItemHovered() && (hint.Length > 0 || round)) Hint(hint.Length > 0 ? hint : label);
            if (id == "upscale") { upscaleMin = En(right, 18); upscaleMax = En(right + w, 58); }
            right -= 10;
            if (!hit) continue;
            switch (id)
            {
                case "hide": hideText = true; break;
                case "settings": streamSettings = true; page = Page.Settings; break;
                case "guests": viewersOpen = !viewersOpen; infoOpen = upscaleOpen = false; break;
                case "invite": inviteOpen = true; infoOpen = upscaleOpen = false; break;
                case "upscale": upscaleOpen = !upscaleOpen; infoOpen = false; break;
            }
        }

        var numbers = LiveNumbers();
        string title = usbSession ? L("Switch por USB", "Switch by USB") : Program.Options.Favorites.Find(f => f.Id == id)?.Name ?? (id == usbSala.Id ? L("Tu Switch por Wi-Fi", "Your Switch by Wi-Fi") : L("Otra Switch", "Another Switch"));
        string detail = numbers.State.Length > 0 ? numbers.State : numbers.Fps + (numbers.Rate.Length > 0 ? "  ·  " + numbers.Rate : usbSession ? "" : "  ·  " + Tr(status));
        float titleWidth = Ancho(title, 18), width = Math.Min(30 + titleWidth + 14 + Ancho(detail, 15.5f) + 14, right - 24);
        if (Zona("top_info", 24, 18, width, 40, out bool infoHot, out bool infoRing)) { infoOpen = !infoOpen; upscaleOpen = false; }
        if (infoHot || infoOpen) Caja(24, 18, width, 40, 20, Hex(0xFFFFFF, .07f));
        if (infoRing) Foco(24, 18, width, 40, 20);
        if (infoHot && ImGui.IsItemHovered() && !infoOpen) Hint(L("Ver los datos de la conexión", "See the connection's numbers"));
        infoMin = En(24, 18); infoMax = En(24 + width, 58);
        Punto(38, 38, 5, numbers.StateColor);
        Linea(title, 54, 38.5f, 18, Math.Max(40, width - 44));
        if (54 + titleWidth + 14 < 24 + width - 30) Linea(detail, 54 + titleWidth + 14, 38.5f, 15.5f, width - 44 - titleWidth - 14, Gris);
        float x = 24 + width + 16;
        if (recorder is not null)
        {
            string text = "REC " + TiempoGrabado();
            float w = Ancho(text, 15.5f) + 46;
            if (x + w < right)
            {
                Caja(x, 22, w, 32, 16, Hex(0xF09595, .16f));
                if (((int)(ImGui.GetTime() * 2) & 1) == 0) Punto(x + 18, 38, 5.5f, Rojo);
                Letrero(text, x + 32, 38.5f, 15.5f, Rojo);
                x += w + 14;
            }
        }
        // USB notices take the space left in the bar; the server's announcements use it while there is none.
        if (ImGui.GetTime() < topNotice.Until && topNotice.Text is not null)
        {
            float room = (right - x) * u;
            if (room > 200 * u)
            {
                var (nw, nh) = NoticeSize(topNotice.Text, topNotice.Detail, room, 17, 12.5f, 160);
                DrawNotice(x * u, 38 * u - nh / 2, nw, nh, topNotice.Text, topNotice.Detail, topNotice.Accent, (float)Math.Clamp((topNotice.Until - ImGui.GetTime()) / .4, 0, 1), 17, 12.5f);
            }
        }
        else Banner(x * u, right * u, 38 * u, 19 * u);
    }
    string TiempoGrabado() { int seconds = (int)(ImGui.GetTime() - recordingStart); return $"{seconds / 60}:{seconds % 60:00}"; }

    // ---- the three player places ----
    void Puestos(float left, float y, float width)
    {
        var guests = Invitados();
        float w = (width - 22) / 3;
        for (int i = 0; i < 3; i++)
        {
            float x = left + i * (w + 11);
            ViewerInfo? guest = i == 0 ? null : guests.Where(g => g.Index == i - 1).Select(g => (ViewerInfo?)g).FirstOrDefault();
            bool mine = i == 0, taken = mine ? Program.Options.DesktopGamepad : guest is not null;
            string name = mine ? L("Tú", "You") : guest is { } g1 ? ViewerLabel(g1) : L("Libre", "Free");
            string detail = mine ? (Program.Options.DesktopGamepad ? OperatingSystem.IsMacOS() ? KeyboardPlays ? L("Con el teclado", "With the keyboard") : L("En esta Mac", "On this Mac") : KeyboardPlays ? L("Con el teclado", "With the keyboard") : L("En esta PC", "On this PC") : L("Mando apagado", "Controller off"))
                : guest is { } g2 ? (g2.NoControls ? L("Solo mira", "Only watching") : g2.Kind == "Browser" ? L("Navegador", "Browser") : L("Con la app", "With the app")) : L("Invita a alguien", "Invite someone");
            if (i == 2 && guests.Count > 2) detail = L($"y {guests.Count - 2} más", $"and {guests.Count - 2} more");
            bool pressed = Zona("puesto" + i, x, y, w, 96, out bool hot, out bool ring);
            Tarjeta(x, y, w, 96);
            uint colour = Hex(Jugador[i]);
            if (taken) Caja(x, y, w, 96, 16, Hex(Jugador[i], hot ? .15f : .08f), Hex(Jugador[i], .7f), 1.5f);
            else if (hot) Caja(x, y, w, 96, 16, Hex(0xFFFFFF, .05f));
            bool art = w >= 236;
            if (art) Foto(taken ? "control_" + (i + 1) : "control_libre", x + w - 122, y + 9, 109, 78);
            float room = w - 20 - (art ? 126 : 14);
            Letrero(L("J", "P") + (i + 1), x + 20, y + 32, 30, taken ? colour : Hex(0xA3A3A3, .55f), 0, Letra.Pixel);
            Linea(name, x + 20, y + 58, 17, room, taken ? Blanco : Gris);
            Linea(detail, x + 20, y + 80, 14, room, Gris);
            if (ring) Foco(x, y, w, 96);
            if (!pressed) continue;
            if (mine) ToggleControllerForwarding();
            else if (guest is not null) { viewersOpen = true; infoOpen = upscaleOpen = false; }
            else { inviteOpen = true; infoOpen = upscaleOpen = false; }
        }
    }

    // ---- the controls on the right ----
    void Controles(float x, float top, float bottom)
    {
        bool full = Program.SdlCtx.IsFullscreen, recording = recorder is not null, pad = Program.Options.DesktopGamepad;
        bool Mosaico(string name, int place, string icon, string label, string key, uint? ink = null, bool on = false, bool danger = false, string side = "")
        {
            float mx = x + place % 2 * 161, my = top + place / 2 * 100;
            bool pressed = Zona(name, mx, my, 151, 90, out bool hot, out bool ring);
            Tarjeta(mx, my, 151, 90);
            if (hot) Caja(mx, my, 151, 90, 16, Hex(0xFFFFFF, .06f));
            if (on || danger) Caja(mx, my, 151, 90, 16, danger ? Hex(0xF09595, .10f) : Hex(0x9DEA9A, .08f), danger ? Hex(0xF09595, .7f) : Hex(0x9DEA9A, .6f), 1.5f);
            Ico(icon, mx + 16, my + 15, 28, ink ?? (on ? Verde : Blanco));
            Linea(label, mx + 16, my + 66, 16.5f, side.Length > 0 ? 82 : 124, danger ? Rojo : Blanco);
            if (key.Length > 0)
            {
                float kw = Math.Max(26, Ancho(key, 13.5f) + 14);
                Caja(mx + 137 - kw, my + 14, kw, 24, 6, Hex(0xFFFFFF, .1f));
                Letrero(key, mx + 137 - kw / 2, my + 26.5f, 13.5f, Gris, 1);
            }
            if (side.Length > 0) Letrero(side, mx + 135, my + 66, 15, on ? Verde : Gris, 2);
            if (ring) Foco(mx, my, 151, 90);
            return pressed;
        }
        string Tecla(string letter) => KeyboardPlays ? "Ctrl " + letter : letter;
        if (Mosaico("sc_full", 0, full ? "esc" : "full", full ? L("Salir", "Exit") : L("Pantalla completa", "Full screen"), full ? "Esc" : Tecla("F"))) Program.SdlCtx.SetFullScreen(!full);
        if (Mosaico("sc_shot", 1, "cam", L("Captura", "Screenshot"), Tecla("S"))) Screenshot();
        if (Mosaico("sc_rec", 2, recording ? "stop" : "rec", recording ? L("Parar ", "Stop ") + TiempoGrabado() : L("Grabar", "Record"), Tecla("R"), Rojo, danger: recording)) ToggleRecording();
        if (Mosaico("sc_rot", 3, "rot", L("Girar", "Rotate"), Tecla("T"))) Rotate();
        if (Mosaico("sc_home", 4, "home", "HOME", "")) controller?.TapHome(ImGui.GetTime());
        if (Mosaico("sc_pad", 5, "pad", L("Mando", "Controller"), "", on: pad, side: pad ? L("Sí", "On") : L("No", "Off"))) ToggleControllerForwarding();

        // volume and picture quality
        float y = top + 300;
        var audio = player!.Manager.AudioTarget;
        bool bitrate = usbSource?.SupportsVideoBitrate == true;
        int sliders = (audio is not null ? 1 : 0) + (bitrate ? 1 : 0);
        if (sliders > 0)
        {
            Tarjeta(x, y, PanelWidth, sliders * 70 + 10);
            float sy = y + 28;
            if (audio is not null)
            {
                float level = Math.Clamp(audio.Volume, 0f, 1f);
                float? moved = Deslizador("##volume", x, sy, "vol", L("Volumen", "Volume"), $"{MathF.Round(level * 100)} %", Blanco, level, .05f, out _);
                if (moved is { } volume) audio.Volume = volume;
                sy += 70;
            }
            if (bitrate) Calidad("##usbbitrate", x, sy);
            y += sliders * 70 + 26;
        }

        // the frame rate over the picture
        if (Zona("sc_fps", x, y, PanelWidth, 70, out bool fpsHot, out bool fpsRing)) { Program.Options.ShowFpsOverlay = !Program.Options.ShowFpsOverlay; SaveSettings(); }
        Tarjeta(x, y, PanelWidth, 70);
        if (fpsHot) Caja(x, y, PanelWidth, 70, 16, Hex(0xFFFFFF, .05f));
        Linea(L("Ver los FPS en pantalla", "Show FPS on screen"), x + 20, y + 35, 16.5f, 210);
        Interruptor(x + 244, y + 21, Program.Options.ShowFpsOverlay);
        if (fpsRing) Foco(x, y, PanelWidth, 70);

        if (Boton("sc_disc", L("Desconectar", "Disconnect"), x, bottom - 56, PanelWidth, tone: Tono.Peligro, size: 19)) UserDisconnect();
    }

    // A labelled slider 312 wide with its line of text centred on y. Dragging, or Left / Right with the focus, returns the new level (0 to 1).
    float? Deslizador(string name, float x, float y, string icon, string label, string value, uint valueColor, float level, float step, out bool released)
    {
        Ico(icon, x + 16, y - 11, 22, Blanco);
        Letrero(label, x + 48, y, 16.5f); Letrero(value, x + 294, y, 15.5f, valueColor, 2);
        ImGui.SetCursorScreenPos(En(x + 8, y + 10));
        ImGui.InvisibleButton(name, new Vector2(296, 30) * u);
        bool active = ImGui.IsItemActive(), hovered = ImGui.IsItemHovered();
        released = ImGui.IsItemDeactivated();
        float? moved = null;
        if (active && ImGui.IsMouseDown(ImGuiMouseButton.Left)) moved = Math.Clamp((ImGui.GetIO().MousePos.X / u - x - 18) / 276, 0f, 1f);
        if (ImGui.IsItemFocused() && !KeyboardInGame)
        {
            if (ImGui.IsKeyPressed(ImGuiKey.LeftArrow)) moved = Math.Max(0, level - step);
            else if (ImGui.IsKeyPressed(ImGuiKey.RightArrow)) moved = Math.Min(1, level + step);
            if (FocusRingOn) Caja(x + 8, y + 10, 296, 30, 15, 0, Lima, 2);
        }
        if (moved is { } now) level = now;
        Caja(x + 18, y + 22, 276, 6, 3, Hex(0xFFFFFF, .16f));
        Caja(x + 18, y + 22, Math.Max(6, 276 * level), 6, 3, Lima);
        Punto(x + 18 + 9 + 258 * level, y + 25, active || hovered ? 10.5f : 9, Blanco);
        return moved;
    }
    // Picture quality over USB: the far left is Auto (the console finds the highest rate that keeps every game frame), then 5 to 40 Mb/s.
    const int BitrateSteps = 36;   // 0 = Auto, n = n + 4 Mb/s
    void Calidad(string name, float x, float y)
    {
        int kbps = Program.Options.UsbBitrateKbps, step = kbps <= 0 ? 0 : Math.Clamp(kbps / 1000 - 4, 1, BitrateSteps);
        float? moved = Deslizador(name, x, y, "cal", L("Calidad", "Quality"), UsbBitrateText(false), step == 0 ? Gris : Blanco, step / (float)BitrateSteps, 1f / BitrateSteps, out bool released);
        if (ImGui.IsItemHovered() && !ImGui.IsItemActive()) Hint(L("Auto usa la más alta que no pierde cuadros. Más alta se ve mejor, pero puede trabarse.", "Auto uses the highest that drops no frames. Higher looks better but may stutter."));
        if (moved is { } level && (int)MathF.Round(level * BitrateSteps) is var chosen && chosen != step)
        {
            Program.Options.UsbBitrateKbps = chosen == 0 ? 0 : (chosen + 4) * 1000;
            if (!ImGui.IsItemActive()) SaveSettings();   // a key press; a drag saves when it ends
        }
        if (released) SaveSettings();
    }

    // ---- Invita a jugar: the link for a browser (as a QR code) and the ID and password for the app ----
    // The QR code and the link join this session without the password: they are credentials, never drawn in streamer mode.
    string qrText = "";
    bool[][]? qrModules;
    void Invitacion(Vector2 size)
    {
        // the window keeps its 1280x720 proportions whatever the window's are
        (baseUnidad, unidad) = (origin, scale);
        if (!usbSession && !enlaceFallo) StartBrowser(player!.Manager);
        bool secret = Program.Options.StreamerMode;
        draw.AddRectFilled(Vector2.Zero, size, Hex(0x05040A, .72f));
        Caja(130, 70, 1020, 580, 24, Hex(0x100E15));
        Ficha(130, 70, 1020, 580, strength: .55f);
        Letrero(L("INVITA A JUGAR", "INVITE TO PLAY"), 172, 124, 58, Blanco, 0, Letra.Titulo, 1);
        bool close = Zona("inv_x", 1080, 100, 44, 44, out bool hotX, out bool ringX);
        Caja(1080, 100, 44, 44, 22, Hex(0xFFFFFF, hotX ? .2f : .1f)); Ico("x", 1091, 111, 22, Blanco);
        if (ringX) Foco(1080, 100, 44, 44, 22);

        bool pending = browserStarting is not null && !usbSession && Program.Options.DirectConnection || browser?.DirectPending == true;
        bool one = EnlaceUnico || pending;
        if (!one) Caja(700, 102, 350, 42, 21, Hex(0x050407, .8f), Borde);
        for (int i = 0; i < 2 && !one; i++)
        {
            bool outside = i == 1, on = inviteOutside == outside;
            float x = 703 + i * 172;
            if (Zona("inv_" + i, x, 105, 172, 36, out bool hot, out bool ring)) inviteOutside = outside;
            if (on) Caja(x, 105, 172, 36, 18, Lima); else if (hot) Caja(x, 105, 172, 36, 18, Hex(0xFFFFFF, .08f));
            if (ring) Foco(x, 105, 172, 36, 18);
            Letrero(outside ? L("Por internet", "Over the internet") : L("En tu casa", "At home"), x + 86, 123.5f, 16, on ? Hondo : Blanco, 1);
        }

        // on the left: a phone's camera
        Caja(172, 170, 452, 440, 18, Hex(0x050407, .6f), Hex(0xFFFFFF, .1f));
        Letrero(L("iPhone, iPad o cualquier navegador", "iPhone, iPad or any browser"), 200, 206, 20);
        Letrero(usbSession ? L("Apunta con la cámara. No instala nada.", "Point the camera. Nothing to install.")
            : puestos is null ? L("Apunta con la cámara. Juega en tu lugar.", "Point the camera. They play in your place.") : L("Apunta con la cámara y entra como otro jugador.", "Point the camera to join as another player."), 200, 234, 16, Gris);
        var link = pending ? null : Enlace(one || inviteOutside);
        if (link is null || secret)
        {
            bool waiting = !secret && (pending || browserStarting is not null);
            Caja(288, 258, 220, 220, 14, Hex(0xFFFFFF, .06f));
            if (waiting) Girando(398, 368, 22); else Ico(secret ? "ojo" : "web", 368, 338, 60, Hex(0xA3A3A3, .7f));
            Parrafo(secret ? L("El modo streamer lo tiene tapado. Apágalo en Ajustes, General.", "Streamer mode hides it. Turn it off in Settings, General.")
                : waiting ? L("Preparando el enlace…", "Getting the link ready…")
                : !Program.Options.DesktopBrowserSharing ? L("Está apagado. Enciéndelo en Ajustes, Navegador, y vuelve a conectar.", "It's off. Turn it on in Settings, Browser, and reconnect.")
                : inviteOutside && !Program.Options.DesktopBrowserPublicSharing ? L("Solo funciona en tu casa. Cámbialo en Ajustes, Navegador, y vuelve a conectar.", "It only works at home. Change it in Settings, Browser, and reconnect.")
                : inviteOutside ? L("No pudimos abrir la entrada desde internet. Usa el ID y la clave de la derecha.", "We couldn't open the way in from the internet. Use the ID and password on the right.")
                : !usbSession ? L("No se pudo abrir el enlace. Cierra esta ventana y toca Invitar otra vez.", "The link could not open. Close this window and choose Invite again.")
                : L("Todavía no hay enlace. Desconecta y vuelve a conectar la Switch.", "There's no link yet. Disconnect and reconnect the Switch."), 398, 514, 15.5f, 380, Gris, 1);
        }
        else
        {
            string text = EnlaceCompleto(link).ToString();
            if (qrModules is null || qrText != text) { qrModules = QrMatrix(text); qrText = text; }
            Caja(288, 258, 220, 220, 14, Blanco);
            // whole screen pixels per module, so a camera reads it at any window size
            float dpi = Program.SdlCtx.DpiScale.X, module = Math.Max(1, MathF.Floor(184 * scale * dpi / qrModules.Length)) / dpi, side = module * qrModules.Length;
            var corner = En(398, 368) - new Vector2(side / 2);
            corner = new Vector2(MathF.Round(corner.X * dpi), MathF.Round(corner.Y * dpi)) / dpi;
            var flags = draw.Flags;
            draw.Flags &= ~ImDrawListFlags.AntiAliasedFill;
            for (int y = 0; y < qrModules.Length; y++)
                for (int x = 0; x < qrModules.Length; x++)
                    if (qrModules[y][x]) draw.AddRectFilled(corner + new Vector2(x, y) * module, corner + new Vector2(x + 1, y + 1) * module, 0xFF000000);
            draw.Flags = flags;
            Caja(200, 498, 396, 42, 12, Hex(0xFFFFFF, .07f));
            if (Zona("inv_copy", 548, 498, 48, 42, out bool hotCopy, out bool ringCopy)) { ImGui.SetClipboardText(text); Notify(L("Enlace copiado", "Link copied"), L("Quien lo tenga entra sin clave", "Whoever has it joins without a password"), Good, 4); }
            if (Zona("inv_open", 500, 498, 48, 42, out bool hotOpen, out bool ringOpen)) SystemUtil.OpenURL(text);
            Linea(link.Authority, 216, 519.5f, 16, 276, Celeste);
            Ico("web", 514, 508, 21, hotOpen ? Lima : Blanco); Ico("copy", 560, 508, 21, hotCopy ? Lima : Blanco);
            if (ringOpen) Foco(502, 500, 44, 38, 10);
            if (ringCopy) Foco(550, 500, 44, 38, 10);
            if (link == PaginaPublica) Letrero(L("Sirve en tu casa y por internet.", "Works at home and over the internet."), 200, 566, 14.5f, Gris);
            else { Letrero(L("Si el navegador dice que no es seguro, toca", "If the browser says it isn't secure, choose"), 200, 566, 14.5f, Gris);
            Letrero(L("«Mostrar detalles» y luego «Visitar».", "“Show Details” and then “visit this website”."), 200, 587, 14.5f, Gris); }
        }

        // on the right: the ID and password for the app
        Caja(656, 170, 452, 440, 18, Hex(0x050407, .6f), Hex(0xFFFFFF, .1f));
        Letrero(L("Con la app", "With the app"), 684, 206, 20);
        Letrero(L("Windows, Mac u otra Switch.", "Windows, Mac or another Switch."), 684, 234, 16, Gris);
        var (code, pass) = Codigo();
        bool ready = (SalaAbierta || !usbSession) && code.Length > 0;
        void Fichas(string label, string value, float y)
        {
            Letrero(label, 686, y, 15, ready ? Celeste : Gris, 0, Letra.Texto, 1.5f);
            for (int i = 0; i < 5; i++) Tecla(684 + i * 58, y + 14, ready && i < value.Length ? secret ? "•" : value[i].ToString() : "", ready, 52, 66, 50);
        }
        Fichas("ID", code, 276); Fichas(L("CLAVE", "PASSWORD"), pass, 390);
        if (ready)
        {
            string both = L("Copiar los dos", "Copy both");
            if (Boton("inv_both", both, 684, 498, Ancho(both, 16) + 82, 42, Tono.Borde, icon: "copy", size: 16)) { ImGui.SetClipboardText(code + " " + pass); Notify(L("ID y clave copiados", "ID and password copied"), L("Se pegan juntos en Jugar por internet", "Paste them together in Play online"), Good, 4); }
            Letrero(L("Quien tenga el código puede controlar", "Anyone with the code can control"), 684, 566, 14.5f, Dorado);
            Letrero(usbSession ? L("tu consola. Dalo solo a gente conocida.", "your console. Give it only to people you know.") : L("la consola. Dalo solo a gente conocida.", "the console. Give it only to people you know."), 684, 587, 14.5f, Dorado);
        }
        else
        {
            Girando(700, 519, 13);
            Letrero(L("Preparando la sala…", "Getting the room ready…"), 728, 519.5f, 16);
            if (Tr(status) != "Preparando la sala…" && !Tr(status).StartsWith("USB Viewer", StringComparison.Ordinal)) Parrafo(Tr(status), 684, 566, 14.5f, 400, Gris);
        }
        // a click outside the window, or Esc, closes it
        var mouse = (ImGui.GetIO().MousePos - origin) / scale;
        bool inside = mouse.X is >= 130 and <= 1150 && mouse.Y is >= 70 and <= 650;
        if (close || ImGui.IsKeyPressed(ImGuiKey.Escape, false) || ImGui.IsMouseClicked(ImGuiMouseButton.Left) && !inside) inviteOpen = false;
        EnVentana();
    }
    static bool[][] QrMatrix(string text)
    {
        using var generator = new QRCoder.QRCodeGenerator();
        using var data = generator.CreateQrCode(text, QRCoder.QRCodeGenerator.ECCLevel.M);
        // without the quiet zone: the white card around the code is wider than the four modules it needs
        const int quiet = 4;
        var matrix = data.ModuleMatrix;
        var rows = new bool[matrix.Count - quiet * 2][];
        for (int y = 0; y < rows.Length; y++)
        {
            rows[y] = new bool[rows.Length];
            for (int x = 0; x < rows.Length; x++) rows[y][x] = matrix[y + quiet][x + quiet];
        }
        return rows;
    }
}
