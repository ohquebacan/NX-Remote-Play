// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#include "Cifra.h"
#include <arm_neon.h>
#include <string.h>

// ---- AES-256 ------------------------------------------------------------------------------------
static u32 SustituyePalabra(u32 w)
{
    // One AES round with a zero key is SubBytes + ShiftRows; with the word in every column the rows do not matter.
    const uint8x16_t s = vaeseq_u8(vreinterpretq_u8_u32(vdupq_n_u32(w)), vdupq_n_u8(0));
    return vgetq_lane_u32(vreinterpretq_u32_u8(s), 0);
}

static inline uint8x16_t Bloque(const CifraLlave *l, uint8x16_t b)
{
    for (int i = 0; i < 13; i++)
        b = vaesmcq_u8(vaeseq_u8(b, vld1q_u8(l->rondas[i])));
    return veorq_u8(vaeseq_u8(b, vld1q_u8(l->rondas[13])), vld1q_u8(l->rondas[14]));
}

// ---- GHASH: blocks are bit-reversed per byte, so the carry-less product needs no extra shift --------
static inline uint8x16_t Gmul(uint8x16_t a, uint8x16_t b)
{
    const poly64x2_t x = vreinterpretq_p64_u8(a), y = vreinterpretq_p64_u8(b);
    const poly64_t x0 = vgetq_lane_p64(x, 0), x1 = vgetq_lane_p64(x, 1), y0 = vgetq_lane_p64(y, 0), y1 = vgetq_lane_p64(y, 1);
    uint8x16_t bajo = vreinterpretq_u8_p128(vmull_p64(x0, y0));
    uint8x16_t alto = vreinterpretq_u8_p128(vmull_p64(x1, y1));
    const uint8x16_t medio = veorq_u8(vreinterpretq_u8_p128(vmull_p64(x0, y1)), vreinterpretq_u8_p128(vmull_p64(x1, y0)));
    const uint8x16_t cero = vdupq_n_u8(0);
    bajo = veorq_u8(bajo, vextq_u8(cero, medio, 8));
    alto = veorq_u8(alto, vextq_u8(medio, cero, 8));
    // Modulo x^128 + x^7 + x^2 + x + 1
    const poly64_t r = (poly64_t)0x87;
    const uint8x16_t t = vreinterpretq_u8_p128(vmull_p64(vgetq_lane_p64(vreinterpretq_p64_u8(alto), 1), r));
    alto = veorq_u8(alto, vextq_u8(t, cero, 8));
    bajo = veorq_u8(bajo, vextq_u8(cero, t, 8));
    return veorq_u8(bajo, vreinterpretq_u8_p128(vmull_p64(vgetq_lane_p64(vreinterpretq_p64_u8(alto), 0), r)));
}

static uint8x16_t Suma(uint8x16_t y, uint8x16_t h, const u8 *p, size_t n)
{
    for (; n >= 16; p += 16, n -= 16)
        y = Gmul(veorq_u8(y, vrbitq_u8(vld1q_u8(p))), h);
    if (n)
    {
        u8 resto[16] = {0};
        memcpy(resto, p, n);
        y = Gmul(veorq_u8(y, vrbitq_u8(vld1q_u8(resto))), h);
    }
    return y;
}

void Cifra_Prepara(CifraLlave *l, const u8 clave[32])
{
    u32 w[60];
    memcpy(w, clave, 32);
    u32 rcon = 1;
    for (int i = 8; i < 60; i++)
    {
        u32 t = w[i - 1];
        if (i % 8 == 0)
        {
            t = SustituyePalabra(t >> 8 | t << 24) ^ rcon;
            rcon <<= 1;
        }
        else if (i % 8 == 4)
            t = SustituyePalabra(t);
        w[i] = w[i - 8] ^ t;
    }
    memcpy(l->rondas, w, sizeof(l->rondas));
    memset(w, 0, sizeof(w));
    vst1q_u8(l->h, vrbitq_u8(Bloque(l, vdupq_n_u8(0))));
}

static inline uint8x16_t Cuenta(const u8 nonce[12], u32 n)
{
    u8 b[16];
    memcpy(b, nonce, 12);
    n = __builtin_bswap32(n);
    memcpy(b + 12, &n, 4);
    return vld1q_u8(b);
}

static void Mezcla(const CifraLlave *l, const u8 nonce[12], const u8 *datos, size_t n, u8 *salida)
{
    u32 c = 2;
    for (; n >= 64; datos += 64, salida += 64, n -= 64, c += 4)
    {
        uint8x16_t a = Cuenta(nonce, c), b = Cuenta(nonce, c + 1), d = Cuenta(nonce, c + 2), e = Cuenta(nonce, c + 3);
        for (int i = 0; i < 13; i++)
        {
            const uint8x16_t k = vld1q_u8(l->rondas[i]);
            a = vaesmcq_u8(vaeseq_u8(a, k));
            b = vaesmcq_u8(vaeseq_u8(b, k));
            d = vaesmcq_u8(vaeseq_u8(d, k));
            e = vaesmcq_u8(vaeseq_u8(e, k));
        }
        const uint8x16_t k = vld1q_u8(l->rondas[13]), u = vld1q_u8(l->rondas[14]);
        const uint8x16x4_t p = vld1q_u8_x4(datos);
        uint8x16x4_t s;
        s.val[0] = veorq_u8(p.val[0], veorq_u8(vaeseq_u8(a, k), u));
        s.val[1] = veorq_u8(p.val[1], veorq_u8(vaeseq_u8(b, k), u));
        s.val[2] = veorq_u8(p.val[2], veorq_u8(vaeseq_u8(d, k), u));
        s.val[3] = veorq_u8(p.val[3], veorq_u8(vaeseq_u8(e, k), u));
        vst1q_u8_x4(salida, s);
    }
    for (; n; c++)
    {
        u8 k[16];
        vst1q_u8(k, Bloque(l, Cuenta(nonce, c)));
        const size_t toma = n < 16 ? n : 16;
        for (size_t i = 0; i < toma; i++)
            salida[i] = datos[i] ^ k[i];
        datos += toma, salida += toma, n -= toma;
    }
}

static uint8x16_t Sello(const CifraLlave *l, const u8 nonce[12], const void *extra, size_t nExtra, const u8 *cifrado, size_t n)
{
    const uint8x16_t h = vld1q_u8(l->h);
    uint8x16_t y = Suma(vdupq_n_u8(0), h, (const u8 *)extra, nExtra);
    y = Suma(y, h, cifrado, n);
    const u64 largos[2] = {__builtin_bswap64((u64)nExtra * 8), __builtin_bswap64((u64)n * 8)};
    y = Suma(y, h, (const u8 *)largos, 16);
    return veorq_u8(vrbitq_u8(y), Bloque(l, Cuenta(nonce, 1)));
}

void Cifra_Sella(const CifraLlave *l, const u8 nonce[12], const void *extra, size_t nExtra, const u8 *datos, size_t n, u8 *salida, u8 sello[16])
{
    Mezcla(l, nonce, datos, n, salida);
    vst1q_u8(sello, Sello(l, nonce, extra, nExtra, salida, n));
}

bool Cifra_Abre(const CifraLlave *l, const u8 nonce[12], const void *extra, size_t nExtra, const u8 *datos, size_t n, u8 *salida, const u8 sello[16])
{
    const uint8x16_t dif = veorq_u8(Sello(l, nonce, extra, nExtra, datos, n), vld1q_u8(sello));
    if (vmaxvq_u8(dif) != 0)
        return false;
    Mezcla(l, nonce, datos, n, salida);
    return true;
}

// ---- PBKDF2-SHA256 ------------------------------------------------------------------------------
static const u32 K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
static const u32 Inicio[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

typedef struct
{
    uint32x4_t a, b;
} Estado;

static inline Estado Vuelta(Estado e, uint32x4_t w0, uint32x4_t w1, uint32x4_t w2, uint32x4_t w3)
{
    uint32x4_t a = e.a, b = e.b;
    for (int i = 0; i < 64; i += 4)
    {
        const uint32x4_t t = vaddq_u32(w0, vld1q_u32(K + i)), antes = a;
        a = vsha256hq_u32(a, b, t);
        b = vsha256h2q_u32(b, antes, t);
        const uint32x4_t n = i < 48 ? vsha256su1q_u32(vsha256su0q_u32(w0, w1), w2, w3) : w0;
        w0 = w1, w1 = w2, w2 = w3, w3 = n;
    }
    return (Estado){vaddq_u32(e.a, a), vaddq_u32(e.b, b)};
}
static inline uint32x4_t Lee(const u8 *p)
{
    return vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p)));
}
static Estado VueltaDe(Estado e, const u8 p[64])
{
    return Vuelta(e, Lee(p), Lee(p + 16), Lee(p + 32), Lee(p + 48));
}

void Cifra_Deriva(const char *texto, const char *sal, u32 vueltas, u8 salida[64])
{
    u8 dentro[64], fuera[64];
    memset(dentro, 0x36, 64);
    memset(fuera, 0x5c, 64);
    for (int i = 0; texto[i] && i < 64; i++)
        dentro[i] ^= (u8)texto[i], fuera[i] ^= (u8)texto[i];
    const Estado cero = {vld1q_u32(Inicio), vld1q_u32(Inicio + 4)};
    const Estado hi = VueltaDe(cero, dentro), ho = VueltaDe(cero, fuera);
    const u32 relleno[8] = {0x80000000, 0, 0, 0, 0, 0, 0, (64 + 32) * 8};
    const uint32x4_t r0 = vld1q_u32(relleno), r1 = vld1q_u32(relleno + 4);
    const size_t n = strlen(sal); // up to 51
    for (int parte = 0; parte < 2; parte++)
    {
        u8 primero[64] = {0};
        memcpy(primero, sal, n);
        primero[n + 3] = (u8)(parte + 1);
        primero[n + 4] = 0x80;
        const u32 bits = (u32)(64 + n + 4) * 8;
        primero[62] = (u8)(bits >> 8), primero[63] = (u8)bits;
        Estado u = VueltaDe(hi, primero);
        u = Vuelta(ho, u.a, u.b, r0, r1);
        Estado t = u;
        for (u32 i = 1; i < vueltas; i++)
        {
            u = Vuelta(hi, u.a, u.b, r0, r1);
            u = Vuelta(ho, u.a, u.b, r0, r1);
            t.a = veorq_u32(t.a, u.a), t.b = veorq_u32(t.b, u.b);
        }
        vst1q_u8(salida + parte * 32, vrev32q_u8(vreinterpretq_u8_u32(t.a)));
        vst1q_u8(salida + parte * 32 + 16, vrev32q_u8(vreinterpretq_u8_u32(t.b)));
    }
    memset(dentro, 0, 64);
    memset(fuera, 0, 64);
}
