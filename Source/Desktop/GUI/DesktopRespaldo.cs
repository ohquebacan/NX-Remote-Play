// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Contains code of NX Remote Play, by ElectroTamp and the projects it credits (see README.md).
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using ImGuiNET;
using System;
using System.Collections.Generic;
using static NxRemotePlay.Client.Core.Idioma;

namespace NxRemotePlay.Client.GUI;

// A Switch joined to some computers by a USB-C to USB-C cable drops off the port every few seconds: the two USB-C power chips let go of
// each other, and no program can keep them together. After three short sessions in a row the app stops going back to the cable and joins
// the same Switch over the network, with the ID and password that Switch gave over USB.
internal sealed partial class DesktopView
{
    internal const int CortesParaWifi = 3;
    internal const double CorteCorto = 20, CortesVentana = 60;
    readonly List<double> usbCortes = new();
    (string Id, string Password) usbSala;   // the code of the Switch last opened over USB
    double usbDesde, wifiEn;                // when that session began; when to join over the network (0: not waiting to)
    int wifiIntentos;
    bool usbInestable;                      // the cable is left alone until Conectar por USB is chosen again

    // True when this cut is one too many: `cortes` keeps the recent ones.
    internal static bool DemasiadosCortes(List<double> cortes, double desde, double ahora)
    {
        if (ahora - desde > CorteCorto) { cortes.Clear(); return false; }   // it held for a while: not this problem
        cortes.RemoveAll(t => ahora - t > CortesVentana);
        cortes.Add(ahora);
        return cortes.Count >= CortesParaWifi;
    }
    // A USB session has just ended by itself. True when the app moves to the network.
    bool CorteUsb()
    {
        double now = ImGui.GetTime();
        if (!DemasiadosCortes(usbCortes, usbDesde, now) || usbSala.Id.Length != 5 || usbSala.Password.Length != 5) return false;
        usbCortes.Clear();
        usbInestable = true; usbManual = false;
        // the Switch needs a moment to end its side of the USB session
        wifiEn = now + 3; wifiIntentos = 0;
        page = Page.Home; error = "";
        Notify(L("El cable se corta a cada rato", "The cable keeps cutting out"), L("Seguimos por Wi-Fi", "Carrying on over Wi-Fi"), Warn, 8, group: "usb");
        return true;
    }
    void PollRespaldo()
    {
        if (wifiEn <= 0 || ImGui.GetTime() < wifiEn) return;
        wifiEn = 0;
        if (player is not null || connecting is not null) return;
        wifiIntentos++;
        (id, password) = usbSala;
        Join();
    }
    // The join above failed: tried once more, then left to the person.
    bool ReintentaWifi()
    {
        if (wifiIntentos is 0 or > 1) { wifiIntentos = 0; return false; }
        wifiEn = ImGui.GetTime() + 4;
        return true;
    }
    void OlvidaRespaldo() { wifiEn = 0; wifiIntentos = 0; }
}
