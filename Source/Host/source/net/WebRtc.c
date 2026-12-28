// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#include "WebRtc.h"
#include "WebRtcCifra.h"
#include "../modes/modes.h"

#include <arpa/inet.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <mbedtls/ecdh.h>
#include <mbedtls/ecdsa.h>
#include <mbedtls/ecp.h>
#include <mbedtls/sha256.h>
#include <mbedtls/version.h>
#if MBEDTLS_VERSION_NUMBER >= 0x02070000 && MBEDTLS_VERSION_MAJOR < 3
#define mbedtls_sha256_starts mbedtls_sha256_starts_ret
#define mbedtls_sha256_update mbedtls_sha256_update_ret
#define mbedtls_sha256_finish mbedtls_sha256_finish_ret
#define mbedtls_sha256 mbedtls_sha256_ret
#endif

static void W16(u8 *p, u32 v)
{
    p[0] = (u8)(v >> 8), p[1] = (u8)v;
}
static void W24(u8 *p, u32 v)
{
    p[0] = (u8)(v >> 16), p[1] = (u8)(v >> 8), p[2] = (u8)v;
}
static void W32(u8 *p, u32 v)
{
    W16(p, v >> 16);
    W16(p + 2, v);
}
static u32 R16(const u8 *p)
{
    return (u32)p[0] << 8 | p[1];
}
static u32 R24(const u8 *p)
{
    return (u32)p[0] << 16 | (u32)p[1] << 8 | p[2];
}
static u32 R32(const u8 *p)
{
    return R16(p) << 16 | R16(p + 2);
}
static u32 Hasta4(u32 n)
{
    return (n + 3) & ~3u;
}
static bool Igual(const u8 *a, const u8 *b, size_t n)
{
    u8 x = 0;
    while (n--)
        x |= *a++ ^ *b++;
    return x == 0;
}
static int Azar(void *nada, unsigned char *d, size_t n)
{
    (void)nada;
    randomGet(d, n);
    return 0;
}

// ================================================================ hashes
static void HmacSha1(const void *llave, size_t nl, const void *a, size_t na, const void *b, size_t nb, u8 out[20])
{
    u8 borde[64] = {0}, dentro[20];
    memcpy(borde, llave, nl < 64 ? nl : 64);
    for (int i = 0; i < 64; i++)
        borde[i] ^= 0x36;
    Rtc_Sha1(borde, 64, a, na, b, nb, dentro);
    for (int i = 0; i < 64; i++)
        borde[i] ^= 0x36 ^ 0x5c;
    Rtc_Sha1(borde, 64, dentro, 20, NULL, 0, out);
}
static void HmacSha256(const u8 *llave, size_t nl, const u8 *a, size_t na, const u8 *b, size_t nb, u8 out[32])
{
    u8 borde[64] = {0}, dentro[32];
    mbedtls_sha256_context c;
    memcpy(borde, llave, nl < 64 ? nl : 64);
    for (int i = 0; i < 64; i++)
        borde[i] ^= 0x36;
    mbedtls_sha256_init(&c);
    mbedtls_sha256_starts(&c, 0);
    mbedtls_sha256_update(&c, borde, 64);
    mbedtls_sha256_update(&c, a, na);
    if (nb)
        mbedtls_sha256_update(&c, b, nb);
    mbedtls_sha256_finish(&c, dentro);
    for (int i = 0; i < 64; i++)
        borde[i] ^= 0x36 ^ 0x5c;
    mbedtls_sha256_starts(&c, 0);
    mbedtls_sha256_update(&c, borde, 64);
    mbedtls_sha256_update(&c, dentro, 32);
    mbedtls_sha256_finish(&c, out);
    mbedtls_sha256_free(&c);
}
// TLS 1.2's PRF. Every label and seed used here fits in 96 bytes.
static void Prf(const u8 *llave, size_t nl, const char *nombre, const u8 *s1, size_t n1, const u8 *s2, size_t n2, u8 *out, size_t n)
{
    u8 semilla[96], a[32], h[32];
    size_t ns = strlen(nombre);
    memcpy(semilla, nombre, ns);
    memcpy(semilla + ns, s1, n1);
    ns += n1;
    if (n2)
        memcpy(semilla + ns, s2, n2);
    ns += n2;
    HmacSha256(llave, nl, semilla, ns, NULL, 0, a);
    while (n)
    {
        const size_t toma = n < 32 ? n : 32;
        HmacSha256(llave, nl, a, 32, semilla, ns, h);
        memcpy(out, h, toma);
        out += toma, n -= toma;
        HmacSha256(llave, nl, a, 32, NULL, 0, h);
        memcpy(a, h, 32);
    }
}

// ================================================================ our key and certificate
// Made once, at the first guest, and never written down. The group remembers tables as it is used, so one handshake at a time.
static Mutex g_ec;
static bool g_hecho;
static mbedtls_ecp_group g_grupo;
static mbedtls_mpi g_secreta;
static u8 g_cert[400];
static size_t g_certN;

// g_ec must be held. A signature in DER, up to 72 bytes; 0 = it could not be made.
static size_t Firma(const u8 hash[32], u8 *der)
{
    mbedtls_mpi r, s;
    u8 b[64];
    size_t at = 2;
    mbedtls_mpi_init(&r);
    mbedtls_mpi_init(&s);
    const bool bien = mbedtls_ecdsa_sign(&g_grupo, &r, &s, &g_secreta, hash, 32, Azar, NULL) == 0 && mbedtls_mpi_write_binary(&r, b, 32) == 0 &&
                      mbedtls_mpi_write_binary(&s, b + 32, 32) == 0;
    mbedtls_mpi_free(&r);
    mbedtls_mpi_free(&s);
    if (!bien)
        return 0;
    for (int i = 0; i < 2; i++)
    {
        const u8 *v = b + i * 32;
        size_t n = 32;
        while (n > 1 && !*v)
            v++, n--;
        der[at++] = 2;
        der[at++] = (u8)(n + (*v >> 7));
        if (*v >> 7)
            der[at++] = 0;
        memcpy(der + at, v, n);
        at += n;
    }
    der[0] = 0x30;
    der[1] = (u8)(at - 2);
    return at;
}
static size_t Pon(u8 *d, size_t at, const void *que, size_t n)
{
    memcpy(d + at, que, n);
    return at + n;
}
// g_ec must be held.
static bool HazCertificado(void)
{
    // A self-signed certificate, the same for everybody but for its key: version 3, a serial number, ecdsa-with-SHA256, name "oqb", valid
    // from 2024 to 2049 (nobody looks at it: what counts is its fingerprint, which goes in the letter).
    static const u8 Cabeza[] = {0xa0, 3, 2, 1, 2, 2, 8}, Modo[] = {0x30, 10, 6, 8, 0x2a, 0x86, 0x48, 0xce, 0x3d, 4, 3, 2},
                    Nombre[] = {0x30, 14, 0x31, 12, 0x30, 10, 6, 3, 0x55, 4, 3, 0x0c, 3, 'o', 'q', 'b'},
                    Clave[] = {0x30, 0x59, 0x30, 0x13, 6, 7, 0x2a, 0x86, 0x48, 0xce, 0x3d, 2, 1, 6, 8, 0x2a, 0x86, 0x48, 0xce, 0x3d, 3, 1, 7, 3, 0x42, 0};
    static const char Fechas[] = "\x30\x1e\x17\x0d"
                                 "240101000000Z"
                                 "\x17\x0d"
                                 "490101000000Z";
    mbedtls_ecp_point q;
    u8 t[260], h[32], firma[80], *c = g_cert + 4;
    size_t n = 0, np = 0, at = 0;
    if (g_hecho)
        return true;
    mbedtls_ecp_group_init(&g_grupo);
    mbedtls_mpi_init(&g_secreta);
    mbedtls_ecp_point_init(&q);
    bool bien = mbedtls_ecp_group_load(&g_grupo, MBEDTLS_ECP_DP_SECP256R1) == 0 && mbedtls_ecp_gen_keypair(&g_grupo, &g_secreta, &q, Azar, NULL) == 0;
    if (bien)
    {
        n = Pon(t, n, Cabeza, sizeof(Cabeza));
        randomGet(t + n, 8);
        t[n] = (t[n] & 0x7f) | 1;
        n = Pon(t, n + 8, Modo, sizeof(Modo));
        n = Pon(t, n, Nombre, sizeof(Nombre));
        n = Pon(t, n, Fechas, sizeof(Fechas) - 1);
        n = Pon(t, n, Nombre, sizeof(Nombre));
        n = Pon(t, n, Clave, sizeof(Clave));
        bien = mbedtls_ecp_point_write_binary(&g_grupo, &q, MBEDTLS_ECP_PF_UNCOMPRESSED, &np, t + n, 65) == 0 && np == 65;
        n += 65;
    }
    mbedtls_ecp_point_free(&q);
    if (bien)
    {
        c[at++] = 0x30, c[at++] = 0x81, c[at++] = (u8)n;
        at = Pon(c, at, t, n);
        mbedtls_sha256(c, at, h, 0);
        at = Pon(c, at, Modo, sizeof(Modo));
        const size_t ns = Firma(h, firma);
        bien = ns != 0;
        c[at++] = 3, c[at++] = (u8)(ns + 1), c[at++] = 0;
        at = Pon(c, at, firma, ns);
        g_cert[0] = 0x30, g_cert[1] = 0x82;
        W16(g_cert + 2, (u32)at);
        g_certN = at + 4;
    }
    if (!bien)
    {
        mbedtls_mpi_free(&g_secreta);
        mbedtls_ecp_group_free(&g_grupo);
    }
    return g_hecho = bien;
}
void Rtc_Huella(u8 out[32])
{
    mbedtls_sha256(g_cert, g_certN, out, 0);
}

// ================================================================ ICE
static u32 g_crc[256], g_crcc[256]; // of STUN, and of SCTP
static void Tablas(void)            // g_ec must be held
{
    if (g_crc[1])
        return;
    for (u32 i = 0; i < 256; i++)
    {
        u32 a = i, b = i;
        for (int k = 0; k < 8; k++)
        {
            a = a & 1 ? a >> 1 ^ 0xEDB88320 : a >> 1;
            b = b & 1 ? b >> 1 ^ 0x82F63B78 : b >> 1;
        }
        g_crc[i] = a;
        g_crcc[i] = b;
    }
}
static u32 Crc(const u32 *t, const u8 *d, size_t n)
{
    u32 c = ~0u;
    while (n--)
        c = c >> 8 ^ t[(c ^ *d++) & 255];
    return ~c;
}
static int Remoto(const RtcPeer *p, const struct sockaddr_in *de)
{
    for (int i = 0; i < RTC_REMOTOS; i++)
        if (p->remoto[i].ufrag[0] && p->remoto[i].ip == de->sin_addr.s_addr && p->remoto[i].puerto == de->sin_port)
            return i;
    return -1;
}
// A check from the browser. One that proves the password we sent in the letter is answered, and its address may speak from then on.
static void Stun(RtcPeer *p, const struct sockaddr_in *de, u8 *d, size_t n, u64 now)
{
    if (R16(d) != 1)
        return;
    bool sello = false, elige = false;
    char suyo[sizeof(p->rufrag)] = "";
    const size_t fin = 20 + R16(d + 2), mio = strlen(p->ufrag);
    if (fin > n)
        return;
    for (size_t i = 20; i + 4 <= fin;)
    {
        const u32 tipo = R16(d + i), l = R16(d + i + 2);
        const u8 *a = d + i + 4;
        if (i + 4 + l > fin)
            return;
        if (tipo == 6 && l > mio + 1 && l - mio - 1 < sizeof(suyo) && !memcmp(a, p->ufrag, mio) && a[mio] == ':' && !memchr(a, 0, l))
        {
            memcpy(suyo, a + mio + 1, l - mio - 1);
            suyo[l - mio - 1] = 0;
        }
        if (tipo == 0x25)
            elige = true;
        if (tipo == 8 && l == 20)
        {
            u8 h[20], largo[2] = {d[2], d[3]};
            W16(d + 2, (u32)i - 20 + 24);
            HmacSha1(p->pwd, strlen(p->pwd), d, i, NULL, 0, h);
            d[2] = largo[0], d[3] = largo[1];
            sello = Igual(h, a, 20);
            break; // what comes after it is not protected
        }
        i += 4 + Hasta4(l);
    }
    if (!sello || !suyo[0])
    {
        p->nBad++;
        return;
    }
    // The page may have opened many connections; once one of them has started the session the others are left to end.
    if (p->path && strcmp(suyo, p->rufrag) != 0)
        return;
    const int ya = Remoto(p, de);
    const u32 k = ya >= 0 ? (u32)ya : p->remotoVan++ % RTC_REMOTOS;
    p->remoto[k].ip = de->sin_addr.s_addr;
    p->remoto[k].puerto = de->sin_port;
    memcpy(p->remoto[k].ufrag, suyo, sizeof(suyo));
    u8 r[64];
    W16(r, 0x101);
    memcpy(r + 4, d + 4, 16);
    W16(r + 20, 0x20), W16(r + 22, 8);
    r[24] = 0, r[25] = 1;
    W16(r + 26, ntohs(de->sin_port) ^ 0x2112);
    W32(r + 28, ntohl(de->sin_addr.s_addr) ^ 0x2112A442);
    W16(r + 2, 12 + 24);
    W16(r + 32, 8), W16(r + 34, 20);
    HmacSha1(p->pwd, strlen(p->pwd), r, 32, NULL, 0, r + 36);
    W16(r + 2, 12 + 24 + 8);
    W16(r + 56, 0x8028), W16(r + 58, 4);
    W32(r + 60, Crc(g_crc, r, 56) ^ 0x5354554e);
    p->manda(p->ctx, de, r, 64);
    p->oido = now;
    if (p->path && elige)
        p->to = *de; // the browser moved to another way, or its router gave it another port
}

// ================================================================ DTLS
static mbedtls_sha256_context *Tr(RtcPeer *p)
{
    _Static_assert(sizeof(mbedtls_sha256_context) <= sizeof(p->transcript), "the running hash does not fit");
    return (mbedtls_sha256_context *)(void *)p->transcript;
}
static void TrHash(RtcPeer *p, u8 h[32])
{
    mbedtls_sha256_context c;
    mbedtls_sha256_init(&c);
    mbedtls_sha256_clone(&c, Tr(p));
    mbedtls_sha256_finish(&c, h);
    mbedtls_sha256_free(&c);
}
static void Mal(RtcPeer *p, const char *porque)
{
    NetworkSupportLine("browser: %s", porque);
    p->state = -1;
}
// A record with the session's keys: header 13, counter 8, `n`, seal 16.
static size_t Sella(RtcPeer *p, u8 tipo, const u8 *d, size_t n, u8 *o)
{
    u8 nonce[12], extra[13];
    o[0] = tipo, o[1] = 0xfe, o[2] = 0xfd;
    W16(o + 3, 1);
    W16(o + 5, (u32)(p->txSeq[1] >> 32));
    W32(o + 7, (u32)p->txSeq[1]);
    p->txSeq[1]++;
    W16(o + 11, (u32)n + 24);
    memcpy(nonce, p->siv, 4);
    memcpy(nonce + 4, o + 3, 8);
    memcpy(o + 13, o + 3, 8);
    memcpy(extra, o + 3, 8);
    extra[8] = tipo, extra[9] = 0xfe, extra[10] = 0xfd;
    W16(extra + 11, (u32)n);
    Rtc_GcmSella(p->sk, nonce, extra, 13, d, n, o + 21, o + 21 + n);
    return n + 37;
}
static void MandaVuelo(RtcPeer *p, u64 now)
{
    size_t at = 0;
    for (u32 i = 0; i < p->flightRecords; i++)
    {
        p->manda(p->ctx, &p->to, p->flight + at, p->flightCuts[i] - at);
        at = p->flightCuts[i];
    }
    p->flightAt = now + p->flightWait;
}
// Record and handshake headers of a message of the first flight; returns where its body goes.
static u8 *Mensaje(RtcPeer *p, u8 *o, u8 tipo, size_t n)
{
    o[0] = 22, o[1] = 0xfe, o[2] = 0xfd;
    W16(o + 3, 0), W16(o + 5, 0);
    W32(o + 7, (u32)p->txSeq[0]++);
    W16(o + 11, (u32)n + 12);
    o[13] = tipo;
    W24(o + 14, (u32)n);
    W16(o + 17, p->txMsg++);
    W24(o + 19, 0);
    W24(o + 22, (u32)n);
    return o + 25;
}
static u8 *Cuenta(RtcPeer *p, u8 *o, size_t n) // the message is complete: into the transcript; returns where the next one goes
{
    mbedtls_sha256_update(Tr(p), o + 13, 12 + n);
    return o + 25 + n;
}
// The browser's hello has to offer what we speak. Then our certificate, a key of one use, and the request for its certificate.
static bool Saluda(RtcPeer *p, const u8 *hola, size_t n, u64 now)
{
    if (n < 38)
        return false;
    memcpy(p->cr, hola + 2, 32);
    size_t i = 34;
    i += 1 + hola[i]; // session
    if (i >= n)
        return false;
    i += 1 + hola[i]; // cookie
    if (i + 2 > n)
        return false;
    bool suite = false, renego = false, srtp = false, curva = false;
    const size_t suites = R16(hola + i);
    i += 2;
    if (i + suites + 1 > n)
        return false;
    for (size_t k = 0; k + 1 < suites; k += 2)
    {
        suite |= R16(hola + i + k) == 0xC02B; // ECDHE-ECDSA-AES128-GCM-SHA256
        renego |= R16(hola + i + k) == 0x00FF;
    }
    i += suites;
    i += 1 + hola[i];
    if (i + 2 > n)
        return false;
    const size_t fin = i + 2 + R16(hola + i);
    i += 2;
    if (fin > n)
        return false;
    p->ems = false;
    while (i + 4 <= fin)
    {
        const u32 tipo = R16(hola + i), l = R16(hola + i + 2);
        const u8 *e = hola + i + 4;
        if (i + 4 + l > fin)
            return false;
        p->ems |= tipo == 0x17;
        renego |= tipo == 0xff01;
        if (tipo == 14 && l >= 2) // SRTP profiles: AES128-CM-SHA1-80
            for (u32 j = 2; j + 1 < l && j < 2 + R16(e); j += 2)
                srtp |= R16(e + j) == 1;
        if (tipo == 10 && l >= 2) // P-256
            for (u32 j = 2; j + 1 < l; j += 2)
                curva |= R16(e + j) == 23;
        i += 4 + l;
    }
    if (!suite || !srtp || !curva)
        return false;

    mbedtls_mpi d;
    mbedtls_ecp_point q;
    u8 pub[65], firma[80], h[32];
    size_t np = 0;
    mbedtls_mpi_init(&d);
    mbedtls_ecp_point_init(&q);
    const bool bien = mbedtls_ecp_gen_keypair(&g_grupo, &d, &q, Azar, NULL) == 0 &&
                      mbedtls_ecp_point_write_binary(&g_grupo, &q, MBEDTLS_ECP_PF_UNCOMPRESSED, &np, pub, 65) == 0 &&
                      mbedtls_mpi_write_binary(&d, p->eph, 32) == 0;
    mbedtls_mpi_free(&d);
    mbedtls_ecp_point_free(&q);
    if (!bien)
        return false;
    randomGet(p->sr, 32);

    u8 *o = p->flight, *b;
    p->flightRecords = 0;
    // ServerHello
    b = Mensaje(p, o, 2, 0);
    size_t k = 0;
    b[k++] = 0xfe, b[k++] = 0xfd;
    memcpy(b + k, p->sr, 32);
    k += 32;
    b[k++] = 0;
    W16(b + k, 0xC02B);
    k += 2;
    b[k++] = 0;
    const size_t extras = k;
    k += 2;
    if (renego)
    {
        W16(b + k, 0xff01), W16(b + k + 2, 1);
        b[k + 4] = 0;
        k += 5;
    }
    if (p->ems)
    {
        W32(b + k, 0x00170000);
        k += 4;
    }
    W16(b + k, 14), W16(b + k + 2, 5), W16(b + k + 4, 2), W16(b + k + 6, 1);
    b[k + 8] = 0;
    k += 9;
    W16(b + k, 11), W16(b + k + 2, 2);
    b[k + 4] = 1, b[k + 5] = 0;
    k += 6;
    W16(b + extras, (u32)(k - extras - 2));
    W16(o + 11, (u32)k + 12);
    W24(o + 14, (u32)k);
    W24(o + 22, (u32)k);
    o = Cuenta(p, o, k);
    // Certificate
    k = g_certN + 6;
    b = Mensaje(p, o, 11, k);
    W24(b, (u32)g_certN + 3);
    W24(b + 3, (u32)g_certN);
    memcpy(b + 6, g_cert, g_certN);
    o = Cuenta(p, o, k);
    p->flightCuts[p->flightRecords++] = (u32)(o - p->flight);
    // ServerKeyExchange: the key of one use, signed
    b = o + 25;
    b[0] = 3, b[3] = 65;
    W16(b + 1, 23);
    memcpy(b + 4, pub, 65);
    mbedtls_sha256_context c;
    mbedtls_sha256_init(&c);
    mbedtls_sha256_starts(&c, 0);
    mbedtls_sha256_update(&c, p->cr, 32);
    mbedtls_sha256_update(&c, p->sr, 32);
    mbedtls_sha256_update(&c, b, 69);
    mbedtls_sha256_finish(&c, h);
    mbedtls_sha256_free(&c);
    const size_t ns = Firma(h, firma);
    if (!ns)
        return false;
    b[69] = 4, b[70] = 3;
    W16(b + 71, (u32)ns);
    memcpy(b + 73, firma, ns);
    Mensaje(p, o, 12, 73 + ns);
    o = Cuenta(p, o, 73 + ns);
    // CertificateRequest: ECDSA with SHA-256
    b = Mensaje(p, o, 13, 8);
    b[0] = 1, b[1] = 64, b[4] = 4, b[5] = 3;
    W16(b + 2, 2), W16(b + 6, 0);
    o = Cuenta(p, o, 8);
    // ServerHelloDone
    Mensaje(p, o, 14, 0);
    o = Cuenta(p, o, 0);
    p->flightCuts[p->flightRecords++] = (u32)(o - p->flight);
    p->flightWait = 400;
    MandaVuelo(p, now);
    return true;
}
static void Deriva(const u8 mk[16], const u8 ms[14], int base, RtcLlaves *k) // SRTP's key derivation
{
    u8 *destino[3] = {k->ek, k->ak, k->salt};
    const size_t largo[3] = {16, 20, 14};
    for (int i = 0; i < 3; i++)
    {
        u8 iv[16] = {0}, r[32] = {0};
        memcpy(iv, ms, 14);
        iv[7] ^= (u8)(base + i);
        Rtc_Ctr(mk, iv, r, largo[i]);
        memcpy(destino[i], r, largo[i]);
    }
}
// g_ec must be held.
static bool Comprueba(const u8 pub[65], const u8 h[32], const u8 *der, size_t n)
{
    // SEQUENCE { INTEGER r, INTEGER s }
    if (n < 8 || der[0] != 0x30 || der[1] != n - 2 || der[2] != 2 || 6u + der[3] > n || der[4 + der[3]] != 2 || 6u + der[3] + der[5 + der[3]] != n)
        return false;
    mbedtls_mpi r, s;
    mbedtls_ecp_point q;
    mbedtls_mpi_init(&r);
    mbedtls_mpi_init(&s);
    mbedtls_ecp_point_init(&q);
    const bool bien = mbedtls_mpi_read_binary(&r, der + 4, der[3]) == 0 && mbedtls_mpi_read_binary(&s, der + 6 + der[3], der[5 + der[3]]) == 0 &&
                      mbedtls_ecp_point_read_binary(&g_grupo, &q, pub, 65) == 0 && mbedtls_ecp_check_pubkey(&g_grupo, &q) == 0 &&
                      mbedtls_ecdsa_verify(&g_grupo, h, 32, &q, &r, &s) == 0;
    mbedtls_mpi_free(&r);
    mbedtls_mpi_free(&s);
    mbedtls_ecp_point_free(&q);
    return bien;
}
// The session's keys, once the browser's key of one use is in the transcript. g_ec must be held.
static bool SacaLlaves(RtcPeer *p, const u8 pub[65])
{
    mbedtls_mpi d, z;
    mbedtls_ecp_point q;
    u8 comun[32], h[32], k[40];
    mbedtls_mpi_init(&d);
    mbedtls_mpi_init(&z);
    mbedtls_ecp_point_init(&q);
    const bool bien = mbedtls_mpi_read_binary(&d, p->eph, 32) == 0 && mbedtls_ecp_point_read_binary(&g_grupo, &q, pub, 65) == 0 &&
                      mbedtls_ecp_check_pubkey(&g_grupo, &q) == 0 && mbedtls_ecdh_compute_shared(&g_grupo, &z, &q, &d, Azar, NULL) == 0 &&
                      mbedtls_mpi_write_binary(&z, comun, 32) == 0;
    mbedtls_mpi_free(&d);
    mbedtls_mpi_free(&z);
    mbedtls_ecp_point_free(&q);
    memset(p->eph, 0, 32);
    if (!bien)
        return false;
    if (p->ems)
    {
        TrHash(p, h);
        Prf(comun, 32, "extended master secret", h, 32, NULL, 0, p->master, 48);
    }
    else
        Prf(comun, 32, "master secret", p->cr, 32, p->sr, 32, p->master, 48);
    Prf(p->master, 48, "key expansion", p->sr, 32, p->cr, 32, k, 40);
    memcpy(p->ck, k, 16);
    memcpy(p->sk, k + 16, 16);
    memcpy(p->civ, k + 32, 4);
    memcpy(p->siv, k + 36, 4);
    memset(comun, 0, sizeof(comun));
    memset(k, 0, sizeof(k));
    return true;
}
// One whole message of the handshake, with its header. g_ec must be held.
static void Trato(RtcPeer *p, u8 tipo, u8 *m, size_t n, u64 now)
{
    u8 *b = m + 12, h[32], v[12];
    n -= 12;
    if (tipo == 1 && p->state == 0)
    {
        mbedtls_sha256_update(Tr(p), m, n + 12);
        if (Saluda(p, b, n, now))
            p->state = 1;
        else
            Mal(p, "its hello does not offer what the console speaks");
        return;
    }
    if (tipo == 11 && p->state == 1)
    {
        static const u8 Clave[] = {0x2a, 0x86, 0x48, 0xce, 0x3d, 3, 1, 7, 3, 0x42, 0, 4};
        const size_t c = n >= 6 ? R24(b + 3) : 0;
        if (!c || c + 6 > n)
        {
            Mal(p, "it sent no certificate");
            return;
        }
        mbedtls_sha256(b + 6, c, h, 0);
        if (!Igual(h, p->rfp, 32))
        {
            Mal(p, "not the certificate its letter announced");
            return;
        }
        for (size_t i = 0; i + sizeof(Clave) + 64 <= c && !p->certOk; i++)
            if (!memcmp(b + 6 + i, Clave, sizeof(Clave)))
            {
                memcpy(p->peerPub, b + 6 + i + sizeof(Clave) - 1, 65);
                p->certOk = true;
            }
        if (!p->certOk)
        {
            Mal(p, "its certificate has another kind of key");
            return;
        }
    }
    if (tipo == 15 && p->state == 2 && !p->ccs) // it signs everything that came before
    {
        TrHash(p, h);
        if (n < 4 || R16(b) != 0x0403 || R16(b + 2) + 4 != n || !Comprueba(p->peerPub, h, b + 4, n - 4))
        {
            Mal(p, "it does not have its certificate's key");
            return;
        }
        p->probado = true;
    }
    if (tipo == 20)
    {
        if (p->state != 2 || !p->probado)
        {
            Mal(p, "it wants to finish too soon");
            return;
        }
        TrHash(p, h);
        Prf(p->master, 48, "client finished", h, 32, NULL, 0, v, 12);
        if (n != 12 || !Igual(v, b, 12))
        {
            Mal(p, "its end of the handshake does not match");
            return;
        }
    }
    mbedtls_sha256_update(Tr(p), m, n + 12);
    if (tipo == 16 && p->state == 1)
    {
        if (!p->certOk || n != 66 || b[0] != 65 || !SacaLlaves(p, b + 1))
        {
            Mal(p, "no common key");
            return;
        }
        p->state = 2;
    }
    if (tipo == 20)
    {
        u8 f[24], ks[60], *o = p->flight;
        o[0] = 20, o[1] = 0xfe, o[2] = 0xfd;
        W16(o + 3, 0), W16(o + 5, 0);
        W32(o + 7, (u32)p->txSeq[0]++);
        W16(o + 11, 1);
        o[13] = 1;
        TrHash(p, h);
        f[0] = 20;
        W24(f + 1, 12);
        W16(f + 4, p->txMsg++);
        W24(f + 6, 0);
        W24(f + 9, 12);
        Prf(p->master, 48, "server finished", h, 32, NULL, 0, f + 12, 12);
        p->flightCuts[0] = (u32)(14 + Sella(p, 22, f, 24, o + 14));
        p->flightRecords = 1;
        p->flightWait = 0xffffffff; // again only if the browser repeats its last message
        MandaVuelo(p, now);
        Prf(p->master, 48, "EXTRACTOR-dtls_srtp", p->cr, 32, p->sr, 32, ks, 60);
        Deriva(ks + 16, ks + 46, 0, &p->rtp);
        Deriva(ks + 16, ks + 46, 3, &p->rtcpOut);
        Deriva(ks, ks + 32, 3, &p->rtcpIn);
        memset(ks, 0, sizeof(ks));
        p->state = 3;
        p->srAt = now;
    }
}
static void Sctp(RtcPeer *p, u8 *d, size_t n, u64 now);
static void TrozosDeTrato(RtcPeer *p, const u8 *b, size_t l, u32 epoca, u64 now)
{
    while (l >= 12 && p->state >= 0)
    {
        const u32 total = R24(b + 1), ms = R16(b + 4), desde = R24(b + 6), n = R24(b + 9);
        if (12 + (size_t)n > l || desde + n > total)
            return;
        if (ms < p->rxMsg)
        {
            // It repeats itself: our last flight did not get there.
            if (desde == 0 && p->flightRecords && now >= p->flightAt - p->flightWait + 45)
                MandaVuelo(p, now);
        }
        else if (ms == p->rxMsg && total + 12 <= sizeof(p->hs) && (b[0] == 20) == (epoca == 1))
        {
            if (desde == 0 && p->hsHave == 0)
            {
                p->hs[0] = b[0];
                W24(p->hs + 1, total);
                W16(p->hs + 4, ms);
                W24(p->hs + 6, 0);
                W24(p->hs + 9, total);
            }
            if (desde <= p->hsHave && desde + n >= p->hsHave && b[0] == p->hs[0] && total == R24(p->hs + 1))
            {
                memcpy(p->hs + 12 + desde, b + 12, n);
                p->hsHave = desde + n;
                if (p->hsHave == total)
                {
                    p->hsHave = 0;
                    p->rxMsg++;
                    mutexLock(&g_ec);
                    Trato(p, b[0], p->hs, total + 12, now);
                    mutexUnlock(&g_ec);
                }
            }
        }
        b += 12 + n;
        l -= 12 + n;
    }
}
static void Dtls(RtcPeer *p, u8 *d, size_t n, u64 now)
{
    while (n >= 13 && p->state >= 0)
    {
        const u8 tipo = d[0];
        const u32 epoca = R16(d + 3);
        const u64 cuenta = (u64)R16(d + 5) << 32 | R32(d + 7);
        size_t l = R16(d + 11);
        u8 *b = d + 13;
        const size_t sigue = 13 + l;
        if (sigue > n || d[1] != 0xfe)
            return;
        bool vale = epoca == 0;
        if (epoca == 1 && p->state >= 2 && l >= 24)
        {
            u8 nonce[12], extra[13];
            const bool vista = cuenta + 64 <= p->rxTop || (cuenta <= p->rxTop && (p->rxMask >> (p->rxTop - cuenta) & 1));
            memcpy(nonce, p->civ, 4);
            memcpy(nonce + 4, b, 8);
            memcpy(extra, d + 3, 8);
            extra[8] = tipo, extra[9] = d[1], extra[10] = d[2];
            W16(extra + 11, (u32)l - 24);
            vale = !vista && Rtc_GcmAbre(p->ck, nonce, extra, 13, b + 8, l - 24, b + 8, b + l - 16);
            if (vale)
            {
                if (cuenta > p->rxTop)
                {
                    const u64 salto = cuenta - p->rxTop;
                    p->rxMask = salto < 64 ? p->rxMask << salto | 1 : 1;
                    p->rxTop = cuenta;
                }
                else
                    p->rxMask |= 1ull << (p->rxTop - cuenta);
                b += 8, l -= 24;
                p->oido = now;
            }
            else if (!vista)
                p->nBad++;
        }
        if (vale)
        {
            if (tipo == 23 && epoca == 1 && p->state == 3)
                Sctp(p, b, l, now);
            else if (tipo == 20 && epoca == 0)
                p->ccs |= p->state == 2;
            else if (tipo == 21 && l == 2 && (epoca == 1 || p->state < 3) && (b[0] == 2 || b[1] == 0))
            {
                if (b[1])
                    NetworkSupportLine("browser: it ends with alert %u", b[1]);
                p->state = -1;
            }
            else if (tipo == 22)
                TrozosDeTrato(p, b, l, epoca, now);
        }
        d += sigue;
        n -= sigue;
    }
}

// ================================================================ SRTP
static void Tapa(const RtcLlaves *k, u32 ssrc, u64 indice, u8 *d, size_t n)
{
    u8 iv[16] = {0};
    memcpy(iv, k->salt, 14);
    for (int i = 0; i < 4; i++)
        iv[4 + i] ^= (u8)(ssrc >> (24 - 8 * i));
    for (int i = 0; i < 6; i++)
        iv[8 + i] ^= (u8)(indice >> (40 - 8 * i));
    Rtc_Ctr(k->ek, iv, d, n);
}
// RTP header, with the time of sending when the browser reads it: with it, it measures how much its connection can take.
static u32 Cabeza(const RtcPeer *p, u8 *m, u8 pt, u16 seq, u32 ts, u32 ssrc, u64 nowUs)
{
    m[0] = p->ext ? 0x90 : 0x80;
    m[1] = pt;
    W16(m + 2, seq);
    W32(m + 4, ts);
    W32(m + 8, ssrc);
    if (!p->ext)
        return 12;
    W32(m + 12, 0xBEDE0001);
    m[16] = (u8)(p->ext << 4 | 2);
    W24(m + 17, (u32)(((nowUs % 64000000) << 18) / 1000000));
    return 20;
}
static u32 SellaRtp(RtcPeer *p, u8 *m, u32 cabeza, u32 n, u32 roc)
{
    u8 r[4], h[20];
    Tapa(&p->rtp, R32(m + 8), (u64)roc << 16 | R16(m + 2), m + cabeza, n - cabeza);
    W32(r, roc);
    HmacSha1(p->rtp.ak, 20, m, n, r, 4, h);
    memcpy(m + n, h, RTC_SELLO);
    return n + RTC_SELLO;
}
static void MandaRtcp(RtcPeer *p, u8 *m, size_t n)
{
    u8 h[20];
    const u32 i = p->rtcpIndex++ & 0x7fffffff;
    Tapa(&p->rtcpOut, R32(m + 4), i, m + 8, n - 8);
    W32(m + n, i | 0x80000000);
    HmacSha1(p->rtcpOut.ak, 20, m, n + 4, NULL, 0, h);
    memcpy(m + n + 4, h, RTC_SELLO);
    p->manda(p->ctx, &p->to, m, n + 4 + RTC_SELLO);
}
// False: it is no longer kept.
static bool Repite(RtcPeer *p, u16 seq, u64 now)
{
    RtcPaquete *q = &p->anillo[seq % p->anilloN];
    p->nNack++;
    if (p->hayDesde && (s16)(seq - p->desdeRepite) < 0)
        return true;
    if (!q->len || q->seq != seq)
    {
        p->nLost++;
        return false;
    }
    // Browsers ask again every 100 ms however far they are. What was sent less than a round trip ago may still be on its way, and
    // sending it again on a full connection only fills it more.
    if ((u32)now - q->salio < p->vuelta)
        return true;
    p->nResent++;
    q->salio = (u32)now;
    p->manda(p->ctx, &p->to, q->d, q->len);
    return true;
}
static u32 Reloj32(u64 ms) // the middle of an NTP time, which is what reports carry
{
    return (u32)(ms / 1000 + 2208988800u) << 16 | (u32)((ms % 1000) * 65536 / 1000);
}
// The browser's reports: what it misses, what it cannot decode, and how its connection is doing.
static void Rtcp(RtcPeer *p, u8 *m, size_t n, u64 now)
{
    u8 h[20];
    if (n < 8 + 4 + RTC_SELLO || p->state != 3)
        return;
    HmacSha1(p->rtcpIn.ak, 20, m, n - RTC_SELLO, NULL, 0, h);
    if (!Igual(h, m + n - RTC_SELLO, RTC_SELLO))
    {
        p->nBad++;
        return;
    }
    // Each of its sources counts on its own, and a repeated report is not read again.
    const u32 marca = R32(m + n - RTC_SELLO - 4), src = R32(m + 4), va = (marca & 0x7fffffff) + 1;
    int w = 0;
    while (w < 3 && p->fuentes[w].top && p->fuentes[w].ssrc != src)
        w++;
    if (p->fuentes[w].ssrc != src)
        p->fuentes[w].ssrc = src, p->fuentes[w].top = 0;
    if (va <= p->fuentes[w].top)
        return;
    p->fuentes[w].top = va;
    p->oido = now;
    n -= 4 + RTC_SELLO;
    if (marca >> 31)
        Tapa(&p->rtcpIn, src, marca & 0x7fffffff, m + 8, n - 8);
    while (n >= 8)
    {
        const size_t l = 4 * (size_t)(R16(m + 2) + 1);
        const u8 cual = m[0] & 31, tipo = m[1];
        if (l > n)
            return;
        if (tipo == 205 && cual == 1 && l >= 12 && R32(m + 8) == p->ssrcV) // NACK
        {
            // So many at once cost as much as a complete picture, which also spares it the wait; and what is no longer kept leaves it
            // nothing else to go on with.
            u32 cuantos = 0;
            bool perdido = false;
            for (size_t k = 12; k + 4 <= l; k += 4)
                cuantos += 1 + (u32)__builtin_popcount(R16(m + k + 2));
            if (cuantos > RTC_MUCHOS && p->imagenEntera(p->ctx))
                p->desdeRepite = p->seqV, p->hayDesde = true;
            for (size_t k = 12; k + 4 <= l; k += 4)
            {
                u16 seq = (u16)R16(m + k);
                for (u32 faltan = R16(m + k + 2) << 1 | 1; faltan; faltan >>= 1, seq++)
                    if ((faltan & 1) && !Repite(p, seq, now))
                        perdido = true;
            }
            if (perdido && p->imagenEntera(p->ctx))
                p->desdeRepite = p->seqV, p->hayDesde = true;
        }
        if (tipo == 206 && (cual == 1 || cual == 4)) // PLI, FIR
        {
            p->nPli++;
            p->imagenEntera(p->ctx);
        }
        if (tipo == 206 && cual == 15 && l >= 20 && !memcmp(m + 12, "REMB", 4))
        {
            const u64 cabe = (u64)((m[17] & 3u) << 16 | R16(m + 18)) << (m[17] >> 2);
            if (cabe)
                p->estorbo(p->ctx, 0, cabe > 0xffffffff ? 0xffffffff : (u32)cabe);
        }
        if (tipo == 201 || tipo == 200)
            for (size_t k = tipo == 200 ? 28 : 8, c = 0; c < cual && k + 24 <= l; k += 24, c++)
                if (R32(m + k) == p->ssrcV)
                {
                    const u32 visto = R32(m + k + 16), ida = Reloj32(now) - visto - R32(m + k + 20); // in 65536ths of a second
                    if (visto && ida < 3 << 16)
                        p->vuelta = ida * 1000 >> 16;
                    // Its own fraction may be about two packets, when one report follows another. Counted here over a second.
                    const u32 alto = R32(m + k + 8), van = alto - p->rrAlto;
                    const s32 faltan = (s32)(R24(m + k + 5) << 8) >> 8, mas = faltan - p->rrFaltan;
                    if (p->rrAt && now - p->rrAt < 900)
                        continue;
                    if (p->rrAt && van && van < 0x10000)
                        p->estorbo(p->ctx, mas <= 0 ? 0 : (u32)mas >= van ? 255 : (u8)((u32)mas * 255 / van), 0);
                    p->rrAt = now, p->rrAlto = alto, p->rrFaltan = faltan;
                }
        m += l;
        n -= l;
    }
}

// ---- pictures ----
// Where the next start code (00 00 01) is, or n.
static u32 Arranque(const u8 *a, u32 i, u32 n)
{
    while (i + 3 <= n)
    {
        const u8 *uno = memchr(a + i + 2, 1, n - i - 2);
        if (!uno)
            return n;
        const u32 k = (u32)(uno - a);
        if (!a[k - 1] && !a[k - 2])
            return k - 2;
        i = k - 1;
    }
    return n;
}
// The next unit of the picture; false = it was the last.
static bool OtroNal(RtcPeer *p)
{
    while (p->auSigue < p->auN)
    {
        const u32 desde = p->auSigue + 3, hasta = Arranque(p->au, desde, p->auN);
        p->auSigue = hasta;
        p->nal = desde;
        p->nalFin = hasta;
        while (p->nalFin > desde && !p->au[p->nalFin - 1]) // zeros before the next start code
            p->nalFin--;
        if (p->nalFin > desde && (p->au[desde] & 31) != 9)
        {
            p->nalCab = p->au[desde];
            p->nalPartida = false;
            return true;
        }
    }
    p->au = NULL;
    return false;
}
void Rtc_Imagen(RtcPeer *p, const u8 *annexb, u32 n, u32 ts90k, u64 now)
{
    p->au = annexb;
    p->auN = n;
    p->auSigue = Arranque(annexb, 0, n);
    p->tsV = ts90k;
    p->atV = now;
    OtroNal(p);
}
bool Rtc_Sigue(RtcPeer *p, u64 nowUs)
{
    if (!p->au || p->state != 3)
        return false;
    RtcPaquete *q = &p->anillo[p->seqV % p->anilloN];
    u8 *m = q->d;
    u32 n = Cabeza(p, m, p->ptV, p->seqV, p->tsV, p->ssrcV, nowUs);
    const u32 cabeza = n, quedan = p->nalFin - p->nal;
    if (!p->nalPartida && quedan <= RTC_MTU - cabeza)
    {
        memcpy(m + n, p->au + p->nal, quedan);
        n += quedan;
        p->nal = p->nalFin;
    }
    else
    {
        // A unit that does not fit goes in pieces (FU-A).
        const bool primera = !p->nalPartida;
        if (primera)
            p->nal++; // its first byte goes in every piece's header
        const u32 cabe = RTC_MTU - cabeza - 2, hay = p->nalFin - p->nal, toma = hay < cabe ? hay : cabe;
        m[n++] = (p->nalCab & 0xe0) | 28;
        m[n++] = (u8)((primera ? 0x80 : 0) | (toma == hay ? 0x40 : 0) | (p->nalCab & 31));
        memcpy(m + n, p->au + p->nal, toma);
        n += toma;
        p->nal += toma;
        p->nalPartida = true;
    }
    if (p->nal == p->nalFin && !OtroNal(p))
        m[1] |= 0x80; // the picture is complete
    p->pktsV++;
    p->bytesV += n - cabeza;
    q->seq = p->seqV;
    q->len = (u16)SellaRtp(p, m, cabeza, n, p->rocV);
    q->salio = (u32)(nowUs / 1000);
    if (p->hayDesde && (u16)(p->seqV - p->desdeRepite) > 0x4000) // far behind: it must not come round to look like the future
        p->hayDesde = false;
    if (++p->seqV == 0)
        p->rocV++;
    p->manda(p->ctx, &p->to, m, q->len);
    return true;
}
void Rtc_Sonido(RtcPeer *p, const u8 *opus, u32 n, u32 ts48k, u64 now, u64 nowUs)
{
    u8 m[RTC_MTU + RTC_SELLO];
    if (p->state != 3 || n > RTC_MTU - 20)
        return;
    const u32 cabeza = Cabeza(p, m, p->ptA, p->seqA, ts48k, p->ssrcA, nowUs);
    memcpy(m + cabeza, opus, n);
    p->tsA = ts48k;
    p->atA = now;
    p->pktsA++;
    p->bytesA += n;
    const u32 l = SellaRtp(p, m, cabeza, cabeza + n, p->rocA);
    if (++p->seqA == 0)
        p->rocA++;
    p->manda(p->ctx, &p->to, m, l);
}

// ================================================================ SCTP: the data channels
static void MandaSctp(RtcPeer *p, u8 *m, size_t n) // the first 12 bytes of `m` are for the header
{
    u8 o[512];
    if (n + 37 > sizeof(o))
        return;
    W16(m, 5000), W16(m + 2, 5000);
    W32(m + 4, p->peerTag);
    W32(m + 8, 0);
    const u32 c = Crc(g_crcc, m, n);
    m[8] = (u8)c, m[9] = (u8)(c >> 8), m[10] = (u8)(c >> 16), m[11] = (u8)(c >> 24);
    p->manda(p->ctx, &p->to, o, Sella(p, 23, m, n, o));
}
static void MandaAviso(RtcPeer *p, int i, u64 now)
{
    u8 m[12 + 16 + RTC_AVISO_MAX + 4] = {0};
    const u32 n = p->aviso[i].len;
    m[13] = p->aviso[i].flags;
    W16(m + 14, 16 + n);
    W32(m + 16, p->aviso[i].tsn);
    W16(m + 20, p->aviso[i].stream);
    W32(m + 24, p->aviso[i].ppid);
    memcpy(m + 28, p->aviso[i].d, n);
    MandaSctp(p, m, 28 + Hasta4(n));
    p->aviso[i].at = now + 400;
}
static bool NuevoAviso(RtcPeer *p, u16 stream, u32 ppid, u8 flags, const void *d, u32 n, u64 now)
{
    for (int i = 0; i < RTC_AVISOS; i++)
        if (!p->aviso[i].len && n && n <= RTC_AVISO_MAX)
        {
            p->aviso[i].tsn = p->txTsn++;
            p->aviso[i].ppid = ppid;
            p->aviso[i].stream = stream;
            p->aviso[i].flags = flags;
            p->aviso[i].len = n;
            memcpy(p->aviso[i].d, d, n);
            MandaAviso(p, i, now);
            return true;
        }
    return false;
}
bool Rtc_Avisa(RtcPeer *p, RtcCanal canal, const char *texto, u64 now)
{
    // 7: whole and in no order, so that it needs no number within its channel. 51: a text.
    return p->state == 3 && p->sctp && p->abierto[canal] && NuevoAviso(p, p->stream[canal], 51, 7, texto, (u32)strlen(texto), now);
}
bool Rtc_AvisosListos(const RtcPeer *p)
{
    for (int i = 0; i < RTC_AVISOS; i++)
        if (p->aviso[i].len)
            return false;
    return true;
}
static void Dato(RtcPeer *p, u16 stream, u32 ppid, const u8 *d, u32 n, u64 now)
{
    if (ppid == 50 && d[0] == 3 && n >= 12) // the page opens a channel
    {
        const u32 l = R16(d + 8);
        const u8 bien = 2;
        const RtcCanal c = 12 + l > n                                ? Canal_Otro
                           : l == 4 && !memcmp(d + 12, "home", 4)  ? Canal_Home
                           : l == 5 && !memcmp(d + 12, "input", 5) ? Canal_Input
                                                                     : Canal_Otro;
        if (c != Canal_Otro)
            p->stream[c] = stream, p->abierto[c] = true;
        NuevoAviso(p, stream, 50, 3, &bien, 1, now);
        return;
    }
    if (ppid == 51 || ppid == 53)
        for (int c = Canal_Home; c < Canal_Total; c++)
            if (p->abierto[c] && p->stream[c] == stream)
                p->mensaje(p->ctx, (RtcCanal)c, d, n);
}
static void AvanzaTsn(RtcPeer *p)
{
    while (p->gaps & 1)
        p->gaps >>= 1, p->cumTsn++;
}
static void Sctp(RtcPeer *p, u8 *d, size_t n, u64 now)
{
    if (n < 16)
        return;
    const u32 suma = d[8] | (u32)d[9] << 8 | (u32)d[10] << 16 | (u32)d[11] << 24;
    W32(d + 8, 0);
    if (Crc(g_crcc, d, n) != suma || (d[12] != 1 && R32(d + 4) != p->myTag))
    {
        p->nBad++;
        return;
    }
    bool confirma = false;
    for (size_t i = 12; i + 4 <= n;)
    {
        const u8 tipo = d[i], marcas = d[i + 1], *b = d + i + 4;
        const size_t l = R16(d + i + 2);
        if (l < 4 || i + l > n)
            return;
        if (tipo == 1 && l >= 20) // INIT
        {
            u8 m[52] = {0};
            p->peerTag = R32(b);
            p->cumTsn = R32(b + 12) - 1;
            p->gaps = 0;
            p->sctp = false;
            memset(p->aviso, 0, sizeof(p->aviso));
            m[12] = 2;
            W16(m + 14, 38);
            W32(m + 16, p->myTag);
            W32(m + 20, 65536);
            W16(m + 24, 16), W16(m + 26, 1024);
            W32(m + 28, p->txTsn);
            W16(m + 32, 7), W16(m + 34, 8); // the cookie says nothing: DTLS already proves who sends it
            W32(m + 36, p->myTag ^ 0x4f514221);
            W16(m + 40, 0xC000), W16(m + 42, 4); // old button messages may be given up
            W16(m + 44, 0x8008), W16(m + 46, 6);
            m[48] = 192, m[49] = 130;
            MandaSctp(p, m, 52);
        }
        else if (tipo == 10) // COOKIE ECHO
        {
            u8 m[16] = {0};
            m[12] = 11;
            W16(m + 14, 4);
            MandaSctp(p, m, 16);
            p->sctp = true;
        }
        else if (tipo == 4 && l <= 240) // HEARTBEAT: the same back
        {
            u8 m[256] = {0};
            memcpy(m + 12, d + i, l);
            m[12] = 5;
            MandaSctp(p, m, 12 + Hasta4((u32)l));
        }
        else if (tipo == 6 || tipo == 7 || tipo == 14) // ABORT, SHUTDOWN
            p->sctp = false;
        else if (tipo == 3 && l >= 16) // SACK
        {
            for (int k = 0; k < RTC_AVISOS; k++)
                if ((s32)(R32(b) - p->aviso[k].tsn) >= 0)
                    p->aviso[k].len = 0;
        }
        else if (tipo == 192 && l >= 8) // FORWARD TSN: the page gives up old button messages
        {
            const u32 hasta = R32(b), salto = hasta - p->cumTsn;
            if ((s32)salto > 0)
            {
                p->gaps = salto < 64 ? p->gaps >> salto : 0;
                p->cumTsn = hasta;
                AvanzaTsn(p);
            }
            confirma = true;
        }
        else if (tipo == 0 && l >= 17) // DATA
        {
            const u32 tsn = R32(b), lejos = tsn - p->cumTsn;
            confirma = true;
            if ((s32)lejos > 0 && lejos <= 64 && !(p->gaps >> (lejos - 1) & 1))
            {
                p->gaps |= 1ull << (lejos - 1);
                AvanzaTsn(p);
                if ((marcas & 3) == 3) // nothing the page says needs two packets
                    Dato(p, (u16)R16(b + 4), R32(b + 8), b + 12, (u32)l - 16, now);
            }
        }
        i += Hasta4((u32)l);
    }
    if (confirma)
    {
        // One block is enough: up to the first message still missing.
        u8 m[32] = {0};
        u64 g = p->gaps;
        u32 desde = 0, hasta = 0;
        if (g)
        {
            while (!(g & 1))
                g >>= 1, desde++;
            for (hasta = desde; g & 1; g >>= 1)
                hasta++;
        }
        const u32 l = hasta ? 20 : 16;
        m[12] = 3;
        W16(m + 14, l);
        W32(m + 16, p->cumTsn);
        W32(m + 20, 65536);
        W16(m + 24, hasta ? 1 : 0);
        if (hasta)
        {
            W16(m + 28, desde + 1);
            W16(m + 30, hasta);
        }
        MandaSctp(p, m, 12 + l);
    }
}

// ================================================================ together
bool Rtc_Abre(RtcPeer *p)
{
    static const char Letras[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    u8 r[32];
    mutexLock(&g_ec);
    Tablas();
    const bool bien = HazCertificado();
    mutexUnlock(&g_ec);
    if (!bien)
        return false;
    for (p->anilloN = RTC_ANILLO; p->anilloN >= 64 && !p->anillo; p->anilloN /= 2)
        if ((p->anillo = malloc(p->anilloN * sizeof(RtcPaquete))))
            break;
    if (!p->anillo)
        return false;
    randomGet(r, sizeof(r));
    for (int i = 0; i < 8; i++)
        p->ufrag[i] = Letras[r[i] & 63];
    for (int i = 0; i < 24; i++)
        p->pwd[i] = Letras[r[8 + i] & 63];
    p->state = -1;
    return true;
}
void Rtc_Cierra(RtcPeer *p)
{
    free(p->anillo);
    memset(p, 0, sizeof(*p));
}
void Rtc_Espera(RtcPeer *p, const u8 huella[32], u8 ptV, u8 ptA, u8 ext)
{
    RtcPaquete *anillo = p->anillo;
    const u32 n = p->anilloN;
    u8 suya[32];
    memcpy(suya, huella, 32); // it may be our own copy
    memset((u8 *)p + offsetof(RtcPeer, remoto), 0, sizeof(*p) - offsetof(RtcPeer, remoto));
    p->anillo = anillo;
    p->anilloN = n;
    for (u32 i = 0; i < n; i++)
        anillo[i].len = 0;
    memcpy(p->rfp, suya, 32);
    p->ptV = ptV & 127;
    p->ptA = ptA & 127;
    p->ext = ext < 15 ? ext : 0;
    randomGet(&p->ssrcV, 4);
    p->ssrcA = p->ssrcV ^ 0x5a5a5a5a;
    randomGet(&p->myTag, 4);
    p->myTag |= 1;
    randomGet(&p->txTsn, 4);
    randomGet(&p->seqV, 2);
    randomGet(&p->seqA, 2);
    p->seqV &= 0x7fff, p->seqA &= 0x7fff; // the browser counts the turns from its first packet
    mbedtls_sha256_init(Tr(p));
    mbedtls_sha256_starts(Tr(p), 0);
}
void Rtc_Llega(RtcPeer *p, const struct sockaddr_in *de, u8 *d, size_t n, u64 now)
{
    if (n < 13 || p->state < 0)
        return;
    if (d[0] < 4)
    {
        if (n >= 20 && R32(d + 4) == 0x2112A442)
            Stun(p, de, d, n, now);
        return;
    }
    const int quien = Remoto(p, de);
    if (quien < 0)
        return;
    if (!p->path)
    {
        // The first connection that starts to speak is the session's; from here on the page's others are not answered.
        if (d[0] != 22)
            return;
        memcpy(p->rufrag, p->remoto[quien].ufrag, sizeof(p->rufrag));
        p->to = *de;
        p->path = true;
        p->desde = now;
    }
    else if (strcmp(p->remoto[quien].ufrag, p->rufrag) != 0)
        return;
    if (d[0] >= 20 && d[0] < 64)
        Dtls(p, d, n, now);
    else if (d[0] >= 128 && d[0] < 192 && d[1] >= 192 && d[1] < 224)
        Rtcp(p, d, n, now);
}
void Rtc_Cuida(RtcPeer *p, u64 now)
{
    if ((p->state == 1 || p->state == 2) && now >= p->flightAt)
    {
        if (p->flightWait < 3000)
            p->flightWait *= 2;
        MandaVuelo(p, now);
    }
    if (p->state != 3)
        return;
    for (int i = 0; i < RTC_AVISOS; i++)
        if (p->aviso[i].len && now >= p->aviso[i].at)
            MandaAviso(p, i, now);
    if (now < p->srAt)
        return;
    p->srAt = now + 1000;
    for (int sonido = 0; sonido < 2; sonido++) // when each picture and sound was
    {
        u8 m[28 + 4 + RTC_SELLO];
        const u32 van = sonido ? p->pktsA : p->pktsV;
        if (!van)
            continue;
        m[0] = 0x80, m[1] = 200;
        W16(m + 2, 6);
        W32(m + 4, sonido ? p->ssrcA : p->ssrcV);
        W32(m + 8, (u32)(now / 1000) + 2208988800u);
        W32(m + 12, (u32)((now % 1000) * 4294967296ull / 1000));
        W32(m + 16, sonido ? p->tsA + (u32)(now - p->atA) * 48 : p->tsV + (u32)(now - p->atV) * 90);
        W32(m + 20, van);
        W32(m + 24, sonido ? p->bytesA : p->bytesV);
        MandaRtcp(p, m, 28);
    }
}
void Rtc_Adios(RtcPeer *p)
{
    const u8 cierra[2] = {1, 0};
    u8 o[2 + 37];
    if (p->state == 3)
        p->manda(p->ctx, &p->to, o, Sella(p, 21, cierra, 2, o));
    p->state = -1;
}
