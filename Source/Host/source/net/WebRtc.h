// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#pragma once
// The least WebRTC that Chrome and Safari accept, for one guest of the console: ICE (the light half that only answers), DTLS 1.2, SRTP
// with repeats, and the data channels the page opens. It has no thread, no socket and no clock of its own: modes/DirectoWeb.c gives it
// what arrives, and it hands back what has to be sent.
//
// Nobody gets in without the code: the credentials and the guest's certificate travel in the sealed letters (modes/Directo.c), and a
// packet that does not prove them is dropped.
#include <switch.h>
#include <netinet/in.h>

#define RTC_MTU 1200     // of a picture's packet, header included
#define RTC_SELLO 10     // what SRTP adds
#define RTC_REMOTOS 8    // addresses that proved the password and may start the session
#define RTC_AVISOS 4     // messages of ours that the page has not confirmed yet
#define RTC_AVISO_MAX 72
#define RTC_MUCHOS 60    // packets missed at once from which a complete picture is better
#define RTC_ANILLO 256   // packets kept for repeats: a third of a second of the best picture. Fewer when there is no memory for them

typedef enum
{
    Canal_Otro,
    Canal_Home,  // names, keys and goodbyes
    Canal_Input, // buttons
    Canal_Total
} RtcCanal;

typedef struct
{
    u8 ek[16], salt[14], ak[20];
} RtcLlaves;
typedef struct
{
    u16 len, seq;
    u32 salio; // when it was last sent
    u8 d[RTC_MTU + RTC_SELLO];
} RtcPaquete;

typedef struct
{
    void *ctx;
    void (*manda)(void *ctx, const struct sockaddr_in *to, const void *d, size_t n);
    void (*mensaje)(void *ctx, RtcCanal canal, const u8 *d, size_t n);
    bool (*imagenEntera)(void *ctx); // the guest cannot go on without a complete picture. True = one was asked for
    void (*estorbo)(void *ctx, u8 perdida, u32 cabe); // lost in the last second (of 256), or the bits per second that fit; the other is 0

    // ICE
    char ufrag[9], pwd[25];
    struct
    {
        u32 ip;
        u16 puerto;
        char ufrag[33];
    } remoto[RTC_REMOTOS];
    u32 remotoVan;
    char rufrag[33]; // of the connection that started the session: from then on only that one counts
    struct sockaddr_in to;
    bool path;
    u64 oido; // last time something authentic arrived

    // DTLS 1.2, as the server
    int state; // 0 hello, 1 waiting for the guest's key, 2 waiting for its Finished, 3 up, -1 over
    u8 rfp[32];
    u8 cr[32], sr[32], master[48], ck[16], sk[16], civ[4], siv[4];
    u8 eph[32], peerPub[65];
    u8 transcript[256]; // the running SHA-256 (mbedtls_sha256_context)
    bool ems, ccs, certOk, probado;
    u16 rxMsg, txMsg;
    u64 txSeq[2], rxTop, rxMask;
    u8 hs[4096];
    u32 hsHave;
    u8 flight[1400];
    u32 flightCuts[3], flightRecords;
    u64 flightAt, desde;
    u32 flightWait;

    // SRTP
    RtcLlaves rtp, rtcpOut, rtcpIn;
    u32 rtcpIndex;
    struct
    {
        u32 ssrc, top;
    } fuentes[4];
    u8 ptV, ptA, ext; // ext: the number of the header extension with the time of sending, 0 = none
    u32 ssrcV, ssrcA, rocV, rocA, pktsV, bytesV, pktsA, bytesA, tsV, tsA;
    u16 seqV, seqA;
    u64 srAt, atV, atA;
    u32 vuelta;      // milliseconds a packet takes to go and come back, from the guest's reports
    u64 rrAt; // its last report that was counted: when, up to which packet, how many missing in all
    u32 rrAlto;
    s32 rrFaltan;
    u16 desdeRepite; // earlier packets are not sent again: a complete picture makes them useless
    bool hayDesde;
    RtcPaquete *anillo;
    u32 anilloN;

    // the picture being sent
    const u8 *au;
    u32 auN, nal, nalFin, auSigue;
    u8 nalCab;
    bool nalPartida;

    // SCTP
    bool sctp;
    u32 myTag, peerTag, cumTsn, txTsn;
    u64 gaps;
    u16 stream[Canal_Total];
    bool abierto[Canal_Total];
    struct
    {
        u32 tsn, ppid, len;
        u16 stream;
        u8 flags, d[RTC_AVISO_MAX];
        u64 at;
    } aviso[RTC_AVISOS];

    // what happened, for the log
    u32 nNack, nResent, nLost, nPli, nBad;
} RtcPeer;

// Everything that needs a time takes it in milliseconds of the console's own counter.

// `ctx` and the four calls must be set, and everything else zero. Makes the credentials, which last as long as the peer.
bool Rtc_Abre(RtcPeer *p);
void Rtc_Cierra(RtcPeer *p); // frees its memory
void Rtc_Huella(u8 out[32]); // of our certificate
// Starts waiting for a guest with this certificate. Again = the page tried again: the earlier attempt no longer counts.
void Rtc_Espera(RtcPeer *p, const u8 huella[32], u8 ptV, u8 ptA, u8 ext);
static inline bool Rtc_Dentro(const RtcPeer *p)
{
    return p->state == 3;
}
static inline bool Rtc_Acabo(const RtcPeer *p)
{
    return p->state < 0;
}
void Rtc_Llega(RtcPeer *p, const struct sockaddr_in *from, u8 *d, size_t n, u64 now); // `d` is opened in place
void Rtc_Cuida(RtcPeer *p, u64 now);                                                 // to be called often: repeats and reports
// One picture (H.264 with start codes), packet by packet. `annexb` must stay where it is until Rtc_Sigue says it is over.
void Rtc_Imagen(RtcPeer *p, const u8 *annexb, u32 n, u32 ts90k, u64 now);
bool Rtc_Sigue(RtcPeer *p, u64 nowUs); // sends the next packet; false = there are no more
void Rtc_Sonido(RtcPeer *p, const u8 *opus, u32 n, u32 ts48k, u64 now, u64 nowUs);
bool Rtc_Avisa(RtcPeer *p, RtcCanal canal, const char *texto, u64 now); // false: that channel is not open, or too many are waiting
bool Rtc_AvisosListos(const RtcPeer *p);                                // the page has all of them
void Rtc_Adios(RtcPeer *p);                                             // ends the encrypted session, so the browser notices at once
