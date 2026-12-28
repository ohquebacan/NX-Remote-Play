// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
// The public networks where both sides find each other, and the STUN servers that tell each its own address. Shared, identical copy:
// Source/Host/source/net/network_list.h and Source/Nro/source/HostProtocol/network_list.h. The desktop app (Directo/ListaRedes.cs)
// and the page (Web/directo.js) read the same file by the same rules.
//
// Nobody promises that those networks stay, so the list can change without a new version: redes.txt is published next to the page, the
// apps download it and keep it, and the Switch app leaves it on the SD card for the host module, which has no HTTPS. One entry per line:
//
//     OQB-REDES 1
//     mqtt broker.example.com 1883 8084 /mqtt      server, plain port (the console's; 0 = it cannot use this one), secure port, path
//     nostr relay.example.com 443 /                server, secure port, path (the apps only)
//     stun stun.example.com 3478                   server, port
//     fuera broker.old.com                         no longer use this server, although this version knows it
//     fin
//
// The file's entries go first, in its order; the ones built in here stay behind them as a reserve. Lines of an unknown kind and
// everything after a '#' are ignored. A file without its first and last line (cut short), or that leaves nobody to call, is not used.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define REDES_PATH "/config/nxremoteplay/networks.txt" // on the SD card
#define REDES_FILE_MAX 4096
#define REDES_PER_KIND 8

typedef struct
{
    char servidor[64], ruta[32];
    uint16_t puerto; // MQTT: the plain one. STUN: its port.
    uint16_t seguro; // over TLS
} RedPublica;
typedef struct
{
    RedPublica mqtt[REDES_PER_KIND], nostr[REDES_PER_KIND], stun[REDES_PER_KIND];
    int mqtts, nostrs, stuns;
} ListaRedes;

static const char REDES_BUILT_IN[] = "OQB-REDES 1\n"
                                     "mqtt broker.emqx.io 1883 8084 /mqtt\n"
                                     "mqtt broker.hivemq.com 1883 8884 /mqtt\n"
                                     "mqtt test.mosquitto.org 1883 8081 /mqtt\n"
                                     "nostr nos.lol 443 /\n"
                                     "nostr relay.primal.net 443 /\n"
                                     "nostr offchain.pub 443 /\n"
                                     "nostr nostr.mom 443 /\n"
                                     "nostr relay.damus.io 443 /\n"
                                     "stun stun.cloudflare.com 3478\n"
                                     "stun stun.l.google.com 19302\n"
                                     "stun stun.nextcloud.com 3478\n"
                                     "stun stun.sipgate.net 3478\n"
                                     "fin\n";

typedef struct
{
    const char *p;
    size_t n;
} RedesWord;

// Takes the next line out of the text and splits it. Returns how many words it has (0 = an empty one), or -1 at the end.
static inline int Redes_Line(const char *text, size_t size, size_t *at, RedesWord w[6])
{
    int n = 0;
    bool comment = false, inside = false;
    if (*at >= size)
        return -1;
    for (; *at < size && text[*at] != '\n'; ++*at)
    {
        const char c = text[*at];
        comment |= c == '#';
        if (comment || c == ' ' || c == '\t' || c == '\r')
        {
            inside = false;
            continue;
        }
        if (!inside && n < 6)
            w[n++] = (RedesWord){text + *at, 0};
        else if (!inside)
            comment = true; // more words than any kind has
        inside = !comment;
        if (inside)
            w[n - 1].n++;
    }
    ++*at;
    return n;
}
static inline bool Redes_Is(RedesWord w, const char *s)
{
    return w.n == strlen(s) && memcmp(w.p, s, w.n) == 0;
}
static inline bool Redes_Copy(RedesWord w, char *to, size_t size, bool path)
{
    if (!w.n || w.n >= size || (path && w.p[0] != '/'))
        return false;
    for (size_t i = 0; i < w.n; i++)
    {
        const char c = w.p[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' ||
              (path && ((c >= 'A' && c <= 'Z') || c == '/' || c == '_'))))
            return false;
    }
    memcpy(to, w.p, w.n);
    to[w.n] = 0;
    return true;
}
static inline bool Redes_Port(RedesWord w, uint16_t *port, bool none)
{
    uint32_t v = 0;
    if (!w.n || w.n > 5)
        return false;
    for (size_t i = 0; i < w.n; i++)
    {
        if (w.p[i] < '0' || w.p[i] > '9')
            return false;
        v = v * 10 + (uint32_t)(w.p[i] - '0');
    }
    *port = (uint16_t)v;
    return v < 65536 && (v || none);
}
static inline bool Redes_Whole(const char *text, size_t size)
{
    size_t at = 0;
    RedesWord w[6];
    bool first = true, last = false;
    for (int n; (n = Redes_Line(text, size, &at, w)) >= 0;)
    {
        if (!n)
            continue;
        if (first && !(n == 2 && Redes_Is(w[0], "OQB-REDES") && Redes_Is(w[1], "1")))
            return false;
        first = false;
        last = n == 1 && Redes_Is(w[0], "fin");
    }
    return last;
}
static inline bool Redes_Out(const char *text, size_t size, const char *server)
{
    size_t at = 0;
    RedesWord w[6];
    for (int n; (n = Redes_Line(text, size, &at, w)) >= 0;)
        if (n == 2 && Redes_Is(w[0], "fuera") && Redes_Is(w[1], server))
            return true;
    return false;
}
// out: a text whose "fuera" lines leave servers out of this one.
static inline void Redes_Add(ListaRedes *l, const char *text, size_t size, const char *out, size_t outSize)
{
    size_t at = 0;
    RedesWord w[6];
    for (int n; (n = Redes_Line(text, size, &at, w)) >= 0;)
    {
        RedPublica r;
        memset(&r, 0, sizeof(r));
        RedPublica *list;
        int *count;
        if (n == 5 && Redes_Is(w[0], "mqtt") && Redes_Port(w[2], &r.puerto, true) && Redes_Port(w[3], &r.seguro, false) &&
            Redes_Copy(w[4], r.ruta, sizeof(r.ruta), true))
            list = l->mqtt, count = &l->mqtts;
        else if (n == 4 && Redes_Is(w[0], "nostr") && Redes_Port(w[2], &r.seguro, false) && Redes_Copy(w[3], r.ruta, sizeof(r.ruta), true))
            list = l->nostr, count = &l->nostrs;
        else if (n == 3 && Redes_Is(w[0], "stun") && Redes_Port(w[2], &r.puerto, false))
            list = l->stun, count = &l->stuns;
        else
            continue;
        if (!Redes_Copy(w[1], r.servidor, sizeof(r.servidor), false) || Redes_Out(out, outSize, r.servidor))
            continue;
        bool known = *count >= REDES_PER_KIND;
        for (int i = 0; i < *count && !known; i++)
            known = !strcmp(list[i].servidor, r.servidor) && list[i].puerto == r.puerto && list[i].seguro == r.seguro;
        if (!known)
            list[(*count)++] = r;
    }
}
// Fills the list from the file's text (NULL or 0 = there is none). False: that text was not used, only what is built in.
static inline bool Redes_Read(ListaRedes *l, const char *text, size_t size)
{
    bool used = false;
    memset(l, 0, sizeof(*l));
    if (text && size && size <= REDES_FILE_MAX && Redes_Whole(text, size))
    {
        Redes_Add(l, text, size, text, size);
        Redes_Add(l, REDES_BUILT_IN, sizeof(REDES_BUILT_IN) - 1, text, size);
        // The console can only call MQTT networks through their plain port.
        for (int i = 0; i < l->mqtts; i++)
            used |= l->mqtt[i].puerto != 0;
        used &= l->stuns > 0;
    }
    if (!used)
    {
        memset(l, 0, sizeof(*l));
        Redes_Add(l, REDES_BUILT_IN, sizeof(REDES_BUILT_IN) - 1, "", 0);
    }
    return used;
}
