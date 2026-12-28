// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#pragma once
#include "Viewers.h"
#include <netinet/in.h>

// A guest that plays in a browser, straight from the console: no computer in between. Directo.c gets its letter and answers it, like the
// apps' guests; this is what comes after, over WebRTC (net/WebRtc.h). The page is Source/Rendezvous/Web, and what it says on its two
// channels is the same it says to a computer (Source/Desktop/Bridge/BrowserRtcPeer.cs).
//
// It uses less than an app's guest: only its viewer's own thread, which sends the picture and also reads the buttons.

// What a browser's letter says about it.
typedef struct
{
    u8 huella[32];     // its certificate's
    u8 ptV, ptA, tiempo; // its numbers for H.264, for Opus and for the time of sending (0 = it does not read it)
} OfertaWeb;

// ---- opening (Directo.c, on the viewer's thread) ----
// Gets this place ready to talk through `s`, which it owns from then on. False: no memory for it, and `s` is closed.
bool DirectoWeb_Abre(Viewer *v, int s);
void DirectoWeb_Espera(int slot, const OfertaWeb *oferta); // again when the page tries again
// What the page needs to know, to be added to the letter: ,"u":user,"p":password,"f":fingerprint
#define WEB_DATOS_MAX 136
void DirectoWeb_Datos(int slot, char texto[WEB_DATOS_MAX]);
void DirectoWeb_Toca(int slot, u32 ip, u16 puerto); // opens this side's router for that address (network order, host order)
bool DirectoWeb_Paso(int slot);                     // attends what arrived. True: the guest is in
bool DirectoWeb_Llamo(int slot);                    // something of it arrived already

// ---- the session ----
void DirectoWeb_Sesion(Viewer *v, int socket); // until it ends
struct sockaddr_in DirectoWeb_Lejos(int slot);
bool DirectoWeb_EnCasa(int slot);
void DirectoWeb_Cierra(int slot);
