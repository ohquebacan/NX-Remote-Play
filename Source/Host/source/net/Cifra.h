// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#pragma once
// AES-256-GCM and the code's key derivation with the processor's own instructions. The module shares one core with the system while a
// game runs, and the library's portable versions cost that core about ten times more per packet and several seconds per code.
#include <switch.h>

typedef struct
{
    u8 rondas[15][16]; // AES-256 round keys
    u8 h[16];          // GHASH key, in the bit order Gmul uses
} CifraLlave;

void Cifra_Prepara(CifraLlave *l, const u8 clave[32]);
// `salida` may be the same buffer as `datos`. The key is only read: several threads may use the same one.
void Cifra_Sella(const CifraLlave *l, const u8 nonce[12], const void *extra, size_t nExtra, const u8 *datos, size_t n, u8 *salida, u8 sello[16]);
// False (and `salida` is meaningless) when the seal does not match.
bool Cifra_Abre(const CifraLlave *l, const u8 nonce[12], const void *extra, size_t nExtra, const u8 *datos, size_t n, u8 *salida, const u8 sello[16]);

// PBKDF2-SHA256 of a text shorter than one block, 64 bytes out.
void Cifra_Deriva(const char *texto, const char *sal, u32 vueltas, u8 salida[64]);
