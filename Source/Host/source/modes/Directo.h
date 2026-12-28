// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#pragma once
#include "Viewers.h"
#include <netinet/in.h>

// Lets in guests from the internet with the code alone, without any server of ours. The other half is in the apps (Source/Desktop/Directo
// and Source/Nro/source/Network/Directo.cpp); every number and text here must match theirs.
//
//  - The mailbox: a name and a key derived from the code. The guest leaves a sealed letter there with its addresses, the console answers
//    with its own. Public MQTT networks carry the letters; they see neither the code nor the addresses.
//  - The tunnel: both sides then write to each other's addresses at the same time, which opens each router from the inside. It is
//    encrypted, and carries the UDP video as datagrams and the session's connection as a reliable stream.
//
// A guest in a browser (Source/Rendezvous/Web/directo.js) leaves its letter in the same mailbox, but what follows is WebRTC, which is
// what browsers speak: DirectoWeb.c.
//
// Nothing here has a thread of its own: the system's threads are nearly used up. The mailbox runs on the room's thread (PunchWake.c) and
// a tunnel on its viewer's two (Viewers.c).

// ---- the mailbox (only the room's thread) ----
// Once, before the first step: where the list of networks is kept (net/network_list.h).
void Directo_Prepara(FsFileSystem *sd);
// One step, to be called about every 100 ms. An empty code closes it.
void Directo_Buzon(const char *id, const char *password);
// At least one network is holding the mailbox: a guest anywhere can find this console.
bool Directo_Abierto(void);

// ---- a guest (only its viewer's thread) ----
// Answers the letter this place was reserved for and opens the tunnel. Returns the connection, or SOCKET_INVALID.
int Directo_Entra(Viewer *v);
// The session of this place is over, or never started.
void Directo_Olvida(Viewer *v);

// ---- its connection: a number that net/sockets.c and UdpmVideo.c recognise. Same results and g_bsdErrno as the bsd calls. ----
#define DIRECTO_BASE 0x4000
static inline bool Directo_Es(int socket)
{
    return socket >= DIRECTO_BASE;
}
// A browser's: it has no stream nor datagrams, only DirectoWeb_Sesion may use it.
#define DIRECTO_WEB (DIRECTO_BASE + VIEWER_MAX)
static inline bool Directo_EsWeb(int socket)
{
    return socket >= DIRECTO_WEB;
}
ssize_t Directo_Envia(int socket, const void *datos, size_t n);
ssize_t Directo_Recibe(int socket, void *datos, size_t n);
int Directo_Espera(int socket, int pide, int ms); // like poll with one socket: what is ready, 0 = nothing in that time
void Directo_Cierra(int socket);
struct sockaddr_in Directo_Lejos(int socket);
bool Directo_EnCasa(int socket); // both are on the same network
// Datagrams: they may get lost, like UDP.
ssize_t Directo_EnviaSuelto(int socket, const void *datos, size_t n);
ssize_t Directo_RecibeSuelto(int socket, void *datos, size_t n);
