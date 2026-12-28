// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Contains code of NX Remote Play, by ElectroTamp and the projects it credits (see README.md).
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using ImGuiNET;
using NxRemotePlay.Client.Core;
using NxRemotePlay.Client.GUI.Components;
using System;
using System.Collections.Generic;
using System.IO;
using System.Numerics;
using static NxRemotePlay.Client.Core.Idioma;

namespace NxRemotePlay.Client.GUI;

// The look of the OH! QUE BACAN fork: colours, typefaces, drawn pieces and the header / footer every page shares. The pieces are placed
// in units: on the menu pages a unit is one point of the 1280x720 design canvas, on the stream screen it is `u` window pixels.
internal sealed partial class DesktopView
{
    // ---- colours ----
    static uint Hex(uint rgb, float a = 1) => (uint)Math.Round(a * 255) << 24 | (rgb & 0xFF) << 16 | (rgb & 0xFF00) | rgb >> 16 & 0xFF;
    static readonly uint Fondo = Hex(0x08060B), Panel = Hex(0x15121A), Hondo = Hex(0x050407), Lima = Hex(0xD0FF00), Blanco = Hex(0xFFFFFF),
        Gris = Hex(0xA3A3A3), Celeste = Hex(0x6CC4FF), Dorado = Hex(0xE6B95C), Rojo = Hex(0xF09595), Verde = Hex(0x9DEA9A), Borde = Hex(0xFFFFFF, .14f);
    static readonly uint[] Jugador = { 0x5CC8FF, 0xFF7AB8, 0xB39BFF };

    // ---- the place and size of a unit ----
    Vector2 baseUnidad;
    float unidad = 1;
    void EnLienzo() => (baseUnidad, unidad) = (origin, scale);
    void EnVentana() => (baseUnidad, unidad) = (Vector2.Zero, u);
    Vector2 En(float x, float y) => baseUnidad + new Vector2(x, y) * unidad;

    // ---- images ----
    readonly Dictionary<string, Image> imagenes = new();
    void CargarImagenes(string folder)
    {
        foreach (var name in new[] { "consola", "consola_apagada", "consola_sala", "consola_juego", "ic_switch", "control_1", "control_2", "control_3", "control_libre",
            "cable_casa", "cable_usb", "halo", "iconos_g", "iconos_c", OperatingSystem.IsMacOS() ? "laptop_mac" : "laptop_pc" })
            imagenes[name] = Image.FromFile(Owner, Path.Combine(folder, name + ".png"));
    }
    void SoltarImagenes() { foreach (var image in imagenes.Values) image.Dispose(); imagenes.Clear(); }
    void Foto(string name, float x, float y, float w, float h, float alpha = 1) =>
        draw.AddImage(imagenes[name].Texture, En(x, y), En(x + w, y + h), Vector2.Zero, Vector2.One, Hex(0xFFFFFF, alpha));

    // The icon sheets hold 6 x 4 white line icons, at 72 and at 32 pixels each.
    static readonly string[] Iconos = "full,cam,rec,rot,home,pad,vol,cal,inv,ojo,aj,usb,web,chip,doc,copy,x,pow,stop,chi,info,car,esc,punto".Split(',');
    void Ico(string kind, float x, float y, float size, uint color)
    {
        int i = Math.Max(0, Array.IndexOf(Iconos, kind));
        var sheet = imagenes[size * unidad * Program.SdlCtx.DpiScale.X > 36 ? "iconos_g" : "iconos_c"];
        var cell = new Vector2(1 / 6f, 1 / 4f);
        var uv = new Vector2(i % 6, i / 6) * cell;
        float margin = size / 10;   // a cell has a twelfth of empty space on each side
        draw.AddImage(sheet.Texture, En(x - margin, y - margin), En(x + size + margin, y + size + margin), uv, uv + cell, color);
    }

    // ---- text: size is the letter size, y the middle of the line ----
    enum Letra { Texto, Titulo, Pixel }
    ImFontPtr Fuente(Letra face, float size, out float nominal)
    {
        var fonts = face switch { Letra.Titulo => Owner.TitleFonts, Letra.Pixel => Owner.PixelFonts, _ => Owner.TextFonts };
        nominal = size * (face switch { Letra.Titulo => 1.2f, Letra.Pixel => .9f, _ => 1.22f });   // ImGui sizes are ascent + descent
        float pixels = nominal * unidad * Program.SdlCtx.DpiScale.X;
        foreach (var font in fonts) if (font.FontSize >= pixels * .92f) return font;
        return fonts[^1];
    }
    float Ancho(string text, float size, Letra face = Letra.Texto, float spacing = 0)
    {
        if (string.IsNullOrEmpty(text)) return 0;
        var font = Fuente(face, size, out float nominal);
        ImGui.PushFont(font);
        float width = ImGui.CalcTextSize(text).X * nominal / ImGui.GetFontSize();
        ImGui.PopFont();
        return width + spacing * text.Length;
    }
    // align: 0 = x is the left edge, 1 = the centre, 2 = the right edge
    void Letrero(string text, float x, float y, float size, uint? color = null, int align = 0, Letra face = Letra.Texto, float spacing = 0)
    {
        if (string.IsNullOrEmpty(text)) return;
        var font = Fuente(face, size, out float nominal);
        if (align != 0) x -= Ancho(text, size, face, spacing) * (align == 1 ? .5f : 1);
        float top = y + size * .35f - font.Ascent / font.FontSize * nominal;
        if (spacing == 0) { draw.AddText(font, nominal * unidad, En(x, top), color ?? Blanco, text); return; }
        foreach (char c in text)
        {
            string letter = c.ToString();
            draw.AddText(font, nominal * unidad, En(x, top), color ?? Blanco, letter);
            x += Ancho(letter, size, face) + spacing;
        }
    }
    // One line that shrinks a little and then ends in "…" when it does not fit.
    void Linea(string text, float x, float y, float size, float width, uint? color = null, int align = 0)
    {
        float needed = Ancho(text, size);
        if (needed > width)
        {
            size = Math.Max(size * .82f, size * width / needed);
            if (Ancho(text, size) > width + .5f)
            {
                while (text.Length > 1 && Ancho(text + "…", size) > width) text = text[..^1];
                text = text.TrimEnd() + "…";
            }
        }
        Letrero(text, x, y, size, color, align);
    }
    List<string> Partir(string text, float size, float width)
    {
        var lines = new List<string>();
        string line = "";
        foreach (var word in text.Split(' '))
        {
            string next = line.Length == 0 ? word : line + " " + word;
            if (line.Length > 0 && Ancho(next, size) > width) { lines.Add(line); line = word; } else line = next;
        }
        if (line.Length > 0) lines.Add(line);
        return lines;
    }
    // Wrapped text; returns the height it took.
    float Parrafo(string text, float x, float y, float size, float width, uint? color = null, int align = 0, float leading = 1.4f)
    {
        var lines = Partir(text, size, width);
        for (int i = 0; i < lines.Count; i++) Letrero(lines[i], x, y + i * size * leading, size, color, align);
        return lines.Count * size * leading;
    }

    // ---- shapes ----
    void Caja(float x, float y, float w, float h, float radius, uint fill, uint border = 0, float line = 1)
    {
        if (fill >> 24 != 0) draw.AddRectFilled(En(x, y), En(x + w, y + h), fill, radius * unidad);
        if (border != 0) draw.AddRect(En(x, y), En(x + w, y + h), border, radius * unidad, ImDrawFlags.RoundCornersAll, line * unidad);
    }
    void Punto(float x, float y, float radius, uint color) => draw.AddCircleFilled(En(x, y), radius * unidad, color, 32);
    void Tarjeta(float x, float y, float w, float h, float radius = 16) => Caja(x, y, w, h, radius, Panel, Borde);
    static uint Mezcla(uint under, uint over, float a)
    {
        uint Channel(int shift) => (uint)Math.Round((under >> shift & 255) * (1 - a) + (over >> shift & 255) * a) << shift;
        return 0xFF000000 | Channel(0) | Channel(8) | Channel(16);
    }
    // A rounded rectangle whose colour changes along its diagonal.
    void Degradado(float x, float y, float w, float h, float radius, uint from, uint to)
    {
        const int arc = 12;
        int count = 4 * (arc + 1);
        draw.PrimReserve(count * 3, count + 1);
        uint first = draw._VtxCurrentIdx;
        var white = ImGui.GetIO().Fonts.TexUvWhitePixel;
        uint At(float px, float py) => Mezcla(from, to, Math.Clamp((px / w + py / h) / 2, 0, 1));
        draw.PrimWriteVtx(En(x + w / 2, y + h / 2), white, At(w / 2, h / 2));
        for (int corner = 0; corner < 4; corner++)
            for (int i = 0; i <= arc; i++)
            {
                float angle = MathF.PI * (1 + corner * .5f + i * .5f / arc);
                float px = (corner is 1 or 2 ? w - radius : radius) + MathF.Cos(angle) * radius, py = (corner >= 2 ? h - radius : radius) + MathF.Sin(angle) * radius;
                draw.PrimWriteVtx(En(x + px, y + py), white, At(px, py));
            }
        for (int i = 0; i < count; i++)
        {
            draw.PrimWriteIdx((ushort)first); draw.PrimWriteIdx((ushort)(first + 1 + i)); draw.PrimWriteIdx((ushort)(first + 1 + (i + 1) % count));
        }
    }
    // The blue card. halo: where its light is (centre and width), 0 for none.
    void Ficha(float x, float y, float w, float h, float haloX = 0, float haloY = 0, float halo = 0, float strength = 1)
    {
        uint blue = Hex(0x2F9BFF);
        Degradado(x, y, w, h, 20, Mezcla(Panel, blue, .40f * strength), Mezcla(Panel, blue, .08f * strength));
        if (halo > 0)
        {
            draw.PushClipRect(En(x + 1, y + 1), En(x + w - 1, y + h - 1), true);
            draw.AddImage(imagenes["halo"].Texture, En(haloX - halo, haloY - halo * .75f), En(haloX + halo, haloY + halo * .75f), Vector2.Zero, Vector2.One, Hex(0x2F9BFF, .55f));
            draw.PopClipRect();
        }
        Caja(x, y, w, h, 20, 0, Hex(0x6CC4FF, .75f), 2);
    }
    // The lime ring of what is chosen, with its glow.
    void Foco(float x, float y, float w, float h, float radius = 16)
    {
        for (int i = 6; i >= 1; i--) Caja(x - i * 1.4f, y - i * 1.4f, w + i * 2.8f, h + i * 2.8f, radius + i * 1.4f, 0, Hex(0xD0FF00, .075f), 2.6f);
        Caja(x, y, w, h, radius, 0, Lima, 3);
    }
    void Interruptor(float x, float y, bool on)
    {
        Caja(x, y, 52, 28, 14, on ? Verde : Hex(0xA3A3A3, .28f));
        Punto(x + (on ? 38 : 14), y + 14, 10.5f, on ? Hex(0x0D2410) : Gris);
    }
    void Tecla(float x, float y, string key, bool on = true, float w = 52, float h = 68, float size = 52, bool chosen = false)
    {
        Caja(x, y, w, h, 10, chosen ? Hex(0xD0FF00, .22f) : Hex(0x050407, .75f), on ? Hex(0x6CC4FF, .8f) : Hex(0x8F9BB0, .3f), 1.5f);
        if (key.Length > 0) Letrero(key, x + w / 2, y + h / 2 + 1, size, Blanco, 1, Letra.Titulo);
        else Caja(x + w / 2 - 6, y + h / 2 - 2, 12, 4, 2, Hex(0xA3A3A3, .6f));
    }
    void Girando(float x, float y, float radius)
    {
        draw.AddCircle(En(x, y), radius * unidad, Hex(0xFFFFFF, .15f), 40, 4 * unidad);
        float start = (float)(ImGui.GetTime() * 5 % (Math.PI * 2));
        draw.PathArcTo(En(x, y), radius * unidad, start, start + 1.6f, 16);
        draw.PathStroke(Lima, ImDrawFlags.None, 4 * unidad);
    }
    void Flecha(float x, float y, int direction, uint color, float size = 7)
    {
        draw.PathLineTo(En(x - size / 2 * direction, y - size)); draw.PathLineTo(En(x + size / 2 * direction, y)); draw.PathLineTo(En(x - size / 2 * direction, y + size));
        draw.PathStroke(color, ImDrawFlags.None, 2.4f * unidad);
    }

    // ---- controls ----
    // A clickable place. hot: the mouse is on it or the keyboard / controller focus is; ring: only the focus.
    bool Zona(string name, float x, float y, float w, float h, out bool hot, out bool ring, bool first = false)
    {
        ImGui.SetCursorScreenPos(En(x, y));
        TakeFocusIfPending(first);
        bool pressed = ImGui.InvisibleButton(name, new Vector2(w, h) * unidad) || PadPressed(ImGui.IsItemFocused());
        if (first) ImGui.SetItemDefaultFocus();
        ring = ImGui.IsItemFocused() && FocusRingOn && activeField.Length == 0 && !joinHighlight;
        hot = Highlighted(ImGui.IsItemHovered(), ring);
        return pressed;
    }
    enum Tono { Lleno, Borde, Peligro }
    bool Boton(string name, string label, float x, float y, float w, float h = 56, Tono tone = Tono.Lleno, bool enabled = true, string icon = "", float size = 21, bool first = false, bool highlight = false)
    {
        bool pressed = Zona(name, x, y, w, h, out bool hot, out bool ring, first && enabled) && enabled;
        uint main = tone == Tono.Peligro ? Rojo : Lima, ink = tone == Tono.Lleno ? Hondo : main;
        float fade = enabled ? 1 : .35f;
        uint Faded(uint color, float a = 1) => color & 0xFFFFFF | (uint)((color >> 24) * a * fade) << 24;
        if (tone == Tono.Lleno) Caja(x, y, w, h, h / 2, Faded(hot && enabled ? Hex(0xE2FF5C) : Lima));
        else Caja(x, y, w, h, h / 2, tone == Tono.Peligro ? Faded(Rojo, hot ? .22f : .10f) : hot && enabled ? Hex(0xD0FF00, .12f) : Hex(0x050407, .8f), Faded(main, .7f), 1.5f);
        if (ring || highlight) Foco(x - 5, y - 5, w + 10, h + 10, h / 2 + 5);
        float text = Ancho(label, size), iconSize = icon.Length > 0 ? h * .5f : 0, left = x + (w - text - (iconSize > 0 ? iconSize + 11 : 0)) / 2;
        if (iconSize > 0) { Ico(icon, left, y + (h - iconSize) / 2, iconSize, Faded(ink)); left += iconSize + 11; }
        Letrero(label, left, y + h / 2 + .5f, size, Faded(ink));
        return pressed;
    }

    // ---- what every menu page shares ----
    const string Nombre = "OQB Remote Play";
    void Cabecera(string title, string state, uint color)
    {
        Letrero(title, 56, 50, 40, Blanco, 0, Letra.Pixel, 1);
        if (state.Length == 0) return;
        float size = 17, room = 1222 - 56 - Ancho(title, 40, Letra.Pixel, 1) - 60;
        while (size > 13 && Ancho(state, size) > room) size -= .5f;
        Letrero(state, 1222, 52, size, color, 2);
        Punto(1222 - Ancho(state, size) - 18, 52, 5, color);
    }
    // The line at the bottom; returns true when its button (Settings, or Back) is pressed.
    bool Pie(bool back, bool button = true)
    {
        Caja(30, 647, 1220, 1, 0, Blanco);
        if (!button) { Letrero(Nombre, 1220, 682.5f, 16, Gris, 2); return false; }
        string label = back ? L("Volver", "Back") : L("Ajustes", "Settings");
        float width = Ancho(label, 18) + (back ? 26 : 32) + 28;
        bool pressed = Zona("pie", 46, 660, width, 45, out bool hot, out bool ring);
        if (hot) Caja(46, 660, width, 45, 22.5f, Hex(0xFFFFFF, .08f));
        if (ring) Foco(46, 660, width, 45, 22.5f);
        if (back) { Flecha(63, 683, -1, Blanco); Letrero(label, 82, 682.5f, 18); }
        else { Ico("aj", 60, 671, 22, Blanco); Letrero(label, 92, 682.5f, 18); }
        pieIzquierda = 46 + width;
        if (back)
        {
            pieDerecha = 1220 - Ancho(Nombre, 16);
            Letrero(Nombre, 1220, 682.5f, 16, Gris, 2);
            return pressed;
        }
        // The first page already has the app's name at the top: there this line credits the original project and opens its page.
        const string author = "ElectroTamp";
        string based = L("Basada en NX Remote Play, de ", "Based on NX Remote Play, by ");
        pieDerecha = 1220 - Ancho(author, 17) - Ancho(based, 17);
        float link = pieDerecha - 14, linkWidth = 1220 - link + 14;
        if (Zona("autor", link, 660, linkWidth, 45, out hot, out ring)) Platform.SystemUtil.OpenURL(UpdateCheck.OriginalPage);
        if (hot) Caja(link, 660, linkWidth, 45, 22.5f, Hex(0xFFFFFF, .08f));
        if (ring) Foco(link, 660, linkWidth, 45, 22.5f);
        Letrero(based, pieDerecha, 682.5f, 17, Gris);
        Letrero(author, 1220, 682.5f, 17, hot ? Lima : Blanco, 2);
        return pressed;
    }
    float pieIzquierda, pieDerecha;

    bool enLinea = true;
    double enLineaVista;
    (string Text, uint Color) EstadoRed()
    {
        if (ImGui.GetTime() >= enLineaVista) { enLineaVista = ImGui.GetTime() + 5; enLinea = System.Net.NetworkInformation.NetworkInterface.GetIsNetworkAvailable(); }
        return enLinea ? (L("En línea", "Online"), Verde) : (L("Sin internet", "No internet"), Dorado);
    }
    static string Hace(long seconds)
    {
        if (seconds <= 0) return L("Sin usar todavía", "Not used yet");
        int days = (DateTime.Now.Date - DateTimeOffset.FromUnixTimeSeconds(seconds).LocalDateTime.Date).Days;
        return days switch { <= 0 => L("Jugaste hoy", "Played today"), 1 => L("Jugaste ayer", "Played yesterday"), < 60 => L($"Hace {days} días", $"{days} days ago"), _ => L("Hace tiempo", "A while ago") };
    }
}
