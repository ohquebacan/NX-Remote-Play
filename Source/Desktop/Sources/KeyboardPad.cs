// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using System;
using System.Runtime.InteropServices;
using static SDL2.SDL;

namespace NxRemotePlay.Client.Sources;

// The computer's keyboard as the player's controller, for whoever has none. Keys are places on the keyboard (scancodes), so the
// layout is the same on a Spanish and an English one.
internal static class KeyboardPad
{
    internal readonly record struct State(ulong Keys, short Lx, short Ly, short Rx, short Ry, bool Home);

    // Bit of each Switch button, as in PunchController.
    static readonly (SDL_Scancode Key, int Bit)[] Buttons =
    {
        (SDL_Scancode.SDL_SCANCODE_SPACE, 0), (SDL_Scancode.SDL_SCANCODE_L, 0),   // A; L, K, I, J sit like A, B, X, Y on the console
        (SDL_Scancode.SDL_SCANCODE_K, 1), (SDL_Scancode.SDL_SCANCODE_I, 2), (SDL_Scancode.SDL_SCANCODE_J, 3),
        (SDL_Scancode.SDL_SCANCODE_C, 4), (SDL_Scancode.SDL_SCANCODE_V, 5),       // stick clicks
        (SDL_Scancode.SDL_SCANCODE_Q, 6), (SDL_Scancode.SDL_SCANCODE_E, 7),       // L, R
        (SDL_Scancode.SDL_SCANCODE_U, 8), (SDL_Scancode.SDL_SCANCODE_O, 9),       // ZL, ZR
        (SDL_Scancode.SDL_SCANCODE_RETURN, 10), (SDL_Scancode.SDL_SCANCODE_KP_ENTER, 10), (SDL_Scancode.SDL_SCANCODE_BACKSPACE, 11),
        (SDL_Scancode.SDL_SCANCODE_LEFT, 12), (SDL_Scancode.SDL_SCANCODE_UP, 13), (SDL_Scancode.SDL_SCANCODE_RIGHT, 14), (SDL_Scancode.SDL_SCANCODE_DOWN, 15),
    };

    internal static State Read(Func<SDL_Scancode, bool> down)
    {
        // A shortcut of the app or of the system is not for the game.
        if (down(SDL_Scancode.SDL_SCANCODE_LCTRL) || down(SDL_Scancode.SDL_SCANCODE_RCTRL) || down(SDL_Scancode.SDL_SCANCODE_LGUI) || down(SDL_Scancode.SDL_SCANCODE_RGUI) || down(SDL_Scancode.SDL_SCANCODE_LALT))
            return default;
        ulong keys = 0;
        foreach (var (key, bit) in Buttons) if (down(key)) keys |= 1UL << bit;
        (short, short) Stick(SDL_Scancode up, SDL_Scancode left, SDL_Scancode bottom, SDL_Scancode right)
        {
            int x = (down(right) ? 1 : 0) - (down(left) ? 1 : 0), y = (down(up) ? 1 : 0) - (down(bottom) ? 1 : 0);
            int reach = x != 0 && y != 0 ? 23170 : short.MaxValue;   // a real stick moves inside a circle
            return ((short)(x * reach), (short)(y * reach));
        }
        var (lx, ly) = Stick(SDL_Scancode.SDL_SCANCODE_W, SDL_Scancode.SDL_SCANCODE_A, SDL_Scancode.SDL_SCANCODE_S, SDL_Scancode.SDL_SCANCODE_D);
        var (rx, ry) = Stick(SDL_Scancode.SDL_SCANCODE_T, SDL_Scancode.SDL_SCANCODE_F, SDL_Scancode.SDL_SCANCODE_G, SDL_Scancode.SDL_SCANCODE_H);
        return new(keys, lx, ly, rx, ry, down(SDL_Scancode.SDL_SCANCODE_0));
    }

    // What is held right now. Nothing while another window has the keyboard.
    internal static State Read()
    {
        if (SDL_GetKeyboardFocus() == IntPtr.Zero) return default;
        IntPtr state = SDL_GetKeyboardState(out int count);
        return Read(key => (int)key < count && Marshal.ReadByte(state, (int)key) != 0);
    }
}
