// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#pragma once
// AES-128 (counter mode and GCM) and SHA-1 with the processor's own instructions: what browsers use, and Cifra.h does not have. For the
// same reason as there: every packet of the picture goes through it.
#include <switch.h>

void Rtc_Ctr(const u8 llave[16], u8 iv[16], u8 *d, size_t n);
void Rtc_GcmSella(const u8 llave[16], const u8 nonce[12], const u8 *extra, size_t nExtra, const u8 *d, size_t n, u8 *out, u8 sello[16]);
// False, with nothing written, when the seal does not match. `out` may be `d`.
bool Rtc_GcmAbre(const u8 llave[16], const u8 nonce[12], const u8 *extra, size_t nExtra, const u8 *d, size_t n, u8 *out, const u8 sello[16]);
// SHA-1 of up to three pieces, one after the other.
void Rtc_Sha1(const void *a, size_t na, const void *b, size_t nb, const void *c, size_t nc, u8 out[20]);
