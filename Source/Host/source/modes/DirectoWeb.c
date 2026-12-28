// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#include "DirectoWeb.h"
#include "ClientInput.h"
#include "modes.h"
#include "../capture.h"
#include "../net/WebRtc.h"
#include "../net/device_key.h"
#include "../net/sockets.h"
#include "../net/udpm_control.h"
#include "../nxrp_video.h"
#include "../third_party/nanoprintf.h"

#include <stdlib.h>
#include <string.h>

#define NX_EAGAIN 11

// The rates of the apps' UDP video (UdpmVideo.c): a picture leaves in bursts, so that a home router does not drop its end.
#define RITMO_CASA 20000000u
#define RITMO_CASA_ENTERA 45000000u
#define RITMO_FUERA 12000000u // or 2.5 times what the connection takes, if that is less
#define RITMO_FUERA_ENTERA 24000000u
#define EMPIEZA_FUERA 4500000u // over the internet it starts here, and reaches the best quality in five seconds if nothing gets lost
#define RAFAGA_CASA (16 * 1024)
#define RAFAGA_FUERA (6 * 1024)

#define SILENCIO_MS 9000 // the browser speaks every two or three seconds
#define SUELTA_MS 500    // without news of the buttons nothing stays pressed; the page sends them every 50

// Capture times (microseconds) as RTP counts them.
typedef struct
{
    bool hay;
    u64 origen, ultimo;
    u32 base, sigue;
} Reloj;

typedef struct
{
    RtcPeer p;
    Viewer *v;
    int s;

    s64 fichas; // bytes * 1000000 that may leave now
    u64 fichasUs;
    u32 ritmo, rafaga;

    UqControl calidad; // the same rules as the apps' UDP video
    u32 informes, malos, estorbos, cabe;
    u64 bytes, bytesAntes, medidoMs;
    u32 van; // bits per second sent lately
    u32 menor;

    Reloj video, sonido;
    u64 pedida; // last complete picture asked for
    u32 cada;   // the least time between two of them, longer while they do not help
    bool casa;

    // buttons
    bool manda, avisado, ofrecido, adios;
    u32 orden;
    u64 oido, avisoMs, homeMs, contadoMs;
    u8 pad[17], toque[5], home;
} Web;
static Web *g_webs[VIEWER_MAX]; // each one only touched by its viewer's thread

static u64 AhoraUs(void)
{
    return armTicksToNs(svcGetSystemTick()) / 1000;
}
static u64 AhoraMs(void)
{
    return AhoraUs() / 1000;
}

// ================================================================ what WebRtc.c asks for
static void Manda(void *ctx, const struct sockaddr_in *a, const void *d, size_t n)
{
    Web *w = ctx;
    const u64 desde = AhoraUs();
    w->fichas -= (s64)(n + 28) * 1000000;
    w->bytes += n;
    // A full buffer empties in a moment. After that it counts as a lost packet, and the browser asks for it again.
    while (bsdSendTo(w->s, d, n, MSG_DONTWAIT, (const struct sockaddr *)a, sizeof(*a)) < 0 && g_bsdErrno == NX_EAGAIN && AhoraUs() - desde < 20000)
        svcSleepThread(1000000);
}
static bool ImagenEntera(void *ctx)
{
    Web *w = ctx;
    const u64 ms = AhoraMs();
    if (w->pedida && ms - w->pedida < w->cada) // it repeats the request until the picture gets there
        return false;
    w->cada = !w->pedida || ms - w->pedida > 3000 ? 400 : w->cada < 1600 ? w->cada * 2 : 1600;
    w->pedida = ms;
    NxrpVideo_RequestKeyframe();
    return true;
}
// The browser counts what it misses once a second, and measures how much its connection takes. A lower measure than the last one means that
// packets have begun to wait on their way: the same as a late picture for the apps.
static void Corta(Web *w, u8 perdida, u32 cabe, u64 us)
{
    const u32 cortes = w->calidad.cong_cuts;
    UqApplyCongestion(&w->calidad, ++w->estorbos, 250, UQ_CONG_MIN_FRAMES, UQ_CONG_STANDING_US, UQ_CONG_STANDING_US, 0, us);
    // It was sending about as much as it may: then the measure is the connection's, and there is no need to get there step by step.
    if (w->calidad.cong_cuts != cortes && w->van > w->calidad.target_bps / 2 && cabe < w->calidad.target_bps)
        w->calidad.target_bps = cabe > UQ_FLOOR_BPS ? cabe : UQ_FLOOR_BPS;
    if (w->calidad.cong_cuts != cortes && w->calidad.cong_cuts <= 10)
        NetworkSupportLine("browser: quality down to %u kbps (lost %u of 256, %u kbps fit, %u kbps sent)", (unsigned)(w->calidad.target_bps / 1000),
                           perdida, (unsigned)(cabe / 1000), (unsigned)(w->van / 1000));
}
static void Estorbo(void *ctx, u8 perdida, u32 cabe)
{
    Web *w = ctx;
    const u64 us = AhoraUs();
    if (!cabe)
    {
        if (perdida > 26) // more than a tenth, after the repeats
            w->malos += 2;
        UqApply(&w->calidad, ++w->informes, w->malos, us);
        if (perdida > 64) // a quarter: it does not fit, whatever the browser measures
            Corta(w, perdida, (u32)((u64)w->van * (256 - perdida) / 256 * 17 / 20), us);
        else if (!perdida && !w->malos && !w->calidad.cong_cuts && w->calidad.target_bps < UQ_CEILING_BPS)
        {
            w->calidad.target_bps += w->calidad.target_bps / 8;
            if (w->calidad.target_bps > UQ_CEILING_BPS)
                w->calidad.target_bps = UQ_CEILING_BPS;
        }
    }
    else
    {
        const bool baja = w->cabe && cabe < w->cabe - w->cabe / 32 && cabe < w->calidad.target_bps;
        w->cabe = cabe;
        if (!baja)
            return;
        Corta(w, 0, cabe, us);
    }
    if (w->calidad.target_bps < w->menor)
        w->menor = w->calidad.target_bps;
    Viewers_WebTarget(w->v, w->calidad.target_bps);
}

// ---- the page's two channels ----
static void Hex(const u8 *p, size_t n, char *a)
{
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++)
        a[i * 2] = d[p[i] >> 4], a[i * 2 + 1] = d[p[i] & 15];
    a[n * 2] = 0;
}
static bool DeHex(const u8 *a, u8 *d, size_t n)
{
    for (size_t i = 0; i < n * 2; i++)
    {
        const u8 c = a[i];
        const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0)
            return false;
        d[i / 2] = (u8)(i & 1 ? d[i / 2] | v : v << 4);
    }
    return true;
}
static void Home(Web *w, const u8 *d, size_t n)
{
    if (n == 3 && !memcmp(d, "bye", 3))
        w->adios = true;
    else if (n > 3 && !memcmp(d, "n1,", 3))
        Viewers_SetName(w->v, d + 3, (u32)n - 3);
    else if (n == 3 + 2 * DK_PUBLIC_BYTES + 1 + 128 && !memcmp(d, "k1,", 3) && d[3 + 2 * DK_PUBLIC_BYTES] == ',')
    {
        u8 llave[DK_PACKET_SIZE] = {DK_PACKET_TYPE};
        _Static_assert(DK_PACKET_SIZE == 1 + DK_PUBLIC_BYTES + 64, "a device key's message");
        if (DeHex(d + 3, llave + 1, DK_PUBLIC_BYTES) && DeHex(d + 4 + 2 * DK_PUBLIC_BYTES, llave + 1 + DK_PUBLIC_BYTES, 64))
            Viewers_WebKey(w->v, llave);
    }
    else if (n > 3 && n < 512 && !memcmp(d, "w1,", 3) && AhoraMs() - w->contadoMs > 60000)
    {
        // What the browser itself measures, once a minute (app.js, sampleStats): what a support log needs to explain a bad game.
        char texto[150];
        size_t van = 0;
        for (size_t i = 3; i < n && van + 1 < sizeof(texto); i++)
            if ((d[i] >= '0' && d[i] <= '9') || d[i] == ',' || d[i] == '.' || d[i] == '-')
                texto[van++] = (char)d[i];
        texto[van] = 0;
        w->contadoMs = AhoraMs();
        NetworkSupportLine("browser says: %s", texto);
    }
}
// Only what changes: a guest that has not touched anything takes no player's place. What it may not do now the console has let go of
// (Viewers_WebService), so that when it may again, whatever it still holds is a change.
static void Aplica(Web *w, u8 *antes, const u8 *ahora, u32 n)
{
    if (!Viewers_WebAllowed(w->v, ahora, n))
    {
        memset(antes, 0, n);
        antes[0] = n == sizeof(w->pad) ? CTRL_PACKET_TYPE : 0;
    }
    else if (memcmp(antes, ahora, n) != 0)
    {
        Viewers_WebInput(w->v, ahora, n);
        memcpy(antes, ahora, n);
    }
}
static void Boton(Web *w, bool apretado)
{
    const u8 paquete[5] = {SYS_PACKET_TYPE, apretado};
    if (!Viewers_WebAllowed(w->v, paquete, sizeof(paquete)))
        w->home = false;
    else if (apretado != w->home || (apretado && AhoraMs() - w->homeMs >= 250)) // HOME lets go by itself unless it is repeated
    {
        Viewers_WebInput(w->v, paquete, sizeof(paquete));
        w->home = apretado;
        w->homeMs = AhoraMs();
    }
}
static void Botones(Web *w, const u8 *d, size_t n)
{
    u32 marca, orden;
    u64 turno, teclas;
    u16 x, y;
    if (n != 48)
        return;
    memcpy(&marca, d, 4);
    memcpy(&turno, d + 8, 8);
    memcpy(&orden, d + 16, 4);
    memcpy(&teclas, d + 20, 8);
    memcpy(&x, d + 38, 2);
    memcpy(&y, d + 40, 2);
    if (marca != 0x3149584E || d[4] != 1 || d[5] || d[6] != 48 || d[7] || turno != 1 || teclas > 0xffff || d[36] > 1 || d[37] > 1 || x > 1279 || y > 719)
        return;
    if (w->manda && (s32)(orden - w->orden) <= 0) // an older one that came late
        return;
    w->manda = true;
    w->orden = orden;
    w->oido = AhoraMs();
    u8 pad[17] = {CTRL_PACKET_TYPE}, toque[5] = {d[37]};
    memcpy(pad + 1, d + 20, 16);
    if (d[37])
        memcpy(toque + 1, d + 38, 4);
    Aplica(w, w->pad, pad, sizeof(pad));
    Boton(w, d[36]);
    Aplica(w, w->toque, toque, sizeof(toque));
}
static void Mensaje(void *ctx, RtcCanal canal, const u8 *d, size_t n)
{
    if (canal == Canal_Home)
        Home(ctx, d, n);
    else if (canal == Canal_Input)
        Botones(ctx, d, n);
}

// ================================================================ opening
static void Oye(Web *w)
{
    for (int i = 0; i < 64; i++)
    {
        u8 b[1600];
        struct sockaddr_in de = {0};
        socklen_t largo = sizeof(de);
        const ssize_t n = bsdRecvFrom(w->s, b, sizeof(b), MSG_DONTWAIT, (struct sockaddr *)&de, &largo);
        if (n < 0)
            return;
        Rtc_Llega(&w->p, &de, b, (size_t)n, AhoraMs());
    }
}
bool DirectoWeb_Abre(Viewer *v, int s)
{
    Web *w = calloc(1, sizeof(*w));
    if (w)
    {
        w->v = v;
        w->s = s;
        w->pad[0] = CTRL_PACKET_TYPE;
        w->p.ctx = w;
        w->p.manda = Manda;
        w->p.mensaje = Mensaje;
        w->p.imagenEntera = ImagenEntera;
        w->p.estorbo = Estorbo;
    }
    if (!w || !Rtc_Abre(&w->p))
    {
        free(w);
        SocketClose(&s);
        return false;
    }
    g_webs[Viewers_Slot(v)] = w;
    return true;
}
void DirectoWeb_Espera(int slot, const OfertaWeb *o)
{
    Rtc_Espera(&g_webs[slot]->p, o->huella, o->ptV, o->ptA, o->tiempo);
}
void DirectoWeb_Datos(int slot, char texto[WEB_DATOS_MAX])
{
    const RtcPeer *p = &g_webs[slot]->p;
    u8 h[32];
    char huella[65];
    Rtc_Huella(h);
    Hex(h, sizeof(h), huella);
    npf_snprintf(texto, WEB_DATOS_MAX, ",\"u\":\"%s\",\"p\":\"%s\",\"f\":\"%s\"", p->ufrag, p->pwd, huella);
}
void DirectoWeb_Toca(int slot, u32 ip, u16 puerto)
{
    // A STUN "indication": it asks for nothing, and the browser ignores it.
    u8 toque[20] = {0, 0x11, 0, 0, 0x21, 0x12, 0xa4, 0x42};
    struct sockaddr_in a = {0};
    randomGet(toque + 8, 12);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = ip;
    a.sin_port = htons(puerto);
    bsdSendTo(g_webs[slot]->s, toque, sizeof(toque), MSG_DONTWAIT, (struct sockaddr *)&a, sizeof(a));
}
bool DirectoWeb_Paso(int slot)
{
    Web *w = g_webs[slot];
    Oye(w);
    const u64 ms = AhoraMs();
    Rtc_Cuida(&w->p, ms);
    // A connection that started and did not finish: another of the page's may.
    if (Rtc_Acabo(&w->p) || (w->p.path && !Rtc_Dentro(&w->p) && ms - w->p.desde > 6000))
        Rtc_Espera(&w->p, w->p.rfp, w->p.ptV, w->p.ptA, w->p.ext);
    return Rtc_Dentro(&w->p);
}
bool DirectoWeb_Llamo(int slot)
{
    return g_webs[slot]->p.oido != 0;
}
struct sockaddr_in DirectoWeb_Lejos(int slot)
{
    const struct sockaddr_in nadie = {0};
    return g_webs[slot] ? g_webs[slot]->p.to : nadie;
}
bool DirectoWeb_EnCasa(int slot)
{
    const u32 ip = ntohl(DirectoWeb_Lejos(slot).sin_addr.s_addr);
    return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8;
}
void DirectoWeb_Cierra(int slot)
{
    Web *w = g_webs[slot];
    if (!w)
        return;
    g_webs[slot] = NULL;
    SocketClose(&w->s);
    Rtc_Cierra(&w->p);
    memset(w, 0, sizeof(*w)); // its keys
    free(w);
}

// ================================================================ the session
static u32 Marca(Reloj *r, u64 us, u32 porMs)
{
    if (!r->hay || us < r->ultimo) // the first one, or the capture started again
    {
        r->hay = true;
        r->origen = us;
        r->base = r->sigue;
    }
    r->ultimo = us;
    return r->base + (u32)((us - r->origen) * porMs / 1000);
}
static void Fichas(Web *w)
{
    const u64 us = AhoraUs();
    w->fichas += (s64)(us - w->fichasUs) * (w->ritmo / 8);
    if (w->fichas > (s64)w->rafaga * 1000000)
        w->fichas = (s64)w->rafaga * 1000000;
    w->fichasUs = us;
}
static void MandaSonido(Web *w)
{
    const u8 *cable;
    u32 n;
    PacketHeader h;
    if (!Viewers_NextAudio(w->v, &cable, &n)) // 20 ms each
        return;
    memcpy(&h, cable, sizeof(h));
    if (!(h.MetaData & PacketMeta_Audio_Opus)) // no memory for the encoder: it plays without sound
        return;
    // The blocks follow one another; only a real gap (the game was closed) moves the clock.
    const u32 ts = Marca(&w->sonido, h.Timestamp, 48);
    if ((u32)(ts - w->sonido.sigue) < 0x80000000 && ts - w->sonido.sigue > 4800)
        w->sonido.sigue = ts;
    Rtc_Sonido(&w->p, cable + sizeof(h), n - (u32)sizeof(h), w->sonido.sigue, AhoraMs(), AhoraUs());
    w->sonido.sigue += 960;
}
static void EmpiezaImagen(Web *w, const u8 *cable, u32 n)
{
    PacketHeader h;
    memcpy(&h, cable, sizeof(h));
    const bool entera = n > 60000 || CaptureVideoHasIdr(cable + sizeof(h), n - (u32)sizeof(h));
    if (w->casa)
        w->ritmo = entera ? RITMO_CASA_ENTERA : RITMO_CASA;
    else
    {
        const u32 cabe = w->calidad.target_bps / 2 * 5;
        w->ritmo = (cabe < RITMO_FUERA ? cabe : RITMO_FUERA) * (entera ? RITMO_FUERA_ENTERA / RITMO_FUERA : 1);
    }
    const u32 ts = Marca(&w->video, h.Timestamp, 90);
    w->video.sigue = ts + 1500;
    Rtc_Imagen(&w->p, cable + sizeof(h), n - (u32)sizeof(h), ts, AhoraMs());
}
// What the page is told, and what it stops telling.
static void Conversa(Web *w, u64 ms)
{
    if (!w->ofrecido)
    {
        // The page answers with its name, and with its key if the browser keeps one (net/device_key.h).
        u8 reto[DK_CHALLENGE_BYTES];
        char texto[3 + 2 * DK_CHALLENGE_BYTES + 1] = "k1,";
        randomGet(reto, sizeof(reto));
        Hex(reto, sizeof(reto), texto + 3);
        if (Rtc_Avisa(&w->p, Canal_Home, texto, ms))
        {
            Viewers_SetChallenge(w->v, reto);
            w->ofrecido = true;
        }
    }
    if (!w->manda && ms - w->avisoMs >= 500 && Rtc_Avisa(&w->p, Canal_Input, "control:1", ms))
        w->avisoMs = ms;
    if (w->manda && ms - w->oido > SUELTA_MS)
    {
        static const u8 suelto[17] = {CTRL_PACKET_TYPE}, sinDedo[5] = {0};
        Aplica(w, w->pad, suelto, sizeof(suelto));
        Boton(w, false);
        Aplica(w, w->toque, sinDedo, sizeof(sinDedo));
    }
}
void DirectoWeb_Sesion(Viewer *v, int socket)
{
    Web *w = g_webs[Viewers_Slot(v)];
    const bool casa = w->casa = DirectoWeb_EnCasa(Viewers_Slot(v));
    const char *fin = "its connection was closed";
    const u64 desde = AhoraMs();
    const bool echado = Viewers_OriginRefused(socket); // kicked a moment ago
    UqReset(&w->calidad);
    if (!casa)
        w->calidad.target_bps = EMPIEZA_FUERA;
    w->menor = w->calidad.target_bps;
    w->ritmo = casa ? RITMO_CASA : RITMO_FUERA;
    w->rafaga = casa ? RAFAGA_CASA : RAFAGA_FUERA;
    w->fichasUs = AhoraUs();
    w->medidoMs = desde;
    if (!echado)
    {
        Viewers_Attach(v, socket, true, 0, true); // which asks for a complete picture
        Viewers_WebTarget(v, w->calidad.target_bps);
    }
    while (!echado)
    {
        Oye(w);
        const u64 ms = AhoraMs(); // after it, so that nothing it notes is later than this
        Rtc_Cuida(&w->p, ms);
        if (Rtc_Acabo(&w->p))
            break;
        if (w->adios)
        {
            fin = "it left";
            break;
        }
        if (ms - w->p.oido > SILENCIO_MS)
        {
            fin = "it went silent";
            break;
        }
        Conversa(w, ms);
        if (!Viewers_WebService(v))
        {
            fin = "the console ended it";
            break;
        }
        if (Viewers_StreamStale())
        {
            fin = "there was no picture to send";
            break;
        }
        if (ms - w->medidoMs >= 1000)
        {
            w->van = (u32)((w->bytes - w->bytesAntes) * 8000 / (ms - w->medidoMs));
            w->bytesAntes = w->bytes;
            w->medidoMs = ms;
        }
        MandaSonido(w);
        if (!w->p.au)
        {
            const u8 *cable;
            u32 n;
            if (!Viewers_NextVideo(v, &cable, &n, 2)) // it wakes up with the picture
                continue;
            EmpiezaImagen(w, cable, n);
        }
        for (Fichas(w); w->p.au && w->fichas > 0;)
            if (!Rtc_Sigue(&w->p, AhoraUs()))
                break;
        if (!w->p.au)
            Viewers_WebVideoSent(v);
        else
            svcSleepThread(1000000);
    }
    // The page learns it at once instead of waiting for a silence. One that has just come in still has to open its channels.
    for (u64 hasta = AhoraMs() + (echado ? 2000 : 600), dicho = 0; Rtc_Dentro(&w->p) && !w->adios && AhoraMs() < hasta; svcSleepThread(5000000))
    {
        Oye(w);
        Rtc_Cuida(&w->p, AhoraMs());
        if (!dicho)
            dicho = Rtc_Avisa(&w->p, Canal_Home, "bye", AhoraMs());
        else if (Rtc_AvisosListos(&w->p))
            break;
    }
    w->p.au = NULL; // that picture is the viewer's, and it goes now
    if (!echado)
        Viewers_Detach(v);
    Rtc_Adios(&w->p);
    NetworkSupportLine("browser: guest gone, %s (%u s, %u packets, asked again %u, sent again %u, too late %u, whole pictures %u, lowest %u kbps)",
                       echado ? "kicked a moment ago" : fin, (unsigned)((AhoraMs() - desde) / 1000), (unsigned)w->p.pktsV, (unsigned)w->p.nNack,
                       (unsigned)w->p.nResent, (unsigned)w->p.nLost, (unsigned)w->p.nPli, (unsigned)(w->menor / 1000));
}
