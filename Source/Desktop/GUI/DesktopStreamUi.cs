// Modified by OH! QUÉ BACÁN (https://github.com/ohquebacan) in December 2026 for OQB Remote Play; see CAMBIOS-OQB.md.
using ImGuiNET;
using NxRemotePlay.Client.Bridge;
using NxRemotePlay.Client.Core;
using NxRemotePlay.Client.Platform;
using NxRemotePlay.Client.Platform.Specific.Win;
using System;
using System.Collections.Generic;
using System.Linq;
using System.IO;
using System.Numerics;
using System.Threading.Tasks;
using static NxRemotePlay.Client.Core.Idioma;

namespace NxRemotePlay.Client.GUI;

// Pieces shared by the stream screen (DesktopJuego.cs): notices, the cards over the picture (viewers, numbers), the controller's side panel
// and the button that brings the interface back. Laid out in window pixels; `u` scales type and controls to the window size.
internal sealed partial class DesktopView
{
    float u = 1;
    bool streamSettings;                          // Settings drawn over the stream (Back returns to the stream)
    Vector2 floatPos = new(-1, -1), floatStart;
    bool floatMoved;
    readonly List<Toast> toasts = new();
    readonly record struct Toast(string Text, string Detail, uint Accent, double Until, string? Group = null);
    double recordingStart;
    string recordingPath = "";
    Task<string?>? folderPick;
    Action<string>? folderApply;
    bool panelVisible;                            // the interface is on screen this frame (screenshot / recording notices go over the picture)
    (string Text, string Detail, uint Accent, double Until) sidebarNotice;   // over the bottom of the picture
    (string Text, string Detail, uint Accent, double Until, string? Group) topNotice;   // USB events while streaming: the space in the top bar

    static readonly uint PanelFill = Hex(0x100E15, .99f), EdgeLine = Borde, AccentBlue = Celeste, Soft = Blanco, Good = Verde, Warn = Dorado, Bad = Rojo, Dim = Gris;

    // ---- text helpers (window pixels) ----
    const float TextScale = 1.5f;
    void Tx(string s, float x, float y, float size, bool bold = false, uint? col = null)
    {
        if (string.IsNullOrEmpty(s)) return;
        float px = size * u * TextScale * Nominal;
        var font = Owner.TextFonts[^1];
        foreach (var candidate in Owner.TextFonts) if (candidate.FontSize >= px * Program.SdlCtx.DpiScale.X * .92f) { font = candidate; break; }
        draw.AddText(font, px, new Vector2(x, y), col ?? White, s);
    }
    float Tw(string s, float size, bool bold = false) => Measure(s, size, bold).X * u * TextScale;
    // Vertically centred on cy.
    void TxC(string s, float x, float cy, float size, bool bold = false, uint? col = null) => Tx(s, x, cy - size * u * TextScale * Nominal * .5f, size, bold, col);
    // Text is never cut or abbreviated: it wraps at spaces, and a word wider than the line is broken between characters.
    List<string> Wrap(string s, float size, bool bold, float maxPx)
    {
        var lines = new List<string>();
        if (string.IsNullOrEmpty(s)) return lines;
        string line = "";
        foreach (var word in s.Split(' '))
        {
            string tryLine = line.Length == 0 ? word : line + " " + word;
            if (line.Length == 0 || Tw(tryLine, size, bold) <= maxPx) { line = tryLine; }
            else { lines.Add(line); line = word; }
            while (line.Length > 1 && Tw(line, size, bold) > maxPx)
            {
                int n = line.Length - 1;
                while (n > 1 && Tw(line[..n], size, bold) > maxPx) n--;
                lines.Add(line[..n]);
                line = line[n..];
            }
        }
        lines.Add(line);
        return lines;
    }
    float LineHeight(float size) => size * u * TextScale * Nominal * 1.12f;
    // Draws the wrapped text from y downwards and returns its height.
    float TxWrap(IReadOnlyList<string> lines, float x, float y, float size, bool bold = false, uint? col = null)
    {
        for (int i = 0; i < lines.Count; i++) Tx(lines[i], x, y + i * LineHeight(size), size, bold, col);
        return lines.Count * LineHeight(size);
    }
    string Sens(string s) => Program.Options.StreamerMode && !string.IsNullOrEmpty(s) ? "••••••" : s;
    string Hidden(string s)
    {
        if (!Program.Options.StreamerMode || string.IsNullOrEmpty(s)) return s;
        if (usbSource?.SessionId is { Length: > 0 } id) s = s.Replace(id, "••••••");
        return s;
    }

    // ---- small vector glyphs ----
    void Glyph(string kind, Vector2 c, float s, uint col)
    {
        float r = s / 2, t = Math.Max(1.6f, s * .09f);
        Vector2 P(float x, float y) => c + new Vector2(x, y) * r;
        switch (kind)
        {
            case "full":
                foreach (var (sx, sy) in new[] { (-1, -1), (1, -1), (1, 1), (-1, 1) })
                {
                    draw.PathLineTo(P(sx * .85f, sy * .35f)); draw.PathLineTo(P(sx * .85f, sy * .85f)); draw.PathLineTo(P(sx * .35f, sy * .85f));
                    draw.PathStroke(col, ImDrawFlags.None, t);
                }
                break;
            case "cam":
                draw.AddRect(P(-.9f, -.5f), P(.9f, .7f), col, r * .25f, ImDrawFlags.RoundCornersAll, t);
                draw.AddRectFilled(P(-.35f, -.78f), P(.35f, -.5f), col, r * .08f);
                draw.AddCircle(P(0, .1f), r * .38f, col, 20, t);
                break;
            case "rec":
                draw.AddCircle(c, r * .88f, col, 28, t);
                draw.AddCircleFilled(c, r * .52f, col, 24);
                break;
            case "recfill": draw.AddCircleFilled(c, r * .8f, col, 24); break;
            case "stop":
                draw.AddCircle(c, r * .88f, col, 28, t);
                draw.AddRectFilled(P(-.4f, -.4f), P(.4f, .4f), col, r * .08f);
                break;
            case "rot":
                draw.PathArcTo(c, r * .72f, -MathF.PI * .1f, MathF.PI * 1.45f, 28); draw.PathStroke(col, ImDrawFlags.None, t);
                draw.AddTriangleFilled(P(.95f, -.18f), P(.45f, -.28f), P(.82f, -.72f), col);
                break;
            case "home":
                draw.PathLineTo(P(-.85f, -.05f)); draw.PathLineTo(P(0, -.85f)); draw.PathLineTo(P(.85f, -.05f)); draw.PathStroke(col, ImDrawFlags.None, t);
                draw.PathLineTo(P(-.6f, -.15f)); draw.PathLineTo(P(-.6f, .8f)); draw.PathLineTo(P(.6f, .8f)); draw.PathLineTo(P(.6f, -.15f)); draw.PathStroke(col, ImDrawFlags.None, t);
                break;
            case "power":
                draw.PathArcTo(c, r * .72f, -MathF.PI * .32f, MathF.PI * 1.32f, 28); draw.PathStroke(col, ImDrawFlags.None, t);
                draw.AddLine(P(0, -.95f), P(0, -.1f), col, t);
                break;
            case "eye":
            case "eyeoff":
                draw.PathLineTo(P(-.95f, 0)); draw.PathBezierCubicCurveTo(P(-.5f, -.75f), P(.5f, -.75f), P(.95f, 0), 16);
                draw.PathBezierCubicCurveTo(P(.5f, .75f), P(-.5f, .75f), P(-.95f, 0), 16); draw.PathStroke(col, ImDrawFlags.Closed, t);
                draw.AddCircleFilled(c, r * .28f, col, 16);
                if (kind == "eyeoff") draw.AddLine(P(-.8f, .8f), P(.8f, -.8f), col, t * 1.2f);
                break;
            case "info":
                draw.AddCircle(c, r * .9f, col, 28, t);
                draw.AddCircleFilled(P(0, -.42f), r * .09f, col, 10);
                draw.AddLine(P(0, -.12f), P(0, .5f), col, t * 1.2f);
                break;
            case "live":
                draw.AddCircleFilled(c, r * .28f, col, 16);
                draw.PathArcTo(c, r * .62f, -MathF.PI * .3f, MathF.PI * .3f, 10); draw.PathStroke(col, ImDrawFlags.None, t);
                draw.PathArcTo(c, r * .62f, MathF.PI * .7f, MathF.PI * 1.3f, 10); draw.PathStroke(col, ImDrawFlags.None, t);
                draw.PathArcTo(c, r * 1.0f, -MathF.PI * .3f, MathF.PI * .3f, 12); draw.PathStroke(col, ImDrawFlags.None, t);
                draw.PathArcTo(c, r * 1.0f, MathF.PI * .7f, MathF.PI * 1.3f, 12); draw.PathStroke(col, ImDrawFlags.None, t);
                break;
            case "qr":
                foreach (var (qx, qy) in new[] { (-.9f, -.9f), (.1f, -.9f), (-.9f, .1f) })
                {
                    draw.AddRect(P(qx, qy), P(qx + .8f, qy + .8f), col, 0, ImDrawFlags.None, t);
                    draw.AddRectFilled(P(qx + .26f, qy + .26f), P(qx + .54f, qy + .54f), col);
                }
                draw.AddRectFilled(P(.18f, .18f), P(.42f, .42f), col); draw.AddRectFilled(P(.62f, .18f), P(.9f, .42f), col);
                draw.AddRectFilled(P(.18f, .62f), P(.42f, .9f), col); draw.AddRectFilled(P(.62f, .62f), P(.9f, .9f), col);
                break;
            case "gear":
                for (int i = 0; i < 8; i++)
                {
                    float a = i * MathF.PI / 4;
                    draw.AddLine(c + new Vector2(MathF.Cos(a), MathF.Sin(a)) * r * .62f, c + new Vector2(MathF.Cos(a), MathF.Sin(a)) * r * .92f, col, t * 1.5f);
                }
                draw.AddCircle(c, r * .6f, col, 24, t); draw.AddCircle(c, r * .24f, col, 16, t);
                break;
            case "menu":
                for (int i = -1; i <= 1; i++) draw.AddLine(P(-.8f, i * .55f), P(.8f, i * .55f), col, t * 1.2f);
                break;
            case "copy":
                draw.AddRect(P(-.35f, -.35f), P(.8f, .8f), col, r * .15f, ImDrawFlags.RoundCornersAll, t);
                draw.PathLineTo(P(-.35f, .35f)); draw.PathLineTo(P(-.8f, .35f)); draw.PathLineTo(P(-.8f, -.8f)); draw.PathLineTo(P(.35f, -.8f)); draw.PathLineTo(P(.35f, -.35f));
                draw.PathStroke(col, ImDrawFlags.None, t);
                break;
            case "video":
                draw.AddRect(P(-.9f, -.5f), P(.3f, .5f), col, r * .2f, ImDrawFlags.RoundCornersAll, t);
                draw.AddTriangleFilled(P(.45f, -.05f), P(.95f, -.5f), P(.95f, .5f), col);
                break;
            case "gauge":
                draw.PathArcTo(c + new Vector2(0, r * .2f), r * .82f, MathF.PI, MathF.PI * 2, 24); draw.PathStroke(col, ImDrawFlags.None, t);
                draw.AddLine(P(0, .2f), P(.5f, -.35f), col, t);
                draw.AddCircleFilled(P(0, .2f), r * .12f, col, 12);
                break;
            case "vol":
                draw.AddTriangleFilled(P(-.2f, -.5f), P(-.2f, .5f), P(-.85f, 0), col);
                draw.AddRectFilled(P(-.85f, -.3f), P(-.4f, .3f), col);
                draw.PathArcTo(P(-.05f, 0), r * .55f, -MathF.PI * .28f, MathF.PI * .28f, 10); draw.PathStroke(col, ImDrawFlags.None, t);
                draw.PathArcTo(P(-.05f, 0), r * .95f, -MathF.PI * .28f, MathF.PI * .28f, 12); draw.PathStroke(col, ImDrawFlags.None, t);
                break;
            case "sparkle":
                draw.AddQuadFilled(P(0, -.95f), P(.22f, 0), P(0, .95f), P(-.22f, 0), col);
                draw.AddQuadFilled(P(-.95f, 0), P(0, -.22f), P(.95f, 0), P(0, .22f), col);
                draw.AddQuadFilled(P(.5f, -.8f), P(.62f, -.62f), P(.5f, -.44f), P(.38f, -.62f), col);
                break;
            case "usb":
                draw.AddLine(P(-.9f, 0), P(.7f, 0), col, t);
                draw.AddCircleFilled(P(-.9f, 0), r * .18f, col, 12);
                draw.AddTriangleFilled(P(.65f, -.22f), P(.65f, .22f), P(.98f, 0), col);
                draw.PathLineTo(P(-.3f, 0)); draw.PathLineTo(P(0, -.55f)); draw.PathLineTo(P(.3f, -.55f)); draw.PathStroke(col, ImDrawFlags.None, t);
                draw.PathLineTo(P(-.1f, 0)); draw.PathLineTo(P(.15f, .5f)); draw.PathLineTo(P(.4f, .5f)); draw.PathStroke(col, ImDrawFlags.None, t);
                break;
            default:
                Icon(draw, kind, c, s, col);
                break;
        }
    }

    // ---- button / pill ----
    bool Ui(string id, float x, float y, float w, float h, string label, string glyph = "", string hint = "",
            bool active = false, bool danger = false, float fs = 19, bool iconOnly = false, uint? glyphColor = null, uint? fill = null)
    {
        ImGui.SetCursorScreenPos(new Vector2(x, y));
        bool pressed = ImGui.InvisibleButton(id, new Vector2(w, h));
        bool hot = ImGui.IsItemHovered(), focused = ImGui.IsItemFocused();
        uint back = fill ?? (danger ? Hex(0xF09595, hot ? .24f : .10f) : active ? Hex(0xD0FF00, hot ? .24f : .14f) : Hex(0xFFFFFF, hot ? .14f : .06f));
        float round = Math.Min(h * .5f, 14 * u);
        var min = new Vector2(x, y); var max = new Vector2(x + w, y + h);
        draw.AddRectFilled(min, max, back, round);
        draw.AddRect(min, max, danger ? Hex(0xF09595, .7f) : active ? Lima : EdgeLine, round, ImDrawFlags.RoundCornersAll, 1.3f * u);
        if (focused) draw.AddRect(min - new Vector2(2 * u), max + new Vector2(2 * u), Lima, round + 2 * u, ImDrawFlags.RoundCornersAll, 2.4f * u);
        uint ink = glyphColor ?? (danger ? Rojo : active ? Lima : White);
        float cy = y + h / 2, gs = Math.Min(h * .5f, 24 * u);
        if (iconOnly && glyph.Length > 0) { Glyph(glyph, new Vector2(x + w / 2, cy), gs, ink); return pressed; }
        float tx = x + 14 * u;
        if (glyph.Length > 0) { Glyph(glyph, new Vector2(tx + gs / 2, cy), gs, ink); tx += gs + 10 * u; }
        float hintW = hint.Length > 0 ? Tw(hint, fs - 3) + 12 * u : 0;
        var labelLines = Wrap(label, fs, true, w - (tx - x) - hintW - 12 * u);
        float labelTop = cy - labelLines.Count * LineHeight(fs) / 2 + (LineHeight(fs) - fs * u * TextScale * Nominal) / 2;
        if (glyph.Length == 0 && hint.Length == 0 && w < 240 * u) tx = x + (w - labelLines.Max(line => Tw(line, fs, true))) / 2;   // a small button
        TxWrap(labelLines, tx, labelTop, fs, true, danger ? Rojo : active ? Lima : White);
        if (hint.Length > 0) TxC(hint, x + w - 14 * u - Tw(hint, fs - 3), cy, fs - 3, false, Dim);
        return pressed;
    }

    // ---- notices ----
    // One look for every notice: the pop-ups, the card under Disconnect (screenshot / recording) and the error cards: a dark rounded card with an
    // accent ring and dot, a bold line and a dim detail line.
    // sidebar: the card under Disconnect when the session panel is showing (screenshot / recording); otherwise a pop-up so it is never missed.
    // group: one notice per kind of event; a new one replaces the older one instead of stacking beside it.
    // top: while the stream screen is up, show it in the top bar (between the title and the buttons) instead of as a pop-up.
    void Notify(string text, string detail = "", uint? accent = null, double seconds = 4, bool sidebar = false, string? group = null, bool top = false)
    {
        double now = ImGui.GetTime();
        uint col = accent ?? AccentBlue;
        if (sidebar && panelVisible) { sidebarNotice = (text, detail, col, now + 12); return; }
        if (group is not null)
        {
            toasts.RemoveAll(t => t.Group == group);
            if (topNotice.Group == group) topNotice = default;
        }
        if (top && player is not null && !streamSettings && !hideText) { topNotice = (text, detail, col, now + seconds, group); return; }
        toasts.RemoveAll(t => t.Text == text && t.Detail == detail);
        toasts.Add(new Toast(text, detail, col, now + seconds, group));
        if (toasts.Count > 3) toasts.RemoveAt(0);
    }
    (float W, float H) NoticeSize(string text, string detail, float maxW, float title = 23, float sub = 15, float minW = 320)
    {
        float k = title / 23f;
        string d = Hidden(detail);
        float w = Math.Min(maxW, Math.Max(Math.Max(Tw(Hidden(text), title, true), Tw(d, sub)) + 70 * u * k, minW * u));
        return (w, NoticeHeight(Hidden(text), d, w, title, sub));
    }
    // 50 / 66 px at the usual size; every extra wrapped line adds its own height so nothing is cut off.
    float NoticeHeight(string text, string detail, float w, float title, float sub)
    {
        float k = title / 23f, textW = w - 70 * u * k;
        float h = (detail.Length > 0 ? 66 : 50) * u * k;
        h += (Wrap(text, title, true, textW).Count - 1) * LineHeight(title);
        if (detail.Length > 0) h += (Wrap(detail, sub, false, textW).Count - 1) * LineHeight(sub);
        return h;
    }
    void DrawNotice(float x, float y, float w, float h, string text, string detail, uint accent, float fade = 1, float title = 23, float sub = 15)
    {
        float k = title / 23f, textW = w - 70 * u * k;
        var t = Wrap(Hidden(text), title, true, textW);
        var d = Wrap(Hidden(detail), sub, false, textW);
        h = Math.Max(h, NoticeHeight(Hidden(text), Hidden(detail), w, title, sub));
        draw.AddRectFilled(new Vector2(x, y), new Vector2(x + w, y + h), Hex(0x100E15, .97f * fade), 14 * u * k);
        draw.AddRect(new Vector2(x, y), new Vector2(x + w, y + h), (accent & 0x00FFFFFFu) | ((uint)(230 * fade) << 24), 14 * u * k, ImDrawFlags.RoundCornersAll, 2 * u);
        draw.AddCircleFilled(new Vector2(x + 26 * u * k, y + h / 2), 7 * u * k, accent, 20);
        float titleH = TxWrap(t, x + 46 * u * k, y + (d.Count > 0 ? 8 : 12) * u * k, title, true);
        TxWrap(d, x + 46 * u * k, y + (d.Count > 0 ? 8 : 12) * u * k + titleH + 2 * u * k, sub, false, Dim);
    }
    // "USB unavailable. Check the folder." -> ("USB unavailable", "Check the folder.")
    static (string, string) SplitNotice(string text)
    {
        foreach (var sep in new[] { ". ", ": " })
        {
            int i = text.IndexOf(sep, StringComparison.Ordinal);
            if (i >= 6 && i < text.Length - sep.Length) return (text[..i], text[(i + sep.Length)..]);
        }
        return (text.TrimEnd('.'), "");
    }
    void DrawToasts(Vector2 size, float top)
    {
        double now = ImGui.GetTime();
        toasts.RemoveAll(t => t.Until < now);
        float y = top + 12 * u;
        foreach (var t in toasts)
        {
            var (w, h) = NoticeSize(t.Text, t.Detail, size.X * .9f);
            double left = t.Until - now; float fade = (float)Math.Clamp(left / .4, 0, 1);
            DrawNotice((size.X - w) / 2, y, w, h, t.Text, t.Detail, t.Accent, fade);
            y += h + 8 * u;
        }
    }

    // ---- folder choice for the recordings / screenshots paths ----
    void PickFolder(string title, string? current, Action<string> apply)
    {
        if (folderPick is not null) return;
        folderApply = apply;
        folderPick = OperatingSystem.IsMacOS() ? Platform.Specific.Mac.MacDesktop.PickFolder(title, current) : WinFolderDialog.Pick(title, current);
    }
    void PollFolderPick()
    {
        if (folderPick?.IsCompleted != true) return;
        var done = folderPick; folderPick = null;
        string? chosen = null;
        try { chosen = done.GetAwaiter().GetResult(); } catch (Exception) { }
        if (!string.IsNullOrEmpty(chosen))
        {
            folderApply?.Invoke(chosen);
            SaveSettings();
            Notify(L("Carpeta guardada", "Folder saved"), chosen, Good);
        }
        folderApply = null;
    }
    static string PathLabel(string? p) => string.IsNullOrEmpty(p) ? L("Sin elegir", "Not chosen") : p;

    // ---- controller button glyphs: drawn for the controller that is connected (same designs as the Android app) ----
    enum PadStyle { Xbox, PlayStation, Nintendo }
    enum PadButton { South, East, West, North }
    PadStyle CurrentPadStyle()
    {
        string name = (Owner.Pads?.ActiveName ?? "").ToLowerInvariant();
        ushort vendor = Owner.Pads?.ActiveVendor ?? 0;
        if (vendor == 0x054c || name.Contains("dualsense") || name.Contains("dualshock") || name.Contains("playstation")) return PadStyle.PlayStation;
        if (vendor == 0x057e || name.Contains("nintendo") || name.Contains("pro controller") || name.Contains("joy-con")) return PadStyle.Nintendo;
        return PadStyle.Xbox;
    }
    // Centre c and diameter d in window pixels. Buttons are named by position: South is the bottom one.
    void PadGlyph(PadButton button, Vector2 c, float d)
    {
        var style = CurrentPadStyle();
        float r = d / 2, t = Math.Max(1.5f, d * .085f);
        Vector2 P(float x, float y) => c + new Vector2(x, y) * r;
        if (style != PadStyle.PlayStation)
        {
            string letter = style == PadStyle.Nintendo
                ? button switch { PadButton.South => "B", PadButton.East => "A", PadButton.West => "Y", _ => "X" }
                : button switch { PadButton.South => "A", PadButton.East => "B", PadButton.West => "X", _ => "Y" };
            uint fill = style == PadStyle.Nintendo ? Color(.27f, .29f, .35f)
                : button switch { PadButton.South => Color(.26f, .63f, .28f), PadButton.East => Color(.90f, .22f, .21f), PadButton.West => Color(.12f, .53f, .90f), _ => Color(.99f, .85f, .21f) };
            uint ink = style == PadStyle.Xbox && button == PadButton.North ? Color(.20f, .17f, 0f) : White;
            draw.AddCircleFilled(c, r, fill, 28);
            float px = d * .74f;
            ImGui.PushFont(Owner.DesktopBold);
            var m = ImGui.CalcTextSize(letter) * (px / ImGui.GetFontSize());
            ImGui.PopFont();
            draw.AddText(Owner.DesktopBold, px, c - m / 2 + new Vector2(0, d * .03f), ink, letter);
            return;
        }
        draw.AddCircleFilled(c, r, Color(.165f, .188f, .259f), 28);
        switch (button)
        {
            case PadButton.South: { uint col = Color(.486f, .706f, 1f); draw.AddLine(P(-.42f, -.42f), P(.42f, .42f), col, t * 1.2f); draw.AddLine(P(.42f, -.42f), P(-.42f, .42f), col, t * 1.2f); break; }
            case PadButton.East: draw.AddCircle(c, r * .46f, Color(1f, .42f, .48f), 24, t * 1.2f); break;
            case PadButton.West: draw.AddRect(P(-.4f, -.4f), P(.4f, .4f), Color(.89f, .54f, .89f), 0, ImDrawFlags.None, t * 1.2f); break;
            default: draw.AddTriangle(P(0, -.5f), P(.48f, .36f), P(-.48f, .36f), Color(.30f, .84f, .64f), t * 1.2f); break;
        }
    }

    // ---- the viewers of this host: who is connected, with Trust, Controls, HOME and Kick for each ----
    // A viewer that sent no name shows as "Web viewer" or "Viewer"; Kick ends its connection and keeps that address out for a minute.
    // Controls/HOME are remembered for the viewer's device key (else its name); Trust (only for a viewer that proved its device key)
    // means it is never limited. "Trusted devices" lists every trusted device, connected or not, with Remove.
    static string ViewerLabel(ViewerInfo viewer) => viewer.Name.Length > 0 ? viewer.Name : L("Jugador ", "Player ") + (viewer.Index + 2);
    void ViewerList(Vector2 vmin, Vector2 vmax)
    {
        if (trustedOpen) { TrustedList(vmin, vmax); return; }
        var viewers = Invitados();
        if (viewers.Count == 0) { viewersOpen = false; return; }
        float vw = vmax.X - vmin.X, pad = 16 * u, buttonH = 32 * u;
        float cw = Math.Min(560 * u, vw - 2 * pad), nameW = cw - 2 * pad;
        var rows = new List<(ViewerInfo Viewer, List<string> Name, string Detail, float Height)>();
        float total = 0;
        foreach (var viewer in viewers)
        {
            var name = Wrap(ViewerLabel(viewer), 18, true, nameW);
            string detail = (viewer.Kind == "Browser" ? L("Navegador", "Browser") : L("Con la app", "With the app")) + LugarDe(viewer) + L("  ·  desde las ", "  ·  since ") + $"{viewer.Joined:HH:mm}" + (viewer.Trusted ? L("  ·  De confianza", "  ·  Trusted") : "");
            float height = name.Count * LineHeight(18) + LineHeight(13) + buttonH + 22 * u;
            rows.Add((viewer, name, detail, height));
            total += height + 6 * u;
        }
        float ch = 56 * u + total + 6 * u;
        float cx = vmax.X - cw - pad, cy = vmin.Y + pad;
        Card(cx, cy, cw, ch);
        Tx(L("Quién juega", "Who is playing"), cx + pad, cy + 12 * u, 20, true);
        if (Ui("viewers_close", cx + cw - pad - 76 * u, cy + 10 * u, 76 * u, 30 * u, L("Cerrar", "Close"), "", fs: 15)) viewersOpen = false;
        if (Ui("viewers_trusted", cx + cw - pad - 76 * u - 8 * u - 190 * u, cy + 10 * u, 190 * u, 30 * u, L("Equipos de confianza", "Trusted devices"), "", fs: 15)) trustedOpen = true;
        float ry = cy + 52 * u;
        foreach (var (viewer, name, detail, height) in rows)
        {
            draw.AddRectFilled(new Vector2(cx + pad / 2, ry), new Vector2(cx + cw - pad / 2, ry + height), Hex(0xFFFFFF, .05f), 12 * u);
            float top = ry + 8 * u;
            TxWrap(name, cx + pad, top, 18, true);
            Tx(detail, cx + pad, top + name.Count * LineHeight(18), 13, false, Dim);
            float by = ry + height - buttonH - 8 * u, bx = cx + cw - pad;
            string who = ViewerLabel(viewer);
            bx -= 86 * u;
            if (Ui("kick_" + viewer.Index, bx, by, 86 * u, buttonH, L("Sacar", "Remove"), "", danger: true, fs: 16))
                if (Registro?.Kick(viewer.Index) == true) Notify(L("Sacaste a ", "Removed ") + who, L("No puede volver durante un minuto", "They can't join again for a minute"), Good, 5);
            // in a room joined over the network only the first guest has a controller: this computer's
            if (!viewer.Trusted && (usbSession || viewer.Index == 0))
            {
                bx -= 116 * u + 8 * u;
                if (Ui("home_" + viewer.Index, bx, by, 116 * u, buttonH, viewer.NoHome ? L("HOME: No", "HOME: Off") : L("HOME: Sí", "HOME: On"), "", active: !viewer.NoHome, fs: 16))
                    Registro?.SetPermissions(viewer.Index, !viewer.NoControls, viewer.NoHome);
                bx -= 136 * u + 8 * u;
                if (Ui("controls_" + viewer.Index, bx, by, 136 * u, buttonH, viewer.NoControls ? L("Controles: No", "Controls: Off") : L("Controles: Sí", "Controls: On"), "", active: !viewer.NoControls, fs: 16))
                    Registro?.SetPermissions(viewer.Index, viewer.NoControls, !viewer.NoHome);
            }
            if (viewer.HasKey)
            {
                bx -= 100 * u + 8 * u;
                if (Ui("trust_" + viewer.Index, bx, by, 100 * u, buttonH, L("Confiar", "Trust"), "", active: viewer.Trusted, fs: 16) &&
                    Registro?.SetTrusted(viewer.Index, !viewer.Trusted) == true)
                    Notify(viewer.Trusted ? who + L(" ya no es de confianza", " is no longer trusted") : who + L(" es de confianza", " is trusted"), viewer.Trusted ? L("Puedes volver a limitarlo", "You can limit it again") : L("Lo recordamos y nunca se bloquea", "We remember it and it is never limited"), Good, 5);
            }
            ry += height + 6 * u;
        }
    }

    bool trustedOpen;   // the trusted-devices page of the viewer list
    void TrustedList(Vector2 vmin, Vector2 vmax)
    {
        var trusted = ViewerTrust.Trusted();
        float vw = vmax.X - vmin.X, pad = 16 * u, rowH = 48 * u;
        float cw = Math.Min(560 * u, vw - 2 * pad);
        float ch = 56 * u + Math.Max(1, trusted.Count) * (rowH + 6 * u) + 6 * u;
        float cx = vmax.X - cw - pad, cy = vmin.Y + pad;
        Card(cx, cy, cw, ch);
        Tx(L("Equipos de confianza", "Trusted devices"), cx + pad, cy + 12 * u, 20, true);
        if (Ui("trusted_back", cx + cw - pad - 76 * u, cy + 10 * u, 76 * u, 30 * u, L("Volver", "Back"), "", fs: 15)) trustedOpen = false;
        float ry = cy + 52 * u;
        if (trusted.Count == 0) Tx(L("Ninguno todavía. Toca Confiar en alguien que esté jugando.", "None yet. Choose Trust on someone who is playing."), cx + pad, ry + 12 * u, 15, false, Dim);
        foreach (var (keyId, name) in trusted)
        {
            draw.AddRectFilled(new Vector2(cx + pad / 2, ry), new Vector2(cx + cw - pad / 2, ry + rowH), Hex(0xFFFFFF, .05f), 12 * u);
            Tx(name.Length > 0 ? name : L("Equipo", "Device"), cx + pad, ry + 6 * u, 17, true);
            Tx(L("Llave …", "Key …") + keyId[^8..], cx + pad, ry + 6 * u + LineHeight(17), 13, false, Dim);
            if (Ui("trusted_remove_" + keyId, cx + cw - pad - 96 * u, ry + (rowH - 32 * u) / 2, 96 * u, 32 * u, L("Quitar", "Remove"), "", danger: true, fs: 16))
            {
                if (Registro is { } registro) registro.ForgetTrusted(keyId); else ViewerTrust.SetTrusted(keyId, "", false);
                Notify((name.Length > 0 ? name : L("Equipo", "Device")) + L(" ya no es de confianza", " is no longer trusted"), "", Good, 5);
            }
            ry += rowH + 6 * u;
        }
    }

    bool viewersOpen;                    // the host's viewer list (names and Kick) is showing over the picture

    // Pictures that really change on screen per second: counted after frame interpolation and after a neural network, which
    // changes the picture only as fast as it runs. Without the upscaler, the decoded rate.
    float ShownFps() => Upscaling.UpscaleEngine.ShownRate is { } shown ? (float)shown : player?.DecodedFps ?? 0;

    // "1920x1080": the stream picture's size, and the size of the final picture: the upscaler's output, or the stream picture
    // itself without upscaling (the window only scales it for display)
    string InputResolution() => player?.Video is { } v && v.TargetTextureSize.w > 0 ? $"{v.TargetTextureSize.w}x{v.TargetTextureSize.h}" : L("Todavía no", "Not yet");
    string ViewerResolution() =>
        Upscaling.UpscaleEngine.ShownRate is not null && Upscaling.UpscaleEngine.ViewerSize.W > 0 ? $"{Upscaling.UpscaleEngine.ViewerSize.W}x{Upscaling.UpscaleEngine.ViewerSize.H}" : InputResolution();

    // The server's announcements between left and right (window pixels), in their colours. Text that fits is centred and
    // still; longer text scrolls right to left. Drawn only while something is announced and there is room for a few words.
    string bannerSource = "";
    List<(string Text, uint Color)> bannerParts = new();
    void Banner(float left, float right, float centerY, float fontPx)
    {
        string text = ServerAnnouncements.Text;
        if (text.Length == 0 || right - left < fontPx * 8) return;
        if (!ReferenceEquals(text, bannerSource))
        {
            bannerSource = text;
            bannerParts = ServerAnnouncements.Segments(text)
                .Select(s => (s.Text, s.Rgb is { } rgb ? Color((rgb >> 16 & 255) / 255f, (rgb >> 8 & 255) / 255f, (rgb & 255) / 255f) : Hex(0xC4CBD6)))
                .ToList();
        }
        var font = Owner.DesktopFont;
        ImGui.PushFont(font);
        float k = fontPx / ImGui.GetFontSize();
        var widths = bannerParts.Select(p => ImGui.CalcTextSize(p.Text).X * k).ToArray();
        ImGui.PopFont();
        float width = widths.Sum(), room = right - left;
        void Line(float x)
        {
            for (int i = 0; i < bannerParts.Count; i++)
            {
                draw.AddText(font, fontPx, new Vector2(x, centerY - fontPx * .5f), bannerParts[i].Color, bannerParts[i].Text);
                x += widths[i];
            }
        }
        if (width <= room) { Line(left + (room - width) / 2); return; }
        float period = width + fontPx * 4, offset = (float)(ImGui.GetTime() * fontPx * 3 % period);   // about three letter heights per second
        draw.PushClipRect(new Vector2(left, centerY - fontPx), new Vector2(right, centerY + fontPx), true);
        for (float x = left - offset; x < right; x += period) Line(x);
        draw.PopClipRect();
    }

    void ToggleStreamer()
    {
        Program.Options.StreamerMode = !Program.Options.StreamerMode; SaveSettings();
        Notify(Program.Options.StreamerMode ? L("Modo streamer encendido", "Streamer mode on") : L("Modo streamer apagado", "Streamer mode off"),
            Program.Options.StreamerMode ? L("El ID, la clave y los enlaces quedan tapados", "The ID, password and links are hidden") : "", Program.Options.StreamerMode ? Good : AccentBlue);
    }
    // Left / right on the focused volume control (keyboard or controller) change it in 5% steps; a ring shows it has the focus.
    void VolumeByKeys(NxRemotePlay.Client.Targets.Player.BaseAudioPlayerTarget audio)
    {
        if (!ImGui.IsItemFocused()) return;
        draw.AddRect(ImGui.GetItemRectMin(), ImGui.GetItemRectMax(), Lima, 10 * u, ImDrawFlags.RoundCornersAll, 2 * u);
        if (ImGui.IsKeyPressed(ImGuiKey.LeftArrow)) audio.Volume = Math.Max(0f, audio.Volume - .05f);
        else if (ImGui.IsKeyPressed(ImGuiKey.RightArrow)) audio.Volume = Math.Min(1f, audio.Volume + .05f);
    }

    // The controller has been handed to the interface while the interface itself is hidden (full screen, or Hide UI): everything the
    // interface offers, as one side panel the controller can drive. It goes away when the controller goes back to the Switch.
    void QuickSidebar(Vector2 size)
    {
        float W = size.X, H = size.Y;
        u = Math.Clamp(Math.Min(W / 1280f, H / 720f), .72f, 1.6f);
        float pw = Math.Min(340 * u, W * .6f), x = W - pw - 12 * u, y = 12 * u, h = H - 24 * u, pad = 14 * u, bw = pw - pad * 2;
        Card(x, y, pw, h);
        float headerH = TxWrap(Wrap(L("El mando mueve la app", "The controller moves the app"), 19, true, bw), x + pad, y + 10 * u, 19, true);
        float hintH = TxWrap(Wrap(L("Toca el botón central para volver al juego", "Press the centre button to go back to the game"), 13, false, bw), x + pad, y + 10 * u + headerH + 3 * u, 13, false, Dim);

        var local = browser?.Link;
        var pub = Enlace(true);
        var rows = new List<(string Id, string Label, string Glyph, string Hint, bool Active, bool Danger, Action Do)>
        {
            ("show", L("Mostrar todo", "Show everything"), "eye", "H", false, false, () => hideText = false),
            ("streamer", L("Modo streamer", "Streamer mode"), "live", Program.Options.StreamerMode ? L("Sí", "On") : L("No", "Off"), Program.Options.StreamerMode, false, ToggleStreamer),
            ("settings", L("Ajustes", "Settings"), "gear", "", false, false, () => { streamSettings = true; page = Page.Settings; }),
            ("full", Program.SdlCtx.IsFullscreen ? L("Salir de pantalla completa", "Exit full screen") : L("Pantalla completa", "Full screen"), "full", Program.SdlCtx.IsFullscreen ? "Esc" : "F", false, false, () => Program.SdlCtx.SetFullScreen(!Program.SdlCtx.IsFullscreen)),
            ("shot", L("Captura", "Screenshot"), "cam", "S", false, false, Screenshot),
            ("rec", recorder is null ? L("Grabar", "Record") : L("Parar la grabación", "Stop recording"), recorder is null ? "rec" : "stop", "R", false, recorder is not null, ToggleRecording),
            ("rot", L("Girar", "Rotate"), "rot", "T", false, false, Rotate),
            ("home", "HOME", "home", "", false, false, () => controller?.TapHome(ImGui.GetTime())),
            ("fps", L("FPS en pantalla", "FPS on screen"), "gauge", Program.Options.ShowFpsOverlay ? L("Sí", "On") : L("No", "Off"), Program.Options.ShowFpsOverlay, false, () => { Program.Options.ShowFpsOverlay = !Program.Options.ShowFpsOverlay; SaveSettings(); }),
            ("upscale", L("Siguiente mejora de imagen", "Next picture enhancement"), "sparkle", "U", false, false, CycleUpscaling),
            ("volume", "", "vol", "", false, false, () => { }),
        };
        if (usbSource?.SupportsVideoBitrate == true) rows.Add(("bitrate", "", "gauge", "", false, false, () => { }));
        if (local is not null)
        {
            rows.Add(("openlocal", L("Abrir el enlace de casa", "Open the home link"), "ext", "", false, false, () => SystemUtil.OpenURL(EnlaceCompleto(local).ToString())));
            rows.Add(("copylocal", L("Copiar el enlace de casa", "Copy the home link"), "copy", "", false, false, () => { ImGui.SetClipboardText(EnlaceCompleto(local).ToString()); Notify(L("Enlace copiado", "Link copied"), L("Quien lo tenga entra sin clave", "Whoever has it joins without a password"), Good, 3); }));
        }
        if (pub is not null)
        {
            rows.Add(("openpublic", L("Abrir el enlace de internet", "Open the internet link"), "ext", "", false, false, () => SystemUtil.OpenURL(EnlaceCompleto(pub).ToString())));
            rows.Add(("copypublic", L("Copiar el enlace de internet", "Copy the internet link"), "copy", "", false, false, () => { ImGui.SetClipboardText(EnlaceCompleto(pub).ToString()); Notify(L("Enlace copiado", "Link copied"), L("Quien lo tenga entra sin clave", "Whoever has it joins without a password"), Good, 3); }));
        }
        rows.Add(("disc", L("Desconectar", "Disconnect"), "power", "", false, true, UserDisconnect));

        float top = y + 10 * u + headerH + 3 * u + hintH + 16 * u, footer = 34 * u, gap = 4 * u;
        float rowH = Math.Clamp((y + h - footer - top) / (rows.Count + .8f) - gap, 22 * u, 30 * u);
        float ry = top;
        foreach (var row in rows)
        {
            if (row.Id == "volume" && player!.Manager.AudioTarget is { } audio)
            {
                float cyv = ry + rowH / 2, sx = x + pad + 38 * u, sw = bw - 38 * u - 58 * u;
                Glyph("vol", new Vector2(x + pad + 12 * u, cyv), 22 * u, Soft);
                ImGui.SetCursorScreenPos(new Vector2(sx - 10 * u, ry));
                ImGui.InvisibleButton("##qvolume", new Vector2(sw + 20 * u, rowH));
                if (ImGui.IsItemActive()) audio.Volume = Math.Clamp((ImGui.GetIO().MousePos.X - sx) / sw, 0f, 1f);
                VolumeByKeys(audio);
                float level = Math.Clamp(audio.Volume, 0f, 1f);
                draw.AddRectFilled(new Vector2(sx, cyv - 3 * u), new Vector2(sx + sw, cyv + 3 * u), Hex(0xFFFFFF, .16f), 3 * u);
                draw.AddRectFilled(new Vector2(sx, cyv - 3 * u), new Vector2(sx + sw * level, cyv + 3 * u), Lima, 3 * u);
                draw.AddCircleFilled(new Vector2(sx + sw * level, cyv), 8 * u, White, 20);
                string vtxt = (int)(level * 100) + "%";
                TxC(vtxt, x + pw - pad - Tw(vtxt, 16, true), cyv, 16, true, Soft);
                ry += rowH + gap;
                continue;
            }
            if (row.Id == "volume") continue;
            if (row.Id == "bitrate")
            {
                EnVentana();
                Calidad("##qbitrate", x / u + 6, (ry + 14 * u) / u);
                ry += 50 * u + gap;
                continue;
            }
            if (Ui("qs_" + row.Id, x + pad, ry, bw, rowH, row.Label, row.Glyph, row.Hint, active: row.Active, danger: row.Danger, fs: 17))
            {
                row.Do();
                if (player is null) return;   // Disconnect ended the session in the middle of the frame
            }
            ry += rowH + gap;
        }
        // state and live numbers
        string state = (player!.HasDecodedFrame ? L("Conectada", "Connected") : L("Conectando", "Connecting")) + $"  \u2022  {ShownFps():F0} FPS";
        if (usbVideoMeter is not null) { var r = usbVideoMeter.Snapshot(); if (r.Seconds >= 1) state += $"  \u2022  {r.RecentMbps:F1} Mb/s"; }
        var stateLines = Wrap(state, 14, false, bw);
        TxWrap(stateLines, x + pad, y + h - 26 * u - (stateLines.Count - 1) * LineHeight(14), 14, false, Dim);
    }

    // A hint for the control under the mouse: call while it is hovered; drawn last (DrawHoverHint) as a small card beside the mouse
    // with the text wrapped to a readable width, never one line across the window.
    string? hoverHint;
    void Hint(string text) => hoverHint = text;
    void DrawHoverHint()
    {
        string? text = hoverHint;
        hoverHint = null;
        var mouse = ImGui.GetIO().MousePos;
        if (string.IsNullOrEmpty(text)) return;
        var saved = draw;
        draw = ImGui.GetForegroundDrawList();
        var screen = ImGui.GetIO().DisplaySize;
        float pad = 12 * u, maxW = Math.Min(360 * u, screen.X - 32 * u);
        var lines = Wrap(text, 15, false, maxW - pad * 2);
        float w = Math.Min(maxW, System.Linq.Enumerable.Max(lines, l => Tw(l, 15)) + pad * 2), h = lines.Count * LineHeight(15) + pad * 2 - 4 * u;
        float x = Math.Clamp(mouse.X + 18 * u, 8 * u, screen.X - w - 8 * u);
        float y = mouse.Y + 22 * u + h > screen.Y - 8 * u ? mouse.Y - h - 12 * u : mouse.Y + 22 * u;
        draw.AddRectFilled(new Vector2(x, y), new Vector2(x + w, y + h), Hex(0x1C1924, .99f), 10 * u);
        draw.AddRect(new Vector2(x, y), new Vector2(x + w, y + h), EdgeLine, 10 * u, ImDrawFlags.RoundCornersAll, 1.2f * u);
        TxWrap(lines, x + pad, y + pad - 2 * u, 15, false, Soft);
        draw = saved;
    }

    void Card(float x, float y, float w, float h)
    {
        draw.AddRectFilled(new Vector2(x, y), new Vector2(x + w, y + h), PanelFill, 16 * u);
        draw.AddRect(new Vector2(x, y), new Vector2(x + w, y + h), EdgeLine, 16 * u, ImDrawFlags.RoundCornersAll, 1.3f * u);
    }

    // The live numbers shown in the Stream info card.
    (string Fps, string Received, string Rate, string RateAverage, string State, uint StateColor, string Codec) LiveNumbers()
    {
        string fpsText = $"{ShownFps():F0} FPS", received = "", rate = "", rateAverage = "";
        if (usbVideoMeter is not null)
        {
            var r = usbVideoMeter.Snapshot();
            received = $"{usbVideoMeter.ReceivedFps():F0} FPS";
            rate = r.Seconds < 1 ? L("midiendo…", "measuring…") : $"{r.RecentMbps:F1} Mb/s";
            if (r.Seconds >= 1) rateAverage = $"{r.AverageMbps:F1} Mb/s";
        }
        bool reconnecting = status.Contains("reconnecting", StringComparison.OrdinalIgnoreCase);
        string state = reconnecting ? L("Volviendo a conectar…", "Reconnecting…") : player!.HasDecodedFrame ? "" : L("Esperando la imagen", "Waiting for the picture");   // empty: all is well
        return (fpsText, received, rate, rateAverage, state, reconnecting || !player.HasDecodedFrame ? Warn : Good, player.Manager.HasVideo ? "H.264" : L("Solo sonido", "Sound only"));
    }

    // ---- Stream info: the connection state, numbers and browser links, opened from the top bar ----
    bool infoOpen;
    Vector2 infoMin, infoMax;   // the button's rectangle, so a click on it is not also "a click outside the card"
    void StreamInfoCard(float W, float topH)
    {
        var (fps, received, rate, average, state, stateColor, codec) = LiveNumbers();
        var local = browser?.Link;
        var pub = Enlace(true);
        var rows = new List<(string Label, string Value, uint Color)>
        {
            (L("Conexión", "Connection"), state.Length > 0 ? state : L("Bien", "Good"), stateColor), (L("En pantalla", "On screen"), fps, White),
        };
        if (received.Length > 0) rows.Add((L("Llegan de la consola", "From the console"), received, White));
        rows.Add((L("Tamaño que llega", "Size received"), InputResolution(), White));
        rows.Add((L("Tamaño en pantalla", "Size on screen"), ViewerResolution(), White));
        rows.Add((L("Datos por segundo", "Data per second"), rate.Length > 0 ? rate : L("Sin medir", "Not measured"), White));
        if (average.Length > 0) rows.Add((L("Promedio", "Average"), average, White));
        if (usbSource?.SupportsVideoBitrate == true) rows.Add((L("Calidad elegida", "Chosen quality"), UsbBitrateText(true), White));
        rows.Add(("Video", codec, White));
        float pad = 18 * u, rowH = 34 * u, linkH = 58 * u, headH = 44 * u;
        int links = (local is not null ? 1 : 0) + (pub is not null ? 1 : 0);
        string noLinks = browserStarting is not null ? L("Preparando el enlace…", "Getting the link ready…") : usbSession ? L("La entrada por navegador está apagada", "Browser access is off") : Tr(status);
        float w = Math.Min(W - 24 * u, 470 * u);
        float h = headH + rows.Count * rowH + 14 * u + (links > 0 ? links * linkH : rowH) + pad;
        float x = Math.Max(12 * u, infoMin.X), y = topH;
                Card(x, y, w, h);
        Tx(L("Datos de la conexión", "Connection numbers"), x + pad, y + 10 * u, 20, true);
        float ry = y + headH;
        foreach (var (label, value, color) in rows)
        {
            TxC(label, x + pad, ry + rowH / 2, 16, false, Dim);
            TxC(value, x + w - pad - Tw(value, 18, true), ry + rowH / 2, 18, true, color);
            ry += rowH;
        }
        draw.AddLine(new Vector2(x + pad, ry + 6 * u), new Vector2(x + w - pad, ry + 6 * u), EdgeLine, 1.2f * u);
        ry += 14 * u;
        void LinkRow(string tag, string glyph, Uri link)
        {
            float cy = ry + linkH / 2, bh = 38 * u, bx = x + w - pad;
            Glyph(glyph, new Vector2(x + pad + 11 * u, cy), 22 * u, Soft);
            Tx(tag, x + pad + 30 * u, cy - 17 * u, 13, false, Dim);
            Tx(Sens(link.Authority), x + pad + 30 * u, cy - 2 * u, 18, true);
            if (!Program.Options.StreamerMode && !(EnlaceUnico && link == browser?.Link)) { bx -= 38 * u; if (Ui("info_qr_" + tag, bx, cy - bh / 2, 38 * u, bh, "QR", "qr", iconOnly: true)) { inviteOpen = true; inviteOutside = link == Enlace(true); infoOpen = false; } bx -= 6 * u; }
            bx -= 38 * u; if (Ui("info_copy_" + tag, bx, cy - bh / 2, 38 * u, bh, "Copy", "copy", iconOnly: true)) { ImGui.SetClipboardText(EnlaceCompleto(link).ToString()); Notify(L("Enlace copiado", "Link copied"), L("Quien lo tenga entra sin clave", "Whoever has it joins without a password"), Good, 3); }
            bx -= 6 * u;
            bx -= 38 * u; if (Ui("info_open_" + tag, bx, cy - bh / 2, 38 * u, bh, "Open", "ext", iconOnly: true)) SystemUtil.OpenURL(EnlaceCompleto(link).ToString());
            ry += linkH;
        }
        if (local is not null) LinkRow(L("En tu casa", "At home"), "wifi", local);
        if (pub is not null) LinkRow(EnlaceUnico ? L("En casa o por internet", "At home or over the internet") : L("Por internet", "Over the internet"), "globe", pub);
        if (links == 0) TxC(noLinks, x + pad, ry + rowH / 2, 17, false, Dim);
        // a click away from the card, or Esc, puts it away
        var mouse = ImGui.GetIO().MousePos;
        bool onCard = mouse.X >= x && mouse.X <= x + w && mouse.Y >= y && mouse.Y <= y + h;
        bool onButton = mouse.X >= infoMin.X && mouse.X <= infoMax.X && mouse.Y >= infoMin.Y && mouse.Y <= infoMax.Y;
        if (ImGui.IsKeyPressed(ImGuiKey.Escape, false) || ImGui.IsMouseClicked(ImGuiMouseButton.Left) && !onCard && !onButton) infoOpen = false;
    }

    // The "show UI" button while the interface is hidden: semi-transparent, draggable, a click brings the UI back.
    void FloatingShow(Vector2 size)
    {
        float d = 54 * u;
        if (floatPos.X < 0) floatPos = new Vector2(size.X - d - 24 * u, 22 * u);
        floatPos = Vector2.Clamp(floatPos, Vector2.Zero, Vector2.Max(Vector2.Zero, size - new Vector2(d)));
        ImGui.SetCursorScreenPos(floatPos);
        ImGui.InvisibleButton("##showui", new Vector2(d));
        bool hot = ImGui.IsItemHovered(), active = ImGui.IsItemActive();
        if (ImGui.IsItemActivated()) { floatStart = ImGui.GetIO().MousePos; floatMoved = false; }
        if (active)
        {
            if ((ImGui.GetIO().MousePos - floatStart).Length() > 6 * u) floatMoved = true;
            if (floatMoved) floatPos += ImGui.GetIO().MouseDelta;
        }
        bool clicked = ImGui.IsItemDeactivated() && !floatMoved && hot;
        float a = hot || active ? .92f : .42f;
        var c = floatPos + new Vector2(d / 2);
        draw.AddCircleFilled(c, d / 2, Hex(0x100E15, a * .9f), 36);
        draw.AddCircle(c, d / 2, Hex(0xD0FF00, a), 36, 2.2f * u);
        EnVentana();
        Ico("ojo", c.X / u - 13, c.Y / u - 13, 26, Hex(0xFFFFFF, Math.Min(1, a + .1f)));
        if (hot && !active) { string tip = L("Mostrar todo (H). Arrástralo para moverlo.", "Show everything (H). Drag to move it."); float tw = Tw(tip, 15); Tx(tip, Math.Clamp(floatPos.X + d / 2 - tw / 2, 6, size.X - tw - 6), floatPos.Y + d + 6 * u, 15, false, Soft); }
        if (clicked) hideText = false;
    }
}
