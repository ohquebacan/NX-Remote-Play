// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#include "Directo.h"
#include "DirectoWeb.h"
#include "modes.h"
#include "PunchProbe.h"
#include "../net/Cifra.h"
#include "../net/network_list.h"
#include "../net/sockets.h"
#include "../third_party/nanoprintf.h"

#include <math.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <mbedtls/base64.h>
#include <mbedtls/ecdh.h>
#include <mbedtls/ecp.h>
#include <switch/crypto/hmac.h>

#define NX_EAGAIN 11
#define NX_ECONNRESET 104

static u64 AhoraUs(void)
{
    return armTicksToNs(svcGetSystemTick()) / 1000;
}
static void Hex(const u8 *p, size_t n, char *a)
{
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++)
        a[i * 2] = d[p[i] >> 4], a[i * 2 + 1] = d[p[i] & 15];
    a[n * 2] = 0;
}
static u32 Saca32(const u8 *p)
{
    u32 v;
    memcpy(&v, p, 4);
    return v;
}

// ================================================================ letters
#define ENTRADAS 8
#define NUMERO 24 // hex digits that identify one attempt of one side
#define CARTA_MAX 1400

typedef enum
{
    Via_Casa,
    Via_Publica,
    Via_Otra
} Via;
typedef struct
{
    u32 ip;     // network order
    u16 puerto; // host order
    u8 via;
} Entrada;
typedef struct
{
    char tipo[12], yo[NUMERO + 1];
    u32 hora;
    bool cambia; // its internet uses a different port for every destination
    u8 publica[65];
    // A browser's letter has these instead of the key.
    bool esWeb;
    OfertaWeb web;
    char deja[NUMERO + 1]; // an earlier attempt of the same page, which this one replaces
    int entradas;
    Entrada entrada[ENTRADAS];
} Carta;

static const u8 SpkiP256[26] = {0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01,
                                0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00};

// Just enough JSON for a letter: it comes from someone with the code, but nothing in it is trusted.
typedef struct
{
    const char *p, *fin;
} Texto;
static char Mira(Texto *t)
{
    while (t->p < t->fin && (*t->p == ' ' || *t->p == '\t' || *t->p == '\n' || *t->p == '\r'))
        t->p++;
    return t->p < t->fin ? *t->p : 0;
}
static bool Come(Texto *t, char c)
{
    if (Mira(t) != c)
        return false;
    t->p++;
    return true;
}
// A string into `a` (cut to its size; NULL = only skip it).
static bool Cadena(Texto *t, char *a, size_t max)
{
    size_t n = 0;
    if (!Come(t, '"'))
        return false;
    while (t->p < t->fin && *t->p != '"')
    {
        u32 c = (u8)*t->p++;
        if (c == '\\')
        {
            if (t->p >= t->fin)
                return false;
            c = (u8)*t->p++;
            if (c == 'u')
            {
                if (t->fin - t->p < 4)
                    return false;
                c = 0;
                for (int i = 0; i < 4; i++)
                {
                    const char h = *t->p++;
                    const int d = h >= '0' && h <= '9' ? h - '0' : (h | 32) >= 'a' && (h | 32) <= 'f' ? (h | 32) - 'a' + 10 : -1;
                    if (d < 0)
                        return false;
                    c = c << 4 | (u32)d;
                }
                if (c > 126)
                    c = '?'; // every text of a letter is plain ASCII
            }
        }
        if (a && n + 1 < max)
            a[n++] = (char)c;
    }
    if (a)
        a[n] = 0;
    return Come(t, '"');
}
static bool Numero(Texto *t, u32 *v)
{
    u64 n = 0;
    const char *desde = (Mira(t), t->p);
    while (t->p < t->fin && *t->p >= '0' && *t->p <= '9' && n < 0xFFFFFFFFull)
        n = n * 10 + (u64)(*t->p++ - '0');
    *v = (u32)n;
    return t->p > desde && n <= 0xFFFFFFFFull;
}
// Any value, whatever it holds.
static bool Salta(Texto *t)
{
    int hondo = 0;
    do
    {
        const char c = Mira(t);
        if (!c)
            return false;
        if (c == '"')
        {
            if (!Cadena(t, NULL, 0))
                return false;
        }
        else
        {
            hondo += c == '[' || c == '{';
            hondo -= c == ']' || c == '}';
            if (hondo < 0)
                return false;
            t->p++;
            if (!hondo && c != ']' && c != '}') // a number or a word
                while (t->p < t->fin && *t->p != ',' && *t->p != '}' && *t->p != ']')
                    t->p++;
        }
    } while (hondo);
    return true;
}
static bool LeeEntradas(Texto *t, Carta *c)
{
    if (!Come(t, '['))
        return false;
    while (Mira(t) == '[')
    {
        char via[12], ip[48];
        u32 puerto;
        if (!Come(t, '[') || !Cadena(t, via, sizeof(via)) || !Come(t, ',') || !Cadena(t, ip, sizeof(ip)) || !Come(t, ',') || !Numero(t, &puerto) ||
            !Come(t, ']'))
            return false;
        const u32 dir = inet_addr(ip), primero = ntohl(dir) >> 24; // an IPv6 address is of no use here, and gives INADDR_NONE
        if (c->entradas < ENTRADAS && dir != INADDR_NONE && puerto && puerto < 65536 && primero && primero != 127 && primero < 224)
            c->entrada[c->entradas++] = (Entrada){dir, (u16)puerto, !strcmp(via, "casa") ? Via_Casa : !strcmp(via, "publica") ? Via_Publica : Via_Otra};
        if (!Come(t, ','))
            break;
    }
    return Come(t, ']');
}
static bool LeeHuella(const char *a, u8 d[32])
{
    if (strlen(a) != 64)
        return false;
    for (int i = 0; i < 64; i++)
    {
        const int v = a[i] >= '0' && a[i] <= '9' ? a[i] - '0' : a[i] >= 'a' && a[i] <= 'f' ? a[i] - 'a' + 10 : -1;
        if (v < 0)
            return false;
        d[i / 2] = (u8)(i & 1 ? d[i / 2] | v : v << 4);
    }
    return true;
}
static bool LeeCarta(const char *texto, size_t n, Carta *c)
{
    Texto t = {texto, texto + n};
    char pub[200] = "", huella[72] = "";
    u32 version = 0, video = 0, sonido = 0, tiempo = 0;
    memset(c, 0, sizeof(*c));
    if (!Come(&t, '{'))
        return false;
    do
    {
        char k[8];
        if (!Cadena(&t, k, sizeof(k)) || !Come(&t, ':'))
            return false;
        bool bien;
        if (!strcmp(k, "v"))
            bien = Numero(&t, &version);
        else if (!strcmp(k, "t"))
            bien = Cadena(&t, c->tipo, sizeof(c->tipo));
        else if (!strcmp(k, "yo"))
            bien = Cadena(&t, c->yo, sizeof(c->yo));
        else if (!strcmp(k, "hora"))
            bien = Numero(&t, &c->hora);
        else if (!strcmp(k, "pub"))
            bien = Cadena(&t, pub, sizeof(pub));
        else if (!strcmp(k, "dir"))
            bien = LeeEntradas(&t, c);
        else if (!strcmp(k, "para"))
            bien = Cadena(&t, c->deja, sizeof(c->deja));
        else if (!strcmp(k, "huella"))
            bien = Cadena(&t, huella, sizeof(huella));
        else if (!strcmp(k, "video"))
            bien = Numero(&t, &video);
        else if (!strcmp(k, "sonido"))
            bien = Numero(&t, &sonido);
        else if (!strcmp(k, "tiempo"))
            bien = Numero(&t, &tiempo);
        else
        {
            if (!strcmp(k, "cambia"))
                c->cambia = Mira(&t) == 't';
            bien = Salta(&t);
        }
        if (!bien)
            return false;
    } while (Come(&t, ','));
    u8 spki[160];
    size_t largo = 0;
    if (!strcmp(c->tipo, "webtoca"))
    {
        c->esWeb = true;
        c->web.ptV = (u8)video, c->web.ptA = (u8)sonido, c->web.tiempo = (u8)tiempo;
        return version == 1 && strlen(c->yo) == NUMERO && LeeHuella(huella, c->web.huella) && video - 1 < 127 && sonido - 1 < 127 && tiempo < 15;
    }
    if (version != 1 || strlen(c->yo) != NUMERO || mbedtls_base64_decode(spki, sizeof(spki), &largo, (const u8 *)pub, strlen(pub)) != 0 || largo != 91 ||
        memcmp(spki, SpkiP256, 26) != 0)
        return false;
    memcpy(c->publica, spki + 26, 65);
    return true;
}

typedef struct
{
    char buzon[33];
    CifraLlave llave;
    u8 clave[32];
} Codigo;

// Writes and seals an answer: [nonce 12][seal 16][text]. `publica` NULL = a letter without a key. `mas`: what else it says.
static u32 EscribeCarta(const Codigo *cod, const char *tipo, const char *yo, const char *para, u32 hora, bool cambia, const u8 *publica,
                        const char *mas, const Entrada *e, int n, u8 *salida, size_t max)
{
    char texto[640], pub[128] = "";
    if (publica)
    {
        u8 spki[91];
        size_t largo = 0;
        memcpy(spki, SpkiP256, 26);
        memcpy(spki + 26, publica, 65);
        mbedtls_base64_encode((u8 *)pub, sizeof(pub), &largo, spki, sizeof(spki));
    }
    int van = npf_snprintf(texto, sizeof(texto), "{\"v\":1,\"t\":\"%s\",\"yo\":\"%s\",\"para\":\"%s\",\"hora\":%u,\"cambia\":%s,\"pub\":\"%s\"%s,\"dir\":[", tipo, yo,
                           para, (unsigned)hora, cambia ? "true" : "false", pub, mas);
    for (int i = 0; i < n && van < (int)sizeof(texto) - 60; i++)
    {
        const u8 *ip = (const u8 *)&e[i].ip;
        van += npf_snprintf(texto + van, sizeof(texto) - van, "%s[\"%s\",\"%d.%d.%d.%d\",%d]", i ? "," : "", e[i].via == Via_Casa ? "casa" : "publica",
                            ip[0], ip[1], ip[2], ip[3], e[i].puerto);
    }
    van += npf_snprintf(texto + van, sizeof(texto) - van, "]}");
    if (28 + (size_t)van > max)
        return 0;
    randomGet(salida, 12);
    Cifra_Sella(&cod->llave, salida, cod->buzon, 32, (const u8 *)texto, van, salida + 28, salida + 12);
    return 28 + (u32)van;
}

// ================================================================ guests
// One per viewer place, from the letter until the session ends.
typedef struct
{
    Carta carta; // whose `yo` is empty when nobody is here
    Carta otra;  // the same page trying again, until its thread takes it (TomaOtra)
    u64 llego;   // when it knocked
    Codigo codigo;
    u8 respuesta[768];
    u32 largo;   // 0 = the answer is not ready yet
    u32 redes;   // the networks it knocked through and still have to carry the answer
    bool espera; // a browser's page that is not in yet
} Invitado;
static Mutex g_turno; // guards g_invitados and g_vistos
static Invitado g_invitados[VIEWER_MAX];
// Attempts that already ended: a letter that somebody recorded and sends again gets nothing.
static char g_vistos[16][NUMERO + 1];
static u32 g_vistosVan;

void Directo_Olvida(Viewer *v)
{
    Invitado *g = &g_invitados[Viewers_Slot(v)];
    mutexLock(&g_turno);
    memcpy(g_vistos[g_vistosVan++ % 16], g->carta.yo, sizeof(g_vistos[0]));
    memset(g, 0, sizeof(*g));
    mutexUnlock(&g_turno);
}

// ================================================================ the mailbox
// Plain MQTT: the letters are already sealed, and TLS would cost the module more memory than it has. The apps use the same networks and
// mailboxes through their secure port, plus a few others.
#define REDES 2 // open at the same time; the rest replace one that fails
// Only the room's thread changes it, under g_turno; the others read it under g_turno.
static ListaRedes g_lista;
static FsFileSystem *g_sd;

typedef enum
{
    Fase_Cerrada,
    Fase_Llamando,
    Fase_Saludo, // waiting for the network to accept us
    Fase_Buzon,  // waiting for the mailbox
    Fase_Lista
} Fase;
typedef struct
{
    int s, cual, fallos; // cual: its place in g_lista.mqtt, -1 = none left for it
    char nombre[64];
    u16 puerto;
    Fase fase;
    u64 cuando; // next attempt, or the end of the current one's patience
    u64 oido, latido;
    u32 hay, salta;
    u8 b[1536];
} Red;
static Red g_red[REDES] = {{.s = SOCKET_INVALID, .cual = -1}, {.s = SOCKET_INVALID, .cual = -1}};
static Codigo g_codigo;
static char g_texto[16]; // the code g_codigo belongs to
static atomic_bool g_abierto, g_sirve;

bool Directo_Abierto(void)
{
    return atomic_load(&g_abierto);
}

static void Cuelga(Red *r)
{
    SocketClose(&r->s);
    r->fase = Fase_Cerrada;
    r->hay = r->salta = 0;
}
// The next network in the list that the console can call and the other connection is not using.
static void EligeRed(Red *r)
{
    const int otra = g_red[r == &g_red[0]].cual, n = g_lista.mqtts;
    int va = r->cual;
    r->cual = -1;
    for (int i = 0; i < n && r->cual < 0; i++)
    {
        va = (va + 1) % n;
        if (va != otra && g_lista.mqtt[va].puerto)
            r->cual = va;
    }
    if (r->cual < 0)
        return;
    strcpy(r->nombre, g_lista.mqtt[r->cual].servidor);
    r->puerto = g_lista.mqtt[r->cual].puerto;
}
// The Switch app leaves the newest list on the SD card. Looked at when the room opens and when a network fails, which is when it matters.
// True: it is another one than before, and every connection without a network has been given one.
static bool LeeLista(void)
{
    static char texto[REDES_FILE_MAX];
    static ListaRedes nueva;
    FsFile f;
    u64 n = 0;
    s64 mide = 0;
    if (g_sd && R_SUCCEEDED(fsFsOpenFile(g_sd, REDES_PATH, FsOpenMode_Read, &f)))
    {
        if (R_FAILED(fsFileGetSize(&f, &mide)) || mide > REDES_FILE_MAX || R_FAILED(fsFileRead(&f, 0, texto, sizeof(texto), FsReadOption_None, &n)))
            n = 0;
        fsFileClose(&f);
    }
    const bool suya = Redes_Read(&nueva, texto, n);
    if (memcmp(&nueva, &g_lista, sizeof(nueva)) == 0)
        return false;
    mutexLock(&g_turno);
    g_lista = nueva;
    mutexUnlock(&g_turno);
    NetworkSupportLine("mailbox: %d networks known (%s)", nueva.mqtts, suya ? "list from the SD card" : n ? "the SD card's list is not usable" : "built in");
    // The places have moved: each connection looks for its own, and one whose network is no longer listed ends.
    for (int i = 0; i < REDES; i++)
    {
        Red *r = &g_red[i];
        r->cual = -1;
        for (int j = 0; j < nueva.mqtts && r->nombre[0]; j++)
            if (!strcmp(nueva.mqtt[j].servidor, r->nombre) && nueva.mqtt[j].puerto == r->puerto)
                r->cual = j;
    }
    for (int i = 0; i < REDES; i++)
        if (g_red[i].cual < 0)
        {
            Cuelga(&g_red[i]);
            g_red[i].fallos = 0;
            g_red[i].cuando = 0;
            EligeRed(&g_red[i]);
        }
    return true;
}
// Next time another network, further and further apart.
static void Falla(Red *r, const char *porque)
{
    NetworkSupportLine("mailbox: %s %s", r->nombre, porque);
    Cuelga(r);
    r->nombre[0] = 0; // with another list it starts from the first one
    if (!LeeLista())
        EligeRed(r);
    const u32 s = r->fallos < 1 ? 1 : r->fallos < 3 ? 5 : r->fallos < 6 ? 20 : 60;
    r->fallos++;
    r->cuando = AhoraUs() + s * 1000000ull;
}
static bool Escribe(Red *r, u8 tipo, const u8 *a, u32 na, const u8 *b, u32 nb)
{
    u8 p[1024];
    u32 n = na + nb, van = 0;
    if (n + 5 > sizeof(p))
        return false;
    p[van++] = tipo;
    do
    {
        const u8 d = n % 128;
        n /= 128;
        p[van++] = n ? d | 128 : d;
    } while (n);
    if (na)
        memcpy(p + van, a, na);
    if (nb)
        memcpy(p + van + na, b, nb);
    van += na + nb;
    if (bsdSend(r->s, p, van, MSG_DONTWAIT) == (ssize_t)van)
        return true;
    Falla(r, "does not take what we send");
    return false;
}
// The mailbox as MQTT writes a text: length and characters.
static u32 Tema(u8 *a)
{
    memcpy(a + 2, "oqbdirecto/", 11);
    memcpy(a + 13, g_codigo.buzon, 32);
    a[0] = 0, a[1] = 43;
    return 45;
}
static bool Publica(Red *r, const u8 *carta, u32 n)
{
    u8 tema[48];
    const u32 nt = Tema(tema);
    return Escribe(r, 0x30, tema, nt, carta, n);
}

// The console's own clock may be wrong, so a letter is also good when it is not older than the newest one seen. The answer carries the
// guest's time, which is what the guest compares with.
static bool HoraBuena(u32 hora)
{
    static u32 nueva;
    u64 ahora = 0;
    if (R_SUCCEEDED(timeInitialize()))
    {
        if (R_FAILED(timeGetCurrentTime(TimeType_UserSystemClock, &ahora)))
            ahora = 0;
        timeExit();
    }
    const s64 dif = (s64)ahora - (s64)hora;
    if ((dif > 900 || dif < -900) && hora + 900 < nueva)
        return false;
    if (hora > nueva)
        nueva = hora;
    return true;
}

static void Lleno(Red *r, const Carta *c)
{
    static u8 sellada[400];
    u8 azar[NUMERO / 2];
    char yo[NUMERO + 1];
    randomGet(azar, sizeof(azar));
    Hex(azar, sizeof(azar), yo);
    const u32 n = EscribeCarta(&g_codigo, "lleno", yo, c->yo, c->hora, false, NULL, "", NULL, 0, sellada, sizeof(sellada));
    if (n)
        Publica(r, sellada, n);
}

static void LlegaCarta(Red *r, const u8 *p, u32 n)
{
    static u8 claro[CARTA_MAX];
    static Carta c;
    const u32 bit = 1u << (r - g_red);
    if (n < 29 || n > CARTA_MAX + 28 || !Cifra_Abre(&g_codigo.llave, p, g_codigo.buzon, 32, p + 28, n - 28, claro, p + 12) ||
        !LeeCarta((const char *)claro, n - 28, &c) || !(c.esWeb || (!strcmp(c.tipo, "toca") && c.entradas)) || !HoraBuena(c.hora))
        return;
    bool conocida = false;
    mutexLock(&g_turno);
    for (int i = 0; i < VIEWER_MAX; i++)
        if (!strcmp(g_invitados[i].carta.yo, c.yo) || !strcmp(g_invitados[i].otra.yo, c.yo))
        {
            // Every repeated knock gets the same answer again: the first one may have been lost.
            g_invitados[i].redes |= bit;
            conocida = true;
        }
    for (int i = 0; i < 16; i++)
        conocida |= !strcmp(g_vistos[i], c.yo);
    // A page that could not get through with one connection comes back with many: it keeps its place.
    for (int i = 0; i < VIEWER_MAX && !conocida && c.esWeb && c.deja[0]; i++)
        if (g_invitados[i].espera && (!strcmp(g_invitados[i].carta.yo, c.deja) || !strcmp(g_invitados[i].otra.yo, c.deja)))
        {
            g_invitados[i].otra = c;
            g_invitados[i].redes = bit;
            g_invitados[i].largo = 0;
            conocida = true;
        }
    mutexUnlock(&g_turno);
    // With a computer on the cable that computer has the picture, and answers by itself.
    if (conocida || Viewers_UsbActive())
        return;
    Viewer *v = Viewers_Reserve(ViewerKind_Punch);
    if (!v)
    {
        if (Viewers_Count() >= Viewers_Max())
            Lleno(r, &c);
        return; // otherwise it is let in at its next knock
    }
    Viewers_PunchPhaseDone(v); // there is no server to wait for
    Invitado *g = &g_invitados[Viewers_Slot(v)];
    mutexLock(&g_turno);
    g->carta = c;
    g->codigo = g_codigo;
    g->llego = AhoraUs();
    g->largo = 0;
    g->redes = bit;
    g->espera = c.esWeb;
    mutexUnlock(&g_turno);
    NetworkSupportLine("mailbox: a guest knocked through %s%s; viewer slot %d", r->nombre, c.esWeb ? " with a browser" : "", Viewers_Slot(v));
    if (!PunchProbe_ServeDirect(v))
    {
        Directo_Olvida(v);
        Viewers_Release(v);
        Lleno(r, &c);
    }
}

static void Llega(Red *r, u8 tipo, const u8 *p, u32 n)
{
    if (tipo == 2 && r->fase == Fase_Saludo)
    {
        u8 pide[64] = {0, 1};
        if (n < 2 || p[1] != 0)
        {
            Falla(r, "refused the connection");
            return;
        }
        const u32 nt = Tema(pide + 2);
        pide[2 + nt] = 0;
        if (Escribe(r, 0x82, pide, 3 + nt, NULL, 0))
            r->fase = Fase_Buzon;
    }
    else if (tipo == 9 && r->fase == Fase_Buzon)
    {
        if (n < 3 || p[2] == 0x80)
        {
            Falla(r, "refused the mailbox");
            return;
        }
        r->fase = Fase_Lista;
        r->fallos = 0;
        NetworkSupportLine("mailbox: open in %s", r->nombre);
    }
    else if (tipo == 3 && n >= 2)
    {
        const u32 desde = 2 + (p[0] << 8 | p[1]);
        if (desde <= n)
            LlegaCarta(r, p + desde, n - desde);
    }
}
// Takes the complete packets out of r->b. A longer one than the buffer is not for us (a browser's letter): it is skipped as it comes.
static void Reparte(Red *r)
{
    while (r->fase != Fase_Cerrada)
    {
        u32 quita;
        if (r->salta)
        {
            quita = r->salta < r->hay ? r->salta : r->hay;
            r->salta -= quita;
            if (!quita)
                return;
        }
        else
        {
            u32 largo = 0, i = 1;
            bool entero = false;
            for (; i < r->hay && i <= 4 && !entero; i++)
            {
                largo |= (u32)(r->b[i] & 127) << 7 * (i - 1);
                entero = !(r->b[i] & 128);
            }
            if (!entero)
            {
                if (i > 4)
                    Falla(r, "sent something that is not MQTT");
                return;
            }
            quita = i + largo;
            if (quita > sizeof(r->b))
            {
                r->salta = quita;
                continue;
            }
            if (r->hay < quita)
                return;
            Llega(r, r->b[0] >> 4, r->b + i, largo);
            if (r->fase == Fase_Cerrada)
                return;
        }
        r->hay -= quita;
        memmove(r->b, r->b + quita, r->hay);
    }
}

static void PasoDe(Red *r)
{
    const u64 t = AhoraUs();
    if (r->fase == Fase_Cerrada)
    {
        if (t < r->cuando || r->cual < 0)
            return;
        const u32 ip = SocketResolveHostV4(r->nombre);
        r->s = ip == INADDR_NONE ? SOCKET_INVALID : SocketTcpStart(ip, r->puerto);
        if (r->s == SOCKET_INVALID)
        {
            Falla(r, ip == INADDR_NONE ? "has no address: no internet?" : "could not be called");
            return;
        }
        r->fase = Fase_Llamando;
        r->cuando = AhoraUs() + 10000000;
        return;
    }
    if (r->fase == Fase_Llamando)
    {
        const int va = SocketTcpStarted(r->s);
        if (va < 0)
            Falla(r, "did not take the call");
        if (va > 0)
        {
            u8 azar[10], saluda[40] = {0, 4, 'M', 'Q', 'T', 'T', 4, 2, 0, 60, 0, 21, 'o'};
            char quien[21];
            randomGet(azar, sizeof(azar));
            Hex(azar, sizeof(azar), quien);
            memcpy(saluda + 13, quien, 20);
            r->oido = r->latido = t;
            if (Escribe(r, 0x10, saluda, 33, NULL, 0))
                r->fase = Fase_Saludo;
        }
    }
    else
        for (int i = 0; i < 4 && r->fase != Fase_Cerrada; i++)
        {
            const ssize_t n = bsdRecv(r->s, r->b + r->hay, sizeof(r->b) - r->hay, MSG_DONTWAIT);
            if (n < 0 && g_bsdErrno == NX_EAGAIN)
                break;
            if (n <= 0)
            {
                Falla(r, "ended the connection");
                return;
            }
            r->oido = t;
            r->hay += (u32)n;
            Reparte(r);
        }
    if (r->fase == Fase_Cerrada)
        return;
    if (r->fase != Fase_Lista)
    {
        if (t > r->cuando)
            Falla(r, "did not answer");
        return;
    }
    if (t - r->latido > 20000000)
    {
        r->latido = t;
        if (!Escribe(r, 0xC0, NULL, 0, NULL, 0))
            return;
    }
    if (t - r->oido > 35000000) // two pings without an answer
        Falla(r, "went silent");
}

void Directo_Prepara(FsFileSystem *sd)
{
    g_sd = sd;
}

void Directo_Buzon(const char *id, const char *password)
{
    static u64 ultimo;
    char texto[16];
    npf_snprintf(texto, sizeof(texto), "%s%s", id, password);
    const u64 t = AhoraUs();
    const bool durmio = ultimo && t - ultimo > 5000000; // the console slept: those connections are gone, though nothing says so
    if (strcmp(texto, g_texto) != 0 || durmio)
    {
        for (int i = 0; i < REDES; i++)
        {
            Cuelga(&g_red[i]);
            g_red[i].cuando = 0;
            g_red[i].fallos = 0;
        }
        atomic_store(&g_abierto, false);
        if (texto[0])
            LeeLista();
    }
    if (strcmp(texto, g_texto) != 0)
    {
        atomic_store(&g_sirve, false);
        strcpy(g_texto, texto);
        if (texto[0])
        {
            u8 k[64];
            for (char *c = texto; *c; c++)
                if (*c >= 'a' && *c <= 'z')
                    *c -= 32;
            Cifra_Deriva(texto, "OQB Remote Play directo 1", 600000, k); // slow on purpose: a network cannot try codes against the name
            Hex(k, 16, g_codigo.buzon);
            memcpy(g_codigo.clave, k + 32, 32);
            Cifra_Prepara(&g_codigo.llave, k + 32);
            memset(k, 0, sizeof(k));
            atomic_store(&g_sirve, true);
            NetworkSupportLine("mailbox: key ready in %u ms", (unsigned)((AhoraUs() - t) / 1000));
        }
        else
            memset(&g_codigo, 0, sizeof(g_codigo));
    }
    if (texto[0])
    {
        bool abierta = false;
        for (int i = 0; i < REDES; i++)
            PasoDe(&g_red[i]);
        for (int i = 0; i < REDES; i++)
        {
            Red *r = &g_red[i];
            for (int g = 0; g < VIEWER_MAX && r->fase == Fase_Lista; g++)
            {
                static u8 carta[sizeof(g_invitados[0].respuesta)];
                u32 n = 0;
                mutexLock(&g_turno);
                if (g_invitados[g].largo && (g_invitados[g].redes & 1u << i))
                {
                    n = g_invitados[g].largo;
                    memcpy(carta, g_invitados[g].respuesta, n);
                    g_invitados[g].redes &= ~(1u << i);
                }
                mutexUnlock(&g_turno);
                if (n)
                    Publica(r, carta, n);
            }
            abierta |= r->fase == Fase_Lista;
        }
        atomic_store(&g_abierto, abierta);
    }
    ultimo = AhoraUs();
}

// ================================================================ the tunnel
enum
{
    Toca = 1,
    Responde,
    Elige,
    Datos,
    Tramo,
    Recibido,
    Cierra,
    Latido
};
#define TROZO 1150
#define VENTANA_RECIBE 32  // the guest sends little: the handshake and its controls
#define VENTANA_MANDA 96   // pictures for viewers without UDP video
#define POR_GRUPO 16
#define REPETICIONES 4096
#define SUELTOS 64         // the guest's datagrams are short reports
#define SUELTO_MAX 64
#define PUERTAS 128        // 99 of 100 match in time; the apps open 256, but the console's sockets are for everybody
#define TIROS 20

typedef struct
{
    u16 n;
    u8 veces;
    bool viva;
    u64 enviada;
} Pieza;
typedef struct
{
    Mutex m; // guards everything that is not said to be read without it
    int s, puerta[PUERTAS], puertas;
    CifraLlave manda, recibe; // written before the tunnel opens, only read afterwards
    atomic_ullong cuenta;
    u64 mayor, vistos[REPETICIONES / 64];
    Entrada suyas[ENTRADAS];
    int nSuyas;
    bool cambia, abierto, elegido, respondio;
    atomic_bool cerrado;
    int por;
    atomic_ullong camino; // ip << 32 | port, both in network order
    struct sockaddr_in primero;
    Via via;
    u64 oido, cuidado, latido;

    // the reliable stream, towards the guest
    Pieza pieza[VENTANA_MANDA];
    u8 *grupo[VENTANA_MANDA / POR_GRUPO]; // the pieces' bytes, asked for as they are needed
    u32 base, sigue, vuelan;
    float ventana, umbral, srtt, varia, minimo;
    u32 suVentana, llegaron, perdidas;
    u64 recorte, cuentaDesde;

    // and from it: a piece stays in its box until it is read
    u16 caja[VENTANA_RECIBE]; // its length; 0 = empty
    u8 cajaDatos[VENTANA_RECIBE][TROZO];
    u32 lee, recibeHasta, leido;

    u8 suelto[SUELTOS][SUELTO_MAX], sueltoN[SUELTOS];
    u32 sueltoLee, sueltoPon;
} Tunel;
static Tunel *g_tuneles[VIEWER_MAX];

static Tunel *De(int socket)
{
    const int i = socket - DIRECTO_BASE;
    return i >= 0 && i < VIEWER_MAX ? g_tuneles[i] : NULL;
}
static struct sockaddr_in Dir(u32 ip, u16 puertoRed)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = ip;
    a.sin_port = puertoRed;
    return a;
}
static u64 Junta(const struct sockaddr_in *a)
{
    return (u64)a->sin_addr.s_addr << 32 | a->sin_port;
}
static struct sockaddr_in Camino(Tunel *t)
{
    const u64 c = atomic_load(&t->camino);
    return Dir((u32)(c >> 32), (u16)c);
}

// Wire format: 8-byte counter, sealed [type][body], 16-byte seal. Needs no turn: the counter is atomic and the key is only read.
static ssize_t Manda(Tunel *t, int por, struct sockaddr_in hacia, u8 tipo, const void *cuerpo, size_t n)
{
    u8 p[1536], nonce[12] = {0};
    if (n + 25 > sizeof(p))
        return -1;
    const u64 c = atomic_fetch_add(&t->cuenta, 1) + 1;
    memcpy(p, &c, 8);
    memcpy(nonce + 4, p, 8);
    p[8] = tipo;
    if (n)
        memcpy(p + 9, cuerpo, n);
    Cifra_Sella(&t->manda, nonce, NULL, 0, p + 8, n + 1, p + 8, p + 9 + n);
    return bsdSendTo(por, p, n + 25, MSG_DONTWAIT, (struct sockaddr *)&hacia, sizeof(hacia)) < 0 ? -1 : (ssize_t)n;
}
static void MandaPieza(Tunel *t, u32 numero)
{
    const u32 i = numero % VENTANA_MANDA;
    u8 b[4 + TROZO];
    memcpy(b, &numero, 4);
    memcpy(b + 4, t->grupo[i / POR_GRUPO] + i % POR_GRUPO * TROZO, t->pieza[i].n);
    Manda(t, t->s, Camino(t), Tramo, b, 4 + t->pieza[i].n);
}
static void OtraVez(Tunel *t, u32 numero, u64 us)
{
    Pieza *p = &t->pieza[numero % VENTANA_MANDA];
    p->enviada = us;
    if (p->veces < 200)
        p->veces++;
    MandaPieza(t, numero);
}
static void Recorta(Tunel *t, float a, u64 us)
{
    if (t->recorte && (float)(us - t->recorte) / 1000 < t->srtt)
        return;
    t->recorte = us;
    t->ventana = fmaxf(16, t->ventana * a);
    t->umbral = t->ventana;
}

static void LlegaTramo(Tunel *t, const u8 *p, size_t n)
{
    if (n < 5 || n > 4 + TROZO)
        return;
    const u32 numero = Saca32(p), lejos = numero - t->lee;
    if ((s32)(numero - t->recibeHasta) >= 0 && lejos < VENTANA_RECIBE && !t->caja[numero % VENTANA_RECIBE])
    {
        memcpy(t->cajaDatos[numero % VENTANA_RECIBE], p + 4, n - 4);
        t->caja[numero % VENTANA_RECIBE] = (u16)(n - 4);
    }
    while (t->recibeHasta - t->lee < VENTANA_RECIBE && t->caja[t->recibeHasta % VENTANA_RECIBE])
        t->recibeHasta++;
    u8 aviso[38] = {0};
    memcpy(aviso, &t->recibeHasta, 4);
    u32 usadas = t->recibeHasta - t->lee;
    for (u32 k = t->recibeHasta + 1; k - t->lee < VENTANA_RECIBE; k++)
        if (t->caja[k % VENTANA_RECIBE])
        {
            const u32 i = k - t->recibeHasta - 1;
            aviso[6 + i / 8] |= (u8)(1 << i % 8);
            usadas++;
        }
    const u16 libre = usadas < VENTANA_RECIBE ? (u16)(VENTANA_RECIBE - usadas) : 1;
    memcpy(aviso + 4, &libre, 2);
    Manda(t, t->s, Camino(t), Recibido, aviso, sizeof(aviso));
}
static void LlegaRecibido(Tunel *t, const u8 *p, size_t n)
{
    if (n != 38)
        return;
    const u32 hasta = Saca32(p), antes = t->vuelan;
    const u64 us = AhoraUs();
    u32 masAlla = hasta, perdidas = 0;
    if ((s32)(hasta - t->base) < 0 && (s32)(hasta - t->base) < -VENTANA_MANDA)
        return;
    t->suVentana = p[4] | p[5] << 8;
    if (!t->suVentana)
        t->suVentana = 1;
    for (u32 k = t->base; k != t->sigue; k++)
    {
        Pieza *z = &t->pieza[k % VENTANA_MANDA];
        const s32 d = (s32)(k - hasta);
        if (!z->viva || !(d < 0 || (d > 0 && d <= 256 && (p[6 + (d - 1) / 8] & 1 << (d - 1) % 8))))
            continue;
        z->viva = false;
        t->vuelan--;
        if (d > 0)
            masAlla = k;
        if (z->veces != 1)
            continue;
        const float r = (float)(us - z->enviada) / 1000;
        if (t->minimo >= 1000)
            t->srtt = t->minimo = r, t->varia = r / 2;
        else
        {
            t->varia = t->varia * .75f + fabsf(t->srtt - r) * .25f;
            t->srtt = t->srtt * .875f + r * .125f;
            t->minimo = fminf(t->minimo + .002f, r);
        }
    }
    while (t->base != t->sigue && !t->pieza[t->base % VENTANA_MANDA].viva)
        t->base++;
    // Lost: three newer pieces arrived and it had time to arrive too (packets may overtake each other).
    for (u32 k = t->base; k != t->sigue && (s32)(masAlla - k) >= 3; k++)
        if (t->pieza[k % VENTANA_MANDA].viva && (float)(us - t->pieza[k % VENTANA_MANDA].enviada) / 1000 > t->srtt * 1.25f + 4)
        {
            OtraVez(t, k, us);
            perdidas++;
        }
    // Wi-Fi and mobile networks lose a few packets without being full. Slow down only when many are lost or the delay is growing.
    const u32 llegaron = antes - t->vuelan;
    t->llegaron += llegaron;
    t->perdidas += perdidas;
    if (!t->cuentaDesde || (float)(us - t->cuentaDesde) / 1000 > fmaxf(t->srtt * 4, 200))
        t->cuentaDesde = us, t->llegaron = t->perdidas = 0;
    if (!llegaron)
        return;
    if ((t->perdidas >= 6 && (float)t->perdidas > (float)t->llegaron * .06f) || t->srtt > t->minimo * 1.5f + 40)
        Recorta(t, .75f, us);
    else
        t->ventana = fminf(t->ventana + (t->ventana < t->umbral ? (float)llegaron : (float)llegaron / t->ventana), VENTANA_MANDA);
}

// Each counter is accepted once; anything older than the window is refused.
static bool Estrena(Tunel *t, u64 cuenta, bool *nuevo)
{
    *nuevo = cuenta > t->mayor;
    if (*nuevo)
    {
        if (cuenta - t->mayor >= REPETICIONES)
            memset(t->vistos, 0, sizeof(t->vistos));
        else
            for (u64 i = t->mayor + 1; i <= cuenta; i++)
                t->vistos[i % REPETICIONES / 64] &= ~(1ull << i % 64);
        t->mayor = cuenta;
    }
    else if (t->mayor - cuenta >= REPETICIONES)
        return false;
    u64 *casilla = &t->vistos[cuenta % REPETICIONES / 64];
    const u64 marca = 1ull << cuenta % 64;
    if (*casilla & marca)
        return false;
    *casilla |= marca;
    return true;
}
static const Entrada *Suya(const Tunel *t, const struct sockaddr_in *a)
{
    for (int i = 0; i < t->nSuyas; i++)
        if (t->suyas[i].ip == a->sin_addr.s_addr && htons(t->suyas[i].puerto) == a->sin_port)
            return &t->suyas[i];
    return NULL;
}
// With the turn. `p` is opened in place.
static void Trata(Tunel *t, int por, struct sockaddr_in de, u8 *p, size_t n)
{
    u8 nonce[12] = {0};
    u64 cuenta;
    bool nuevo;
    if (n < 25)
        return;
    memcpy(&cuenta, p, 8);
    memcpy(nonce + 4, p, 8);
    if (!Cifra_Abre(&t->recibe, nonce, NULL, 0, p + 8, n - 24, p + 8, p + n - 16) || !Estrena(t, cuenta, &nuevo))
        return;
    t->oido = AhoraUs();
    const u8 tipo = p[8], *cuerpo = p + 9;
    n -= 25;
    // The other side's router may move it to another port in mid-session: follow the newest authentic packet.
    if (t->abierto && nuevo && tipo != Toca && tipo != Responde)
        atomic_store(&t->camino, Junta(&de));
    switch (tipo)
    {
    case Toca:
        Manda(t, por, de, Responde, NULL, 0);
        if (!t->abierto && !Suya(t, &de))
            Manda(t, por, de, Toca, NULL, 0); // an address that was not in the letter
        break;
    case Responde:
        t->respondio = true;
        break;
    case Elige: // the guest picks the best way that answered
        if (!t->abierto)
        {
            const Entrada *e = por == t->s ? Suya(t, &de) : NULL;
            t->por = por;
            t->primero = de;
            t->via = e ? (Via)e->via : Via_Otra;
            atomic_store(&t->camino, Junta(&de));
            t->elegido = true;
        }
        Manda(t, por, de, Elige, NULL, 0);
        break;
    case Datos:
        if (t->sueltoPon - t->sueltoLee < SUELTOS)
        {
            const u32 i = t->sueltoPon++ % SUELTOS;
            t->sueltoN[i] = (u8)(n < SUELTO_MAX ? n : SUELTO_MAX);
            memcpy(t->suelto[i], cuerpo, t->sueltoN[i]);
        }
        break;
    case Tramo:
        LlegaTramo(t, cuerpo, n);
        break;
    case Recibido:
        LlegaRecibido(t, cuerpo, n);
        break;
    case Cierra:
        atomic_store(&t->cerrado, true);
        break;
    }
}
static void Oye(Tunel *t, int por)
{
    for (int i = 0; i < 64; i++)
    {
        u8 b[1600];
        struct sockaddr_in de = {0};
        socklen_t largo = sizeof(de);
        const ssize_t n = bsdRecvFrom(por, b, sizeof(b), MSG_DONTWAIT, (struct sockaddr *)&de, &largo);
        if (n < 0)
            return;
        Trata(t, por, de, b, (size_t)n);
    }
}
// Sends again what got no answer in time, keeps both routers open, and notices when the other side is gone.
static void Cuida(Tunel *t)
{
    const u64 us = AhoraUs();
    if (us - t->cuidado < 10000)
        return;
    t->cuidado = us;
    const float plazo = fminf(fmaxf(fmaxf(t->srtt + 4 * t->varia, t->srtt * 1.25f + 30), 60), 1000);
    int van = 0;
    for (u32 k = t->base; k != t->sigue && van < 16; k++)
    {
        const Pieza *z = &t->pieza[k % VENTANA_MANDA];
        const int dobla = z->veces > 3 ? 8 : 1 << (z->veces - 1);
        if (!z->viva || (float)(us - z->enviada) / 1000 < plazo * (float)dobla)
            continue;
        OtraVez(t, k, us);
        van++;
    }
    if (van >= 8)
        Recorta(t, .5f, us);
    if (us - t->latido >= 1000000)
    {
        t->latido = us;
        Manda(t, t->s, Camino(t), Latido, NULL, 0);
    }
    if (us - t->oido > 9000000 && !atomic_exchange(&t->cerrado, true))
        NetworkSupportLine("direct: the guest went silent");
}
// The viewer's two threads call this all the time; when one is at it the other has nothing to add.
static void Bombea(Tunel *t)
{
    if (atomic_load(&t->cerrado) || !mutexTryLock(&t->m))
        return;
    Oye(t, t->s);
    Cuida(t);
    mutexUnlock(&t->m);
}

// ---- its connection ----
static bool Cabe(const Tunel *t)
{
    return t->vuelan < t->suVentana && (float)t->vuelan < t->ventana && t->sigue - t->base < VENTANA_MANDA;
}
ssize_t Directo_Envia(int socket, const void *datos, size_t n)
{
    Tunel *t = De(socket);
    size_t van = 0;
    if (!t || atomic_load(&t->cerrado))
    {
        g_bsdErrno = NX_ECONNRESET;
        return -1;
    }
    mutexLock(&t->m);
    while (van < n && Cabe(t))
    {
        const u32 i = t->sigue % VENTANA_MANDA;
        u8 **g = &t->grupo[i / POR_GRUPO];
        if (!*g && !(*g = malloc(POR_GRUPO * TROZO)))
            break; // no memory left for a wider window: it goes on with the pieces that come back
        Pieza *p = &t->pieza[i];
        p->n = (u16)(n - van < TROZO ? n - van : TROZO);
        memcpy(*g + i % POR_GRUPO * TROZO, (const u8 *)datos + van, p->n);
        p->viva = true;
        p->veces = 1;
        p->enviada = AhoraUs();
        t->vuelan++;
        van += p->n;
        MandaPieza(t, t->sigue++);
    }
    mutexUnlock(&t->m);
    if (van)
        return (ssize_t)van;
    Bombea(t);
    g_bsdErrno = NX_EAGAIN;
    return -1;
}
ssize_t Directo_Recibe(int socket, void *datos, size_t n)
{
    Tunel *t = De(socket);
    size_t van = 0;
    if (!t)
        return 0;
    Bombea(t);
    mutexLock(&t->m);
    while (van < n && t->lee != t->recibeHasta)
    {
        const u32 i = t->lee % VENTANA_RECIBE;
        const size_t toma = n - van < (size_t)(t->caja[i] - t->leido) ? n - van : (size_t)(t->caja[i] - t->leido);
        memcpy((u8 *)datos + van, t->cajaDatos[i] + t->leido, toma);
        van += toma;
        t->leido += toma;
        if (t->leido == t->caja[i])
        {
            t->caja[i] = 0;
            t->leido = 0;
            t->lee++;
        }
    }
    mutexUnlock(&t->m);
    if (van)
        return (ssize_t)van;
    if (atomic_load(&t->cerrado))
        return 0;
    g_bsdErrno = NX_EAGAIN;
    return -1;
}
int Directo_Espera(int socket, int pide, int ms)
{
    Tunel *t = De(socket);
    if (!t)
        return POLLNVAL;
    const u64 hasta = AhoraUs() + (u64)ms * 1000;
    while (true)
    {
        Bombea(t);
        mutexLock(&t->m);
        const int hay = (atomic_load(&t->cerrado) ? POLLHUP : 0) | (t->lee != t->recibeHasta ? POLLIN : 0) | (Cabe(t) ? POLLOUT : 0);
        mutexUnlock(&t->m);
        if (hay & (pide | POLLHUP))
            return hay & (pide | POLLHUP);
        if (AhoraUs() >= hasta)
            return 0;
        svcSleepThread(1000000);
    }
}
ssize_t Directo_EnviaSuelto(int socket, const void *datos, size_t n)
{
    Tunel *t = De(socket);
    if (!t || atomic_load(&t->cerrado))
    {
        g_bsdErrno = NX_ECONNRESET;
        return -1;
    }
    // Only a full buffer is worth trying again: anything else is one lost datagram, and Cuida notices when the guest is really gone.
    return Manda(t, t->s, Camino(t), Datos, datos, n) < 0 && g_bsdErrno == NX_EAGAIN ? -1 : (ssize_t)n;
}
ssize_t Directo_RecibeSuelto(int socket, void *datos, size_t n)
{
    Tunel *t = De(socket);
    ssize_t van = -1;
    if (!t)
        return -1;
    Bombea(t);
    mutexLock(&t->m);
    if (t->sueltoLee != t->sueltoPon)
    {
        const u32 i = t->sueltoLee++ % SUELTOS;
        van = t->sueltoN[i] < n ? t->sueltoN[i] : (ssize_t)n;
        memcpy(datos, t->suelto[i], (size_t)van);
    }
    mutexUnlock(&t->m);
    return van;
}
struct sockaddr_in Directo_Lejos(int socket)
{
    if (Directo_EsWeb(socket))
        return DirectoWeb_Lejos(socket - DIRECTO_WEB);
    Tunel *t = De(socket);
    return t ? t->primero : Dir(0, 0);
}
bool Directo_EnCasa(int socket)
{
    if (Directo_EsWeb(socket))
        return DirectoWeb_EnCasa(socket - DIRECTO_WEB);
    Tunel *t = De(socket);
    return t && t->via == Via_Casa;
}

static void Libera(Tunel *t)
{
    SocketClose(&t->s);
    for (int i = 0; i < t->puertas; i++)
        SocketClose(&t->puerta[i]);
    for (int i = 0; i < VENTANA_MANDA / POR_GRUPO; i++)
        free(t->grupo[i]);
    memset(&t->manda, 0, sizeof(t->manda));
    memset(&t->recibe, 0, sizeof(t->recibe));
    free(t);
}
void Directo_Cierra(int socket)
{
    if (Directo_EsWeb(socket))
        DirectoWeb_Cierra(socket - DIRECTO_WEB);
    Tunel *t = De(socket);
    if (!t)
        return;
    // What was written last may still be on its way.
    for (int i = 0; i < 50 && !atomic_load(&t->cerrado) && t->vuelan; i++)
    {
        svcSleepThread(10000000);
        Bombea(t);
    }
    for (int i = 0; i < 3 && !atomic_load(&t->cerrado); i++)
    {
        Manda(t, t->s, Camino(t), Cierra, NULL, 0);
        svcSleepThread(15000000);
    }
    g_tuneles[socket - DIRECTO_BASE] = NULL;
    Libera(t);
}

// ================================================================ letting a guest in
static int Puerta(void)
{
    int s = SocketUdp();
    struct sockaddr_in a = Dir(INADDR_ANY, 0);
    if (s < 0)
        return SOCKET_INVALID;
    if (!SocketMakeNonBlocking(s) || bsdBind(s, (struct sockaddr *)&a, sizeof(a)) < 0)
        SocketClose(&s);
    return s;
}
// Asks public STUN servers for the address and port they see. Different ports for different servers = "cambia". Returns the entries.
static int MiraDesdeFuera(int s, bool *cambia, Entrada e[2])
{
    RedPublica espejos[4];
    int cuantos = 0;
    mutexLock(&g_turno);
    for (; cuantos < 4 && cuantos < g_lista.stuns; cuantos++)
        espejos[cuantos] = g_lista.stun[cuantos];
    mutexUnlock(&g_turno);
    struct
    {
        struct sockaddr_in a;
        u8 q[20];
        bool contestada;
    } pregunta[3];
    struct sockaddr_in yo = {0};
    socklen_t largoYo = sizeof(yo);
    int preguntas = 0, van = 0, vistas = 0;
    u16 puerto = 0;
    const u32 mia = (u32)gethostid();
    if (mia && mia != INADDR_NONE && mia != htonl(INADDR_LOOPBACK) && bsdGetSockName(s, (struct sockaddr *)&yo, &largoYo) == 0)
        e[van++] = (Entrada){mia, ntohs(yo.sin_port), Via_Casa};
    for (int i = 0; i < cuantos && preguntas < 3; i++)
    {
        const u32 ip = SocketResolveHostV4(espejos[i].servidor);
        if (ip == INADDR_NONE)
            continue;
        static const u8 cabeza[8] = {0, 1, 0, 0, 0x21, 0x12, 0xa4, 0x42};
        pregunta[preguntas].a = Dir(ip, htons(espejos[i].puerto));
        pregunta[preguntas].contestada = false;
        memcpy(pregunta[preguntas].q, cabeza, 8);
        randomGet(pregunta[preguntas].q + 8, 12);
        preguntas++;
    }
    u64 fin = AhoraUs() + 1800000, envio = 0;
    while (vistas < preguntas && AhoraUs() < fin)
    {
        if (AhoraUs() >= envio)
        {
            for (int i = 0; i < preguntas; i++)
                if (!pregunta[i].contestada)
                    bsdSendTo(s, pregunta[i].q, 20, MSG_DONTWAIT, (struct sockaddr *)&pregunta[i].a, sizeof(pregunta[i].a));
            envio = AhoraUs() + 400000;
        }
        u8 b[600];
        const ssize_t n = bsdRecvFrom(s, b, sizeof(b), MSG_DONTWAIT, NULL, NULL);
        if (n < 0)
        {
            svcSleepThread(5000000);
            continue;
        }
        for (int i = 0; i < preguntas && n >= 20; i++)
        {
            if (pregunta[i].contestada || memcmp(b + 8, pregunta[i].q + 8, 12) != 0)
                continue;
            pregunta[i].contestada = true;
            for (ssize_t j = 20; j + 12 <= n;)
            {
                const int tipo = b[j] << 8 | b[j + 1], largo = b[j + 2] << 8 | b[j + 3];
                if (tipo == 0x20 && b[j + 5] == 1)
                {
                    const u32 ip = Saca32(b + j + 8) ^ Saca32(pregunta[i].q + 4);
                    const u16 visto = (u16)((b[j + 6] << 8 | b[j + 7]) ^ 0x2112);
                    if (!vistas++)
                    {
                        puerto = visto;
                        if (!van || e[0].ip != ip || e[0].puerto != visto)
                            e[van++] = (Entrada){ip, visto, Via_Publica};
                    }
                    else if (visto != puerto)
                        *cambia = true;
                    if (vistas == 2 && fin > AhoraUs() + 250000)
                        fin = AhoraUs() + 250000; // two answers are enough to compare; a third gets a moment more
                    break;
                }
                j += 4 + largo + (-largo & 3);
            }
            if (vistas < 1) // an answer without an address
                break;
        }
    }
    return van;
}

static int Azar(void *nada, unsigned char *b, size_t n)
{
    (void)nada;
    randomGet(b, n);
    return 0;
}
// This side's one-use key, and one key per direction from both sides' and the code: someone who learns the code later cannot open an old
// session.
static bool Llaves(Tunel *t, const Invitado *g, const char *yo, u8 mia[65])
{
    static const char Para[] = "OQB directo sesion 1";
    mbedtls_ecp_group grupo;
    mbedtls_mpi secreta, comun;
    mbedtls_ecp_point punto, suya;
    u8 junto[64], prk[32], k[64], b[32 + sizeof(Para)];
    size_t largo = 0;
    mbedtls_ecp_group_init(&grupo);
    mbedtls_mpi_init(&secreta);
    mbedtls_mpi_init(&comun);
    mbedtls_ecp_point_init(&punto);
    mbedtls_ecp_point_init(&suya);
    const bool bien = mbedtls_ecp_group_load(&grupo, MBEDTLS_ECP_DP_SECP256R1) == 0 &&
                      mbedtls_ecp_gen_keypair(&grupo, &secreta, &punto, Azar, NULL) == 0 &&
                      mbedtls_ecp_point_write_binary(&grupo, &punto, MBEDTLS_ECP_PF_UNCOMPRESSED, &largo, mia, 65) == 0 && largo == 65 &&
                      mbedtls_ecp_point_read_binary(&grupo, &suya, g->carta.publica, 65) == 0 && mbedtls_ecp_check_pubkey(&grupo, &suya) == 0 &&
                      mbedtls_ecdh_compute_shared(&grupo, &comun, &suya, &secreta, Azar, NULL) == 0 &&
                      mbedtls_mpi_write_binary(&comun, junto, 32) == 0;
    mbedtls_ecp_point_free(&suya);
    mbedtls_ecp_point_free(&punto);
    mbedtls_mpi_free(&comun);
    mbedtls_mpi_free(&secreta);
    mbedtls_ecp_group_free(&grupo);
    if (!bien)
        return false;
    // HKDF-SHA256
    char sal[NUMERO * 2 + 1];
    npf_snprintf(sal, sizeof(sal), "%s%s", g->carta.yo, yo);
    memcpy(junto + 32, g->codigo.clave, 32);
    hmacSha256CalculateMac(prk, sal, NUMERO * 2, junto, 64);
    const size_t np = sizeof(Para) - 1;
    memcpy(b, Para, np);
    b[np] = 1;
    hmacSha256CalculateMac(k, prk, 32, b, np + 1);
    memcpy(b, k, 32);
    memcpy(b + 32, Para, np);
    b[32 + np] = 2;
    hmacSha256CalculateMac(k + 32, prk, 32, b, 32 + np + 1);
    Cifra_Prepara(&t->recibe, k); // this side is always the host
    Cifra_Prepara(&t->manda, k + 32);
    memset(junto, 0, sizeof(junto));
    memset(prk, 0, sizeof(prk));
    memset(k, 0, sizeof(k));
    memset(b, 0, sizeof(b));
    return true;
}

// Both sides try every address they know at the same time. When exactly one side's internet uses a different port for every destination
// (mobile networks do), that side opens many doors and the other tries ports until one matches.
static bool Abre(Tunel *t, const Carta *otra, Viewer *v, const Entrada *mias, int nMias)
{
    const u64 desde = AhoraUs();
    u64 siguiente = 0;
    const Entrada *publica = NULL;
    for (int i = 0; i < t->nSuyas; i++)
        if (t->suyas[i].via == Via_Publica)
            publica = &t->suyas[i];
    // Behind the same router the guest most likely got in through the local network while its letter was on its way: do not keep the place
    // for it as long as for somebody outside (who may still be searching its own network, about 3 s).
    bool vecino = false;
    for (int i = 0; i < nMias; i++)
        vecino |= publica && mias[i].via == Via_Publica && mias[i].ip == publica->ip;
    for (int vuelta = 0; !t->elegido;)
    {
        const u64 us = AhoraUs();
        if (us - desde > (vecino && !t->oido ? 8000000 : 23000000) || atomic_load(&t->cerrado) || Viewers_Kicked(v) || !atomic_load(&g_sirve))
            return false;
        if (us >= siguiente)
        {
            for (int i = 0; i < t->nSuyas; i++)
                Manda(t, t->s, Dir(t->suyas[i].ip, htons(t->suyas[i].puerto)), Toca, NULL, 0);
            if (!t->respondio && publica && t->cambia != otra->cambia && us - desde > 2500000)
            {
                if (t->cambia)
                {
                    for (bool primera = !t->puertas; primera && t->puertas < PUERTAS; t->puertas++)
                        if ((t->puerta[t->puertas] = Puerta()) == SOCKET_INVALID)
                        {
                            // No more to give: leave some for the rest of the console, and try with these.
                            for (int i = 0; i < 8 && t->puertas > 0; i++)
                                SocketClose(&t->puerta[--t->puertas]);
                            break;
                        }
                    if (vuelta++ % 10 == 0)
                        for (int i = 0; i < t->puertas; i++)
                            Manda(t, t->puerta[i], Dir(publica->ip, htons(publica->puerto)), Toca, NULL, 0);
                }
                else
                    for (int i = 0; i < TIROS; i++)
                    {
                        u16 azar;
                        randomGet(&azar, 2);
                        Manda(t, t->s, Dir(publica->ip, htons((u16)(1024 + azar % 64512))), Toca, NULL, 0);
                    }
            }
            siguiente = us + (t->respondio ? 50000 : 150000);
        }
        Oye(t, t->s);
        for (int i = 0; i < t->puertas; i++)
            Oye(t, t->puerta[i]);
        svcSleepThread(5000000);
    }
    if (t->por != t->s) // the door that matched becomes the tunnel's own
    {
        SocketClose(&t->s);
        for (int i = 0; i < t->puertas; i++)
            if (t->puerta[i] == t->por)
                t->puerta[i] = SOCKET_INVALID;
        t->s = t->por;
    }
    for (int i = 0; i < t->puertas; i++)
        SocketClose(&t->puerta[i]);
    t->puertas = 0;
    t->oido = AhoraUs();
    t->abierto = true;
    return true;
}

// ---- a guest in a browser ----
#define TIROS_WEB 16       // each of the page's many connections is behind an unknown port: 400 tries per second, like the computer's
#define VUELTA_WEB 40000   // every so many microseconds

// The answer, with everything the page needs to call this console. Sent by the room's thread.
static void ContestaWeb(Invitado *g, int slot, bool cambia, const Entrada *mias, int n)
{
    static u8 sellada[VIEWER_MAX][sizeof(g->respuesta)];
    char mas[WEB_DATOS_MAX], yo[NUMERO + 1];
    u8 azar[NUMERO / 2];
    randomGet(azar, sizeof(azar));
    Hex(azar, sizeof(azar), yo);
    DirectoWeb_Datos(slot, mas);
    const u32 hora = g->carta.hora + (u32)((AhoraUs() - g->llego) / 1000000);
    const u32 largo = EscribeCarta(&g->codigo, "webaqui", yo, g->carta.yo, hora, cambia, NULL, mas, mias, n, sellada[slot], sizeof(sellada[slot]));
    mutexLock(&g_turno);
    if (!g->otra.yo[0])
    {
        memcpy(g->respuesta, sellada[slot], largo);
        g->largo = largo;
    }
    mutexUnlock(&g_turno);
}
// The page tried again: its newest letter takes the place of the one before.
static bool TomaOtra(Invitado *g)
{
    mutexLock(&g_turno);
    const bool hay = g->otra.yo[0];
    if (hay)
    {
        memcpy(g_vistos[g_vistosVan++ % 16], g->carta.yo, sizeof(g_vistos[0]));
        g->carta = g->otra;
        g->llego = AhoraUs();
        memset(&g->otra, 0, sizeof(g->otra));
    }
    mutexUnlock(&g_turno);
    return hay;
}
static int EntraWeb(Viewer *v, Invitado *g)
{
    const int slot = Viewers_Slot(v);
    Entrada mias[2];
    bool cambia = false, dentro = false;
    const int s = Puerta();
    if (s == SOCKET_INVALID || !DirectoWeb_Abre(v, s))
    {
        NetworkSupportLine("browser: could not prepare the way for a guest");
        return SOCKET_INVALID;
    }
    const int n = MiraDesdeFuera(s, &cambia, mias);
    TomaOtra(g);
    DirectoWeb_Espera(slot, &g->carta.web);
    ContestaWeb(g, slot, cambia, mias, n);
    const u64 llamo = AhoraUs();
    u64 desde = llamo, siguiente = 0, vuelta = 0;
    // Every port of its address once, in an order nobody can guess.
    u32 paso, puerto, intentos = 1;
    randomGet(&puerto, sizeof(puerto));
    do
        randomGet(&paso, sizeof(paso));
    while (!(paso %= 64512) || paso % 2 == 0 || paso % 3 == 0 || paso % 7 == 0); // 64512 = 2^10 * 3^2 * 7
    puerto %= 64512;
    while (!dentro)
    {
        const u64 us = AhoraUs();
        bool vecino = false;
        for (int i = 0; i < n; i++)
            for (int j = 0; j < g->carta.entradas; j++)
                vecino |= mias[i].via == Via_Publica && mias[i].ip == g->carta.entrada[j].ip;
        // A page that does not get through at once writes again with many connections, a few seconds later: if it has not, nobody is there.
        const u64 paciencia = vecino && !DirectoWeb_Llamo(slot) ? 8000000 : g->carta.cambia ? 23000000 : 11000000;
        if (us - desde > paciencia || Viewers_Kicked(v) || !atomic_load(&g_sirve))
            break;
        if (TomaOtra(g))
        {
            intentos++;
            desde = us;
            siguiente = 0;
            DirectoWeb_Espera(slot, &g->carta.web);
            ContestaWeb(g, slot, cambia, mias, n);
        }
        // This console's router only lets in packets from an address something was sent to.
        if (us >= siguiente)
        {
            for (int i = 0; i < g->carta.entradas; i++)
                DirectoWeb_Toca(slot, g->carta.entrada[i].ip, g->carta.entrada[i].puerto);
            siguiente = us + 150000;
        }
        if (g->carta.cambia && us >= vuelta && !DirectoWeb_Llamo(slot))
        {
            for (int i = 0, k = 0; i < g->carta.entradas && k < 2; i++)
            {
                bool vista = g->carta.entrada[i].via != Via_Publica;
                for (int j = 0; j < i; j++)
                    vista |= g->carta.entrada[j].ip == g->carta.entrada[i].ip;
                if (vista)
                    continue;
                k++;
                for (u32 t = 0; t < TIROS_WEB; t++)
                    DirectoWeb_Toca(slot, g->carta.entrada[i].ip, (u16)(1024 + (puerto + t * paso) % 64512));
            }
            puerto = (puerto + TIROS_WEB * paso) % 64512;
            vuelta = us + VUELTA_WEB;
        }
        dentro = DirectoWeb_Paso(slot);
        svcSleepThread(dentro ? 0 : 3000000);
    }
    mutexLock(&g_turno);
    g->espera = false;
    mutexUnlock(&g_turno);
    if (!dentro)
    {
        NetworkSupportLine("browser: guest not connected (attempts %u, %d addresses, ports change here=%d there=%d, heard=%d)", (unsigned)intentos, n, cambia,
                           g->carta.cambia, DirectoWeb_Llamo(slot));
        DirectoWeb_Cierra(slot);
        return SOCKET_INVALID;
    }
    NetworkSupportLine("browser: guest connected through %s (attempts %u, %u ms after the answer)", DirectoWeb_EnCasa(slot) ? "the same network" : "its router",
                       (unsigned)intentos, (unsigned)((AhoraUs() - llamo) / 1000));
    return DIRECTO_WEB + slot;
}

int Directo_Entra(Viewer *v)
{
    const int slot = Viewers_Slot(v);
    Invitado *g = &g_invitados[slot]; // an app's letter no longer changes; only the answer's fields need the turn
    if (g->carta.esWeb)
        return EntraWeb(v, g);
    const u64 desde = AhoraUs();
    u8 azar[NUMERO / 2], publica[65];
    char yo[NUMERO + 1];
    Entrada mias[2];
    Tunel *t = calloc(1, sizeof(*t));
    if (!t)
    {
        NetworkSupportLine("direct: not enough memory for a guest");
        return SOCKET_INVALID;
    }
    mutexInit(&t->m);
    t->ventana = 32, t->umbral = VENTANA_MANDA, t->srtt = 100, t->varia = 50, t->minimo = 1000;
    t->suVentana = VENTANA_MANDA;
    t->nSuyas = g->carta.entradas;
    memcpy(t->suyas, g->carta.entrada, sizeof(t->suyas));
    randomGet(azar, sizeof(azar));
    Hex(azar, sizeof(azar), yo);
    t->s = Puerta();
    if (t->s == SOCKET_INVALID || !Llaves(t, g, yo, publica))
    {
        NetworkSupportLine("direct: could not prepare the way for a guest");
        Libera(t);
        return SOCKET_INVALID;
    }
    const int n = MiraDesdeFuera(t->s, &t->cambia, mias);
    const u32 hora = g->carta.hora + (u32)((AhoraUs() - g->llego) / 1000000);
    static u8 sellada[VIEWER_MAX][sizeof(g->respuesta)];
    const u32 largo = EscribeCarta(&g->codigo, "aqui", yo, g->carta.yo, hora, t->cambia, publica, "", mias, n, sellada[slot], sizeof(sellada[slot]));
    mutexLock(&g_turno);
    memcpy(g->respuesta, sellada[slot], largo);
    g->largo = largo;
    mutexUnlock(&g_turno);
    const unsigned listo = (unsigned)((AhoraUs() - desde) / 1000);
    if (!Abre(t, &g->carta, v, mias, n))
    {
        NetworkSupportLine("direct: guest not connected (answer ready in %u ms, %d addresses, ports change here=%d there=%d)", listo, n, t->cambia,
                           g->carta.cambia);
        Libera(t);
        return SOCKET_INVALID;
    }
    static const char *const Vias[] = {"the same network", "its router", "another way"};
    NetworkSupportLine("direct: guest connected through %s (answer ready in %u ms, tunnel in %u ms)", Vias[t->via], listo,
                       (unsigned)((AhoraUs() - desde) / 1000));
    g_tuneles[slot] = t;
    return DIRECTO_BASE + slot;
}
