// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#include "WebRtcCifra.h"
#include <arm_neon.h>
#include <string.h>

// ---- AES-128 ------------------------------------------------------------------------------------
typedef struct
{
    uint8x16_t k[11];
} Ronda;

static u32 Sustituye(u32 w)
{
    return vgetq_lane_u32(vreinterpretq_u32_u8(vaeseq_u8(vreinterpretq_u8_u32(vdupq_n_u32(w)), vdupq_n_u8(0))), 0);
}
static void Expande(Ronda *r, const u8 llave[16])
{
    u32 w[44], c = 1;
    memcpy(w, llave, 16);
    for (int i = 4; i < 44; i++)
    {
        u32 t = w[i - 1];
        if (i % 4 == 0)
        {
            t = Sustituye(t >> 8 | t << 24) ^ c;
            c = c << 1 ^ (c >> 7) * 0x11b;
        }
        w[i] = w[i - 4] ^ t;
    }
    for (int i = 0; i < 11; i++)
        r->k[i] = vreinterpretq_u8_u32(vld1q_u32(w + 4 * i));
}
static inline uint8x16_t Bloque(const Ronda *r, uint8x16_t b)
{
    for (int i = 0; i < 9; i++)
        b = vaesmcq_u8(vaeseq_u8(b, r->k[i]));
    return veorq_u8(vaeseq_u8(b, r->k[9]), r->k[10]);
}
static void Mezcla(const Ronda *r, const u8 iv[16], u8 *d, const u8 *s, size_t n)
{
    u32 c = (u32)iv[12] << 24 | (u32)iv[13] << 16 | (u32)iv[14] << 8 | iv[15];
    const uint32x4_t base = vreinterpretq_u32_u8(vld1q_u8(iv));
    // Four blocks at a time: the processor works on several at once.
    for (; n >= 64; n -= 64, s += 64, d += 64)
    {
        uint8x16_t b[4];
        for (int i = 0; i < 4; i++)
            b[i] = vreinterpretq_u8_u32(vsetq_lane_u32(__builtin_bswap32(c++), base, 3));
        for (int k = 0; k < 9; k++)
            for (int i = 0; i < 4; i++)
                b[i] = vaesmcq_u8(vaeseq_u8(b[i], r->k[k]));
        for (int i = 0; i < 4; i++)
            vst1q_u8(d + 16 * i, veorq_u8(vld1q_u8(s + 16 * i), veorq_u8(vaeseq_u8(b[i], r->k[9]), r->k[10])));
    }
    while (n)
    {
        u8 x[16];
        const size_t toma = n < 16 ? n : 16;
        vst1q_u8(x, Bloque(r, vreinterpretq_u8_u32(vsetq_lane_u32(__builtin_bswap32(c++), base, 3))));
        for (size_t i = 0; i < toma; i++)
            d[i] = s[i] ^ x[i];
        d += toma, s += toma, n -= toma;
    }
}
void Rtc_Ctr(const u8 llave[16], u8 iv[16], u8 *d, size_t n)
{
    Ronda r;
    Expande(&r, llave);
    Mezcla(&r, iv, d, d, n);
}

// ---- GCM: blocks are bit-reversed per byte, as in Cifra.c -----------------------------------------
static inline uint8x16_t Gmul(uint8x16_t a, uint8x16_t b)
{
    const poly64x2_t x = vreinterpretq_p64_u8(a), y = vreinterpretq_p64_u8(b);
    const poly64_t x0 = vgetq_lane_p64(x, 0), x1 = vgetq_lane_p64(x, 1), y0 = vgetq_lane_p64(y, 0), y1 = vgetq_lane_p64(y, 1);
    const poly64_t r = (poly64_t)0x87;
    const uint8x16_t cero = vdupq_n_u8(0);
    const uint8x16_t medio = veorq_u8(vreinterpretq_u8_p128(vmull_p64(x0, y1)), vreinterpretq_u8_p128(vmull_p64(x1, y0)));
    uint8x16_t bajo = veorq_u8(vreinterpretq_u8_p128(vmull_p64(x0, y0)), vextq_u8(cero, medio, 8));
    uint8x16_t alto = veorq_u8(vreinterpretq_u8_p128(vmull_p64(x1, y1)), vextq_u8(medio, cero, 8));
    const uint8x16_t t = vreinterpretq_u8_p128(vmull_p64(vgetq_lane_p64(vreinterpretq_p64_u8(alto), 1), r));
    alto = veorq_u8(alto, vextq_u8(t, cero, 8));
    bajo = veorq_u8(bajo, vextq_u8(cero, t, 8));
    return veorq_u8(bajo, vreinterpretq_u8_p128(vmull_p64(vgetq_lane_p64(vreinterpretq_p64_u8(alto), 0), r)));
}
static uint8x16_t Suma(uint8x16_t y, uint8x16_t h, const u8 *p, size_t n)
{
    while (n)
    {
        u8 x[16] = {0};
        const size_t toma = n < 16 ? n : 16;
        memcpy(x, p, toma);
        y = Gmul(veorq_u8(y, vrbitq_u8(vld1q_u8(x))), h);
        p += toma, n -= toma;
    }
    return y;
}
static void Sello(const Ronda *r, const u8 nonce[12], const u8 *extra, size_t nExtra, const u8 *c, size_t n, u8 sello[16])
{
    const u64 largos[2] = {__builtin_bswap64((u64)nExtra * 8), __builtin_bswap64((u64)n * 8)};
    u8 j[16] = {0};
    const uint8x16_t h = vrbitq_u8(Bloque(r, vdupq_n_u8(0)));
    uint8x16_t y = Suma(Suma(vdupq_n_u8(0), h, extra, nExtra), h, c, n);
    y = Suma(y, h, (const u8 *)largos, 16);
    memcpy(j, nonce, 12);
    j[15] = 1;
    vst1q_u8(sello, veorq_u8(vrbitq_u8(y), Bloque(r, vld1q_u8(j))));
}
void Rtc_GcmSella(const u8 llave[16], const u8 nonce[12], const u8 *extra, size_t nExtra, const u8 *d, size_t n, u8 *out, u8 sello[16])
{
    Ronda r;
    u8 iv[16] = {0};
    Expande(&r, llave);
    memcpy(iv, nonce, 12);
    iv[15] = 2;
    Mezcla(&r, iv, out, d, n);
    Sello(&r, nonce, extra, nExtra, out, n, sello);
}
bool Rtc_GcmAbre(const u8 llave[16], const u8 nonce[12], const u8 *extra, size_t nExtra, const u8 *d, size_t n, u8 *out, const u8 sello[16])
{
    Ronda r;
    u8 iv[16] = {0}, t[16], x = 0;
    Expande(&r, llave);
    Sello(&r, nonce, extra, nExtra, d, n, t);
    for (int i = 0; i < 16; i++)
        x |= t[i] ^ sello[i];
    if (x)
        return false;
    memcpy(iv, nonce, 12);
    iv[15] = 2;
    Mezcla(&r, iv, out, d, n);
    return true;
}

// ---- SHA-1 --------------------------------------------------------------------------------------
static void Sha1Bloque(uint32x4_t *abcd, u32 *e, const u8 *p)
{
    static const u32 K[4] = {0x5a827999, 0x6ed9eba1, 0x8f1bbcdc, 0xca62c1d6};
    uint32x4_t w[4], a = *abcd;
    u32 ee = *e;
    for (int i = 0; i < 4; i++)
        w[i] = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 16 * i)));
    for (int i = 0; i < 20; i++)
    {
        const uint32x4_t t = vaddq_u32(w[i & 3], vdupq_n_u32(K[i / 5]));
        const u32 s = vsha1h_u32(vgetq_lane_u32(a, 0));
        a = i < 5 ? vsha1cq_u32(a, ee, t) : i >= 10 && i < 15 ? vsha1mq_u32(a, ee, t) : vsha1pq_u32(a, ee, t);
        ee = s;
        w[i & 3] = vsha1su1q_u32(vsha1su0q_u32(w[i & 3], w[(i + 1) & 3], w[(i + 2) & 3]), w[(i + 3) & 3]);
    }
    *abcd = vaddq_u32(*abcd, a);
    *e += ee;
}
void Rtc_Sha1(const void *a, size_t na, const void *b, size_t nb, const void *c, size_t nc, u8 out[20])
{
    static const u32 Inicio[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    const u8 *p[3] = {a, b, c};
    const size_t l[3] = {na, nb, nc};
    const u64 bits = 8 * (u64)(na + nb + nc);
    uint32x4_t s = vld1q_u32(Inicio);
    u32 e = 0xc3d2e1f0;
    u8 x[64];
    size_t h = 0;
    for (int i = 0; i < 3; i++)
        for (size_t at = 0; at < l[i];)
        {
            if (!h && l[i] - at >= 64)
            {
                Sha1Bloque(&s, &e, p[i] + at);
                at += 64;
                continue;
            }
            const size_t toma = l[i] - at < 64 - h ? l[i] - at : 64 - h;
            memcpy(x + h, p[i] + at, toma);
            h += toma;
            at += toma;
            if (h == 64)
            {
                Sha1Bloque(&s, &e, x);
                h = 0;
            }
        }
    x[h++] = 0x80;
    if (h > 56)
    {
        memset(x + h, 0, 64 - h);
        Sha1Bloque(&s, &e, x);
        h = 0;
    }
    memset(x + h, 0, 56 - h);
    for (int i = 0; i < 8; i++)
        x[63 - i] = (u8)(bits >> (8 * i));
    Sha1Bloque(&s, &e, x);
    vst1q_u8(out, vrev32q_u8(vreinterpretq_u8_u32(s)));
    e = __builtin_bswap32(e);
    memcpy(out + 16, &e, 4);
}
