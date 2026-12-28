// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#pragma once
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "../UI/Image.hpp"
#include "../UI/UI.hpp"

// The look of the OH! QUE BACAN fork: colours, typefaces, drawn pieces and controls. Everything is placed on the 1280x720
// screen; the y of a text is the middle of its line.
namespace Estilo
{
constexpr ImU32 Hex(unsigned rgb, float a = 1.0f)
{
    return IM_COL32(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255, (int)(a * 255.0f + 0.5f));
}
constexpr ImU32 Fondo = Hex(0x08060B), Panel = Hex(0x15121A), Hondo = Hex(0x050407), Lima = Hex(0xD0FF00), Blanco = Hex(0xFFFFFF),
                Gris = Hex(0xA3A3A3), Celeste = Hex(0x6CC4FF), Dorado = Hex(0xE6B95C), Rojo = Hex(0xF09595), Verde = Hex(0x9DEA9A),
                Borde = Hex(0xFFFFFF, .14f);
constexpr unsigned Jugador[] = {0x5CC8FF, 0xFF7AB8, 0xB39BFF};

inline ImDrawList *Dibujo()
{
    return ImGui::GetWindowDrawList();
}

// ---- text ----
using Letra = UI::Letra;

// ImGui sizes are ascent + descent, so each typeface needs its own factor to match a letter size.
inline ImFont *Fuente(Letra face, float size, float &nominal)
{
    nominal = size * (face == Letra::Titulo ? 1.2f : face == Letra::Pixel ? .9f : 1.22f);
    return UI::Fuente(face, nominal);
}
inline float Ancho(const std::string &text, float size, Letra face = Letra::Texto, float spacing = 0)
{
    float nominal;
    ImFont *font = Fuente(face, size, nominal);
    int letters = 0;
    for (char c : text)
        letters += ((unsigned char)c & 0xC0) != 0x80;
    return font->CalcTextSizeA(nominal, FLT_MAX, 0, text.c_str(), text.c_str() + text.size()).x + spacing * letters;
}
// align: 0 = x is the left edge, 1 = the centre, 2 = the right edge
inline void Letrero(const std::string &text, float x, float y, float size, ImU32 color = Blanco, int align = 0,
                    Letra face = Letra::Texto, float spacing = 0)
{
    float nominal;
    ImFont *font = Fuente(face, size, nominal);
    if (align)
        x -= Ancho(text, size, face, spacing) * (align == 1 ? .5f : 1);
    const float top = y + size * .35f - font->Ascent / font->FontSize * nominal;
    auto *draw = Dibujo();
    if (spacing == 0)
    {
        draw->AddText(font, nominal, {x, top}, color, text.c_str(), text.c_str() + text.size());
        return;
    }
    for (size_t i = 0; i < text.size();)
    {
        size_t n = 1;
        while (i + n < text.size() && ((unsigned char)text[i + n] & 0xC0) == 0x80)
            ++n;
        const std::string letter = text.substr(i, n);
        draw->AddText(font, nominal, {x, top}, color, letter.c_str());
        x += Ancho(letter, size, face) + spacing;
        i += n;
    }
}
// One line that shrinks a little and then ends in "…" when it does not fit.
inline void Linea(std::string text, float x, float y, float size, float width, ImU32 color = Blanco, int align = 0)
{
    const float needed = Ancho(text, size);
    if (needed > width)
    {
        size = std::max(size * .82f, size * width / needed);
        if (Ancho(text, size) > width + .5f)
        {
            while (text.size() > 1 && Ancho(text + "…", size) > width)
            {
                while (text.size() > 1 && ((unsigned char)text.back() & 0xC0) == 0x80)
                    text.pop_back();
                text.pop_back();
            }
            while (!text.empty() && text.back() == ' ')
                text.pop_back();
            text += "…";
        }
    }
    Letrero(text, x, y, size, color, align);
}
// Wrapped text; returns the height it took.
inline float Parrafo(const std::string &text, float x, float y, float size, float width, ImU32 color = Blanco, int align = 0)
{
    std::vector<std::string> lines;
    std::string line;
    for (size_t at = 0; at < text.size();)
    {
        const size_t end = std::min(text.find(' ', at), text.size());
        const std::string word = text.substr(at, end - at), next = line.empty() ? word : line + " " + word;
        if (!line.empty() && Ancho(next, size) > width)
        {
            lines.push_back(line);
            line = word;
        }
        else
            line = next;
        at = end + 1;
    }
    if (!line.empty())
        lines.push_back(line);
    for (size_t i = 0; i < lines.size(); ++i)
        Letrero(lines[i], x, y + i * size * 1.4f, size, color, align);
    return lines.size() * size * 1.4f;
}

// ---- shapes ----
// ImGui 1.71 draws a rounded corner with three segments; these corners are smooth.
inline void Camino(float x, float y, float w, float h, float radius)
{
    constexpr float quarter = 1.57079633f;
    radius = std::min(radius, std::min(w, h) / 2 - .25f); // two arcs that touch would leave a notch
    auto *draw = Dibujo();
    if (radius <= 0)
    {
        draw->PathRect({x, y}, {x + w, y + h});
        return;
    }
    const int steps = std::max(5, std::min(16, (int)(radius * .6f)));
    draw->PathArcTo({x + radius, y + radius}, radius, quarter * 2, quarter * 3, steps);
    draw->PathArcTo({x + w - radius, y + radius}, radius, quarter * 3, quarter * 4, steps);
    draw->PathArcTo({x + w - radius, y + h - radius}, radius, 0, quarter, steps);
    draw->PathArcTo({x + radius, y + h - radius}, radius, quarter, quarter * 2, steps);
}
inline void Caja(float x, float y, float w, float h, float radius, ImU32 fill, ImU32 border = 0, float line = 1)
{
    if (fill >> IM_COL32_A_SHIFT & 255)
    {
        Camino(x, y, w, h, radius);
        Dibujo()->PathFillConvex(fill);
    }
    if (border)
    {
        Camino(x, y, w, h, radius);
        Dibujo()->PathStroke(border, true, line);
    }
}
inline void Punto(float x, float y, float radius, ImU32 color)
{
    Dibujo()->AddCircleFilled({x, y}, radius, color, 32);
}
inline void Tarjeta(float x, float y, float w, float h, float radius = 16)
{
    Caja(x, y, w, h, radius, Panel, Borde);
}
inline ImU32 Mezcla(ImU32 under, ImU32 over, float a)
{
    ImU32 out = IM_COL32_A_MASK;
    for (int shift : {0, 8, 16})
        out |= (ImU32)((under >> shift & 255) * (1 - a) + (over >> shift & 255) * a + .5f) << shift;
    return out;
}
// A rounded rectangle whose colour changes along its diagonal.
inline void Degradado(float x, float y, float w, float h, float radius, ImU32 from, ImU32 to)
{
    constexpr int arc = 12, count = 4 * (arc + 1);
    auto *draw = Dibujo();
    draw->PrimReserve(count * 3, count + 1);
    const unsigned first = draw->_VtxCurrentIdx;
    const ImVec2 white = draw->_Data->TexUvWhitePixel;
    const auto at = [&](float px, float py) { return Mezcla(from, to, std::max(0.f, std::min(1.f, (px / w + py / h) / 2))); };
    draw->PrimWriteVtx({x + w / 2, y + h / 2}, white, at(w / 2, h / 2));
    for (int corner = 0; corner < 4; ++corner)
        for (int i = 0; i <= arc; ++i)
        {
            const float angle = 3.14159265f * (1 + corner * .5f + i * .5f / arc);
            const float px = (corner == 1 || corner == 2 ? w - radius : radius) + std::cos(angle) * radius;
            const float py = (corner >= 2 ? h - radius : radius) + std::sin(angle) * radius;
            draw->PrimWriteVtx({x + px, y + py}, white, at(px, py));
        }
    for (int i = 0; i < count; ++i)
    {
        draw->PrimWriteIdx((ImDrawIdx)first);
        draw->PrimWriteIdx((ImDrawIdx)(first + 1 + i));
        draw->PrimWriteIdx((ImDrawIdx)(first + 1 + (i + 1) % count));
    }
}

// ---- pictures, saved at the size they are drawn (romfs/oqb) ----
inline std::map<std::string, Image::Img> Imagenes;
inline void CargarImagenes()
{
    for (const char *name : {"consola", "consola_apagada", "consola_1", "consola_2", "consola_3", "consola_g", "consola_sala",
                             "consola_juego", "control_1", "control_2", "control_3", "control_libre", "control_1g", "control_2g",
                             "control_3g", "ic_switch", "router", "halo"})
        Imagenes[name] = Image::Img(std::string(ASSET("oqb/")) + name + ".png");
}
inline void Foto(const std::string &name, float x, float y, float alpha = 1)
{
    const auto &image = Imagenes[name];
    Dibujo()->AddImage(image, {x, y}, ImVec2(x, y) + image.Size(), {0, 0}, {1, 1}, Hex(0xFFFFFF, alpha));
}

// The blue card (grey when off). halo: where its light is (centre and width), 0 for none.
inline void Ficha(float x, float y, float w, float h, float haloX = 0, float haloY = 0, float halo = 0, bool on = true)
{
    const ImU32 tone = on ? Hex(0x2F9BFF) : Hex(0x8F9BB0);
    Degradado(x, y, w, h, 20, Mezcla(Panel, tone, on ? .40f : .16f), Mezcla(Panel, tone, on ? .08f : .04f));
    if (on && halo > 0)
    {
        auto *draw = Dibujo();
        draw->PushClipRect({x + 1, y + 1}, {x + w - 1, y + h - 1}, true);
        draw->AddImage(Imagenes["halo"], {haloX - halo, haloY - halo * .75f}, {haloX + halo, haloY + halo * .75f}, {0, 0}, {1, 1},
                       Hex(0x2F9BFF, .55f));
        draw->PopClipRect();
    }
    Caja(x, y, w, h, 20, 0, on ? Hex(0x6CC4FF, .75f) : Hex(0x8F9BB0, .35f), 2);
}
// The lime ring of what is chosen, with its glow.
inline void Foco(float x, float y, float w, float h, float radius = 16)
{
    for (int i = 6; i >= 1; --i)
        Caja(x - i * 1.4f, y - i * 1.4f, w + i * 2.8f, h + i * 2.8f, radius + i * 1.4f, 0, Hex(0xD0FF00, .075f), 2.6f);
    Caja(x, y, w, h, radius, 0, Lima, 3);
}
inline void Interruptor(float x, float y, bool on, float alpha = 1)
{
    Caja(x, y, 60, 32, 16, on ? Hex(0x9DEA9A, alpha) : Hex(0xA3A3A3, .28f * alpha));
    Punto(x + (on ? 44 : 16), y + 16, 12, on ? Hex(0x0D2410, alpha) : Hex(0xA3A3A3, alpha));
}
// One box of a code: its letter, or a dash while it is empty.
inline void Casilla(float x, float y, float w, float h, float size, const std::string &letter, bool on = true)
{
    Caja(x, y, w, h, 10, Hex(0x050407, .75f), on ? Hex(0x6CC4FF, .8f) : Hex(0x8F9BB0, .3f), 1.5f);
    if (letter.empty())
        Caja(x + w / 2 - 6, y + h / 2 - 2, 12, 4, 2, Hex(0xA3A3A3, .6f));
    else
        Letrero(letter, x + w / 2, y + h / 2 + 1, size, Blanco, 1, Letra::Titulo);
}
inline void Codigo(const char *label, const std::string &code, float x, float y, bool big, bool on)
{
    const float w = big ? 52 : 48, step = big ? 58 : 54;
    Letrero(label, x + 2, y, 15, on ? Celeste : Gris, 0, Letra::Texto, 1.5f);
    for (int i = 0; i < 5; ++i)
        Casilla(x + i * step, y + (big ? 16 : 15), w, big ? 68 : 62, big ? 52 : 48, i < (int)code.size() ? code.substr(i, 1) : "",
                on && i < (int)code.size());
}
inline void Girando(float x, float y, float radius)
{
    auto *draw = Dibujo();
    draw->AddCircle({x, y}, radius, Hex(0xFFFFFF, .15f), 40, radius * .2f);
    const float start = (float)std::fmod(ImGui::GetTime() * 5, 6.2831853);
    draw->PathArcTo({x, y}, radius, start, start + 1.6f, 16);
    draw->PathStroke(Lima, false, radius * .2f);
}
inline void Flecha(float x, float y, ImU32 color, float size = 8, float line = 2.5f)
{
    auto *draw = Dibujo();
    draw->PathLineTo({x - size / 2, y - size});
    draw->PathLineTo({x + size / 2, y});
    draw->PathLineTo({x - size / 2, y + size});
    draw->PathStroke(color, false, line);
}
inline void Equis(float x, float y, float size, ImU32 color)
{
    Dibujo()->AddLine({x - size, y - size}, {x + size, y + size}, color, 2.5f);
    Dibujo()->AddLine({x - size, y + size}, {x + size, y - size}, color, 2.5f);
}
inline void Pildora(float x, float y, const std::string &text, unsigned color)
{
    Caja(x, y - 14, Ancho(text, 15) + 28, 28, 14, Hex(color, .2f));
    Letrero(text, x + 14, y, 15, Hex(color));
}

// ---- controls ----
// Name of the control that takes the controller's focus as soon as it is drawn.
inline std::string PedirFoco;
inline bool Mando = true; // a controller was used last, not a finger
struct Zona
{
    bool pressed, hot, ring; // chosen now / a finger or the focus is on it / the focus is on it
};
// A place that answers to touch and to the controller. nav false: touch only.
inline Zona Tocar(const char *name, float x, float y, float w, float h, bool nav = true)
{
    ImGui::SetCursorScreenPos({x, y});
    if (!nav)
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav | ImGuiItemFlags_NoNavDefaultFocus, true);
    Zona zone{};
    zone.pressed = ImGui::InvisibleButton(name, {w, h});
    if (!nav)
        ImGui::PopItemFlag();
    if (nav && PedirFoco == name)
    {
        PedirFoco.clear();
        ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        GImGui->NavDisableHighlight = !Mando;
    }
    zone.ring = nav && Mando && ImGui::IsItemFocused();
    zone.hot = zone.ring || (ImGui::IsItemHovered() && ImGui::IsMouseDown(0));
    return zone;
}
enum class Tono
{
    Lleno,
    Borde,
    Peligro
};
inline bool Boton(const char *name, const std::string &label, float cx, float cy, float w, Tono tone = Tono::Lleno, bool enabled = true)
{
    const float h = 56, x = cx - w / 2, y = cy - h / 2;
    const Zona zone = Tocar(name, x, y, w, h);
    const float fade = enabled ? 1 : .35f;
    const unsigned main = tone == Tono::Peligro ? 0xF09595 : 0xD0FF00;
    if (tone == Tono::Lleno)
        Caja(x, y, w, h, h / 2, Hex(zone.hot && enabled ? 0xE2FF5C : 0xD0FF00, fade));
    else
        Caja(x, y, w, h, h / 2, zone.hot && enabled ? Hex(main, .16f) : Hex(0x050407, .8f), Hex(main, .7f * fade), 1.5f);
    if (zone.ring)
        Foco(x - 5, y - 5, w + 10, h + 10, h / 2 + 5);
    float size = 21;
    while (size > 15 && Ancho(label, size) > w - 32)
        size -= .5f;
    Letrero(label, cx, cy + .5f, size, tone == Tono::Lleno ? Hex(0x050407, fade) : Hex(main, fade), 1);
    return zone.pressed && enabled;
}
// A card with a name and a line under it.
inline Zona Fila(const char *name, const std::string &title, const std::string &detail, float x, float y, float w, float h,
                 float room, ImU32 color = Blanco, bool chosen = false)
{
    const Zona zone = Tocar(name, x, y, w, h);
    Tarjeta(x, y, w, h);
    if (zone.hot || chosen)
        Caja(x, y, w, h, 16, Hex(0xFFFFFF, .05f));
    Linea(title, x + 28, y + h * .38f, 21, room, color);
    Linea(detail, x + 28, y + h * .66f, 16, room, Gris);
    if (zone.ring)
        Foco(x, y, w, h);
    else if (chosen)
        Caja(x, y, w, h, 16, 0, Hex(0xD0FF00, .6f), 2);
    return zone;
}

// ---- what every page shares ----
inline void Cabecera(const std::string &title, const std::string &state, ImU32 color)
{
    Letrero(title, 56, 50, 40, Blanco, 0, Letra::Pixel, 1);
    if (state.empty())
        return;
    Letrero(state, 1222, 52, 17, color, 2);
    Punto(1222 - Ancho(state, 17) - 18, 52, 5, color);
}
// One button hint of the footer, right-aligned at x; returns where the next one ends. pressed: it was touched.
inline float Ayuda(const char *key, const std::string &label, float x, bool &pressed)
{
    const float w = Ancho(label, 22), circle = x - w - 22;
    pressed = Tocar((std::string("ayuda") + key).c_str(), circle - 20, 656, w + 52, 50, false).pressed;
    Letrero(label, x, 682, 22, Blanco, 2);
    Punto(circle, 681, 12, Blanco);
    if (*key == '+')
    {
        Caja(circle - 6, 679.75f, 12, 2.5f, 0, Fondo);
        Caja(circle - 1.25f, 675, 2.5f, 12, 0, Fondo);
    }
    else
        Letrero(key, circle, 681.5f, 15, Fondo, 1);
    return circle - 38;
}
} // namespace Estilo
