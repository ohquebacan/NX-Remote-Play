// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#include "Directo.hpp"
#include "DirectoRed.hpp"
#include "DnsClient.hpp"

#include <algorithm>
#include <arm_neon.h>
#include <arpa/inet.h>
#include <chrono>
#include <cstring>
#include <ctime>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <mbedtls/base64.h>
#include <mbedtls/ecdh.h>
#include <mbedtls/md.h>
#include <nlohmann/json.hpp>
#include <switch.h>

namespace Network::Directo
{
int64_t AhoraUs()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static int64_t AhoraMs()
{
    return AhoraUs() / 1000;
}
int Azar(void *, unsigned char *b, size_t n)
{
    randomGet(b, n);
    return 0;
}
std::string Hex(const uint8_t *p, size_t n)
{
    static const char d[] = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++)
    {
        s += d[p[i] >> 4];
        s += d[p[i] & 15];
    }
    return s;
}
std::string Base64(const uint8_t *p, size_t n)
{
    size_t largo = 0;
    std::string s((n + 2) / 3 * 4 + 1, '\0');
    mbedtls_base64_encode((unsigned char *)s.data(), s.size(), &largo, p, n);
    s.resize(largo);
    return s;
}
bool DeBase64(const std::string &s, Bytes &b)
{
    size_t largo = 0;
    b.resize(s.size() / 4 * 3 + 3);
    if (mbedtls_base64_decode(b.data(), b.size(), &largo, (const unsigned char *)s.data(), s.size()) != 0)
        return false;
    b.resize(largo);
    return true;
}

// ---- The code ---------------------------------------------------------------------------
// SHA-256 with the processor's own instructions: the key takes 2.4 million of these blocks, on purpose (see Buzon.cs), which the
// library's portable version would need several seconds for.
static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
struct Estado
{
    uint32x4_t a, b;
};
static inline Estado Bloque(Estado e, uint32x4_t w0, uint32x4_t w1, uint32x4_t w2, uint32x4_t w3)
{
    uint32x4_t a = e.a, b = e.b;
    for (int i = 0; i < 64; i += 4)
    {
        const uint32x4_t t = vaddq_u32(w0, vld1q_u32(K + i));
        const uint32x4_t antes = a;
        a = vsha256hq_u32(a, b, t);
        b = vsha256h2q_u32(b, antes, t);
        if (i < 48)
        {
            const uint32x4_t n = vsha256su1q_u32(vsha256su0q_u32(w0, w1), w2, w3);
            w0 = w1, w1 = w2, w2 = w3, w3 = n;
        }
        else
            w0 = w1, w1 = w2, w2 = w3;
    }
    return {vaddq_u32(e.a, a), vaddq_u32(e.b, b)};
}
static inline uint32x4_t Carga(const uint8_t *p)
{
    return vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p)));
}
static const uint32_t Inicio[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

void Codigo::De(const std::string &id, const std::string &password)
{
    std::string texto = id + password;
    for (char &c : texto)
        c = (char)toupper((unsigned char)c);
    uint8_t dentro[64], fuera[64]; // the code is 10 characters, shorter than one block
    memset(dentro, 0x36, 64);
    memset(fuera, 0x5c, 64);
    for (size_t i = 0; i < texto.size() && i < 64; i++)
        dentro[i] ^= (uint8_t)texto[i], fuera[i] ^= (uint8_t)texto[i];
    const Estado cero{vld1q_u32(Inicio), vld1q_u32(Inicio + 4)};
    const Estado hi = Bloque(cero, Carga(dentro), Carga(dentro + 16), Carga(dentro + 32), Carga(dentro + 48));
    const Estado ho = Bloque(cero, Carga(fuera), Carga(fuera + 16), Carga(fuera + 32), Carga(fuera + 48));
    const uint32_t relleno[8] = {0x80000000, 0, 0, 0, 0, 0, 0, (64 + 32) * 8};
    const uint32x4_t r0 = vld1q_u32(relleno), r1 = vld1q_u32(relleno + 4);
    const auto mac = [&](Estado u) {
        u = Bloque(hi, u.a, u.b, r0, r1);
        return Bloque(ho, u.a, u.b, r0, r1);
    };

    static const char Sal[] = "OQB Remote Play directo 1";
    uint8_t k[64];
    for (int parte = 0; parte < 2; parte++)
    {
        uint8_t primero[64] = {};
        const size_t n = sizeof(Sal) - 1;
        memcpy(primero, Sal, n);
        primero[n + 3] = (uint8_t)(parte + 1);
        primero[n + 4] = 0x80;
        const uint32_t bits = (uint32_t)(64 + n + 4) * 8;
        primero[62] = (uint8_t)(bits >> 8), primero[63] = (uint8_t)bits;
        Estado u = Bloque(hi, Carga(primero), Carga(primero + 16), Carga(primero + 32), Carga(primero + 48));
        u = Bloque(ho, u.a, u.b, r0, r1);
        Estado t = u;
        for (int i = 1; i < 600000; i++)
        {
            u = mac(u);
            t.a = veorq_u32(t.a, u.a), t.b = veorq_u32(t.b, u.b);
        }
        vst1q_u8(k + parte * 32, vrev32q_u8(vreinterpretq_u8_u32(t.a)));
        vst1q_u8(k + parte * 32 + 16, vrev32q_u8(vreinterpretq_u8_u32(t.b)));
    }
    buzon = Hex(k, 16);
    memcpy(clave, k + 32, 32);
}
Bytes Codigo::Sella(const std::string &datos) const
{
    Bytes b(28 + datos.size());
    randomGet(b.data(), 12);
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, clave, 256);
    mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, datos.size(), b.data(), 12, (const uint8_t *)buzon.data(), buzon.size(),
                              (const uint8_t *)datos.data(), b.data() + 28, 16, b.data() + 12);
    mbedtls_gcm_free(&g);
    return b;
}
bool Codigo::Abre(const Bytes &carta, std::string &datos) const
{
    if (carta.size() < 29 || carta.size() > 49152)
        return false;
    datos.assign(carta.size() - 28, '\0');
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, clave, 256);
    const int r = mbedtls_gcm_auth_decrypt(&g, datos.size(), carta.data(), 12, (const uint8_t *)buzon.data(), buzon.size(), carta.data() + 12, 16,
                                           carta.data() + 28, (uint8_t *)datos.data());
    mbedtls_gcm_free(&g);
    return r == 0;
}

// ---- Letters ----------------------------------------------------------------------------
static bool Igual(const sockaddr_in &a, const sockaddr_in &b)
{
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}
static sockaddr_in Direccion(uint32_t ip, uint16_t puerto)
{
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = ip;
    a.sin_port = htons(puerto);
    return a;
}
static std::string Escribe(const Carta &c, int64_t hora)
{
    nlohmann::json j;
    j["v"] = 1, j["t"] = c.tipo, j["yo"] = c.yo, j["para"] = c.para, j["hora"] = hora, j["cambia"] = c.cambia;
    j["pub"] = Base64(c.publica.data(), c.publica.size());
    auto dir = nlohmann::json::array();
    for (const auto &e : c.entradas)
    {
        char ip[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, &e.dir.sin_addr, ip, sizeof(ip));
        dir.push_back(nlohmann::json::array({e.tipo, ip, (int)ntohs(e.dir.sin_port)}));
    }
    j["dir"] = dir;
    return j.dump();
}
static bool Lee(const std::string &texto, int64_t hora, Carta &c)
{
    const auto j = nlohmann::json::parse(texto, nullptr, false);
    const auto cadena = [&](const char *k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
    if (!j.is_object() || !j.contains("v") || j["v"] != 1 || !j.contains("hora") || !j["hora"].is_number_integer() ||
        std::llabs(hora - j["hora"].get<int64_t>()) > 15 * 60)
        return false;
    c.tipo = cadena("t"), c.yo = cadena("yo"), c.para = cadena("para");
    c.cambia = j.contains("cambia") && j["cambia"] == true;
    if (c.yo.size() != 24 || !DeBase64(cadena("pub"), c.publica))
        return false;
    if (j.contains("dir") && j["dir"].is_array())
        for (const auto &e : j["dir"])
        {
            if (c.entradas.size() >= 8 || !e.is_array() || e.size() < 3 || !e[0].is_string() || !e[1].is_string() || !e[2].is_number_integer())
                continue;
            const int64_t puerto = e[2].get<int64_t>();
            in_addr ip{};
            if (puerto < 1 || puerto > 65535 || inet_pton(AF_INET, e[1].get<std::string>().c_str(), &ip) != 1)
                continue; // IPv6 addresses are of no use here
            const uint8_t primero = (uint8_t)(ntohl(ip.s_addr) >> 24);
            if (primero == 0 || primero == 127 || primero >= 224)
                continue;
            c.entradas.push_back({e[0].get<std::string>(), Direccion(ip.s_addr, (uint16_t)puerto)});
        }
    return true;
}

// ---- The tunnel -------------------------------------------------------------------------
enum : uint8_t
{
    Toca = 1,
    Responde = 2,
    Elige = 3,
    Datos = 4,
    Tramo = 5,
    Recibido = 6,
    Cierra = 7,
    Latido = 8
};
constexpr int Puertas = 120, TirosPorVuelta = 20, Trozo = 1150, VentanaRecibe = 2048, Repeticiones = 4096;
constexpr int64_t Silencio = 9000;
static const uint8_t SpkiP256[26] = {0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01,
                                     0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00};

static void Pon32(uint8_t *p, uint32_t v)
{
    memcpy(p, &v, 4);
}
static uint32_t Saca32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}
static int Nuevo(int memoria)
{
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
        return -1;
    if (memoria)
        setsockopt(s, SOL_SOCKET, SO_RCVBUF, &memoria, sizeof(memoria));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    const int f = fcntl(s, F_GETFL, 0);
    if (f < 0 || fcntl(s, F_SETFL, f | O_NONBLOCK) < 0 || bind(s, (sockaddr *)&a, sizeof(a)) < 0)
    {
        close(s);
        return -1;
    }
    return s;
}
static uint32_t IpPropia()
{
    uint32_t ip = 0;
    if (R_SUCCEEDED(nifmInitialize(NifmServiceType_User)))
    {
        u32 a = 0, x = 0, y = 0, z = 0, w = 0;
        if (R_SUCCEEDED(nifmGetCurrentIpConfigInfo(&a, &x, &y, &z, &w)))
            ip = a;
        nifmExit();
    }
    return ip;
}

Tunel::Tunel()
{
    mbedtls_ecp_group_init(&grupo);
    mbedtls_mpi_init(&secreta);
    mbedtls_ecp_point_init(&punto);
    mbedtls_gcm_init(&manda);
    mbedtls_gcm_init(&recibe);
    mbedtls_ecp_group_load(&grupo, MBEDTLS_ECP_DP_SECP256R1);
    if (mbedtls_ecp_gen_keypair(&grupo, &secreta, &punto, Azar, nullptr) != 0)
        return;
    s4 = Nuevo(1 << 18);
    if (s4 < 0)
        return;
    sockaddr_in mia{};
    socklen_t n = sizeof(mia);
    const uint32_t ip = IpPropia();
    if (ip && getsockname(s4, (sockaddr *)&mia, &n) == 0)
        entradas.push_back({"casa", Direccion(ip, ntohs(mia.sin_port))});
}
Tunel::~Tunel()
{
    if (abierto && !cerrado)
        for (int i = 0; i < 3; i++)
        {
            Manda(camino.por, camino.hacia, Cierra);
            svcSleepThread(15ULL * 1000 * 1000);
        }
    std::lock_guard<std::recursive_mutex> l(m);
    if (s4 >= 0)
        close(s4);
    for (int s : abanico)
        close(s);
    mbedtls_gcm_free(&manda);
    mbedtls_gcm_free(&recibe);
    mbedtls_ecp_point_free(&punto);
    mbedtls_mpi_free(&secreta);
    mbedtls_ecp_group_free(&grupo);
}
Bytes Tunel::Publica() const
{
    Bytes b(SpkiP256, SpkiP256 + 26);
    b.resize(91);
    size_t n = 0;
    mbedtls_ecp_point_write_binary(&grupo, &punto, MBEDTLS_ECP_PF_UNCOMPRESSED, &n, b.data() + 26, 65);
    return b;
}

// Asks public STUN servers for the address and port they see. Different ports for different servers = "cambia".
bool Tunel::Mira()
{
    if (mirado)
        return true;
    const int64_t t = AhoraMs();
    if (!miraDesde)
    {
        const ListaRedes lista = Lista();
        for (int i = 0; i < lista.stuns && i < 4; i++)
        {
            uint32_t ip = 0;
            if (!Dns::ResolveBlocking(lista.stun[i].servidor, ip, 1000))
                continue;
            Pregunta p;
            p.a = Direccion(ip, lista.stun[i].puerto);
            const uint8_t cabeza[8] = {0, 1, 0, 0, 0x21, 0x12, 0xa4, 0x42};
            memcpy(p.q, cabeza, 8);
            randomGet(p.q + 8, 12);
            preguntas.push_back(p);
        }
        miraDesde = AhoraMs();
        miraFin = miraDesde + 1800;
        miraEnvio = 0;
    }
    if (t >= miraEnvio)
    {
        for (const auto &p : preguntas)
            if (!p.contestada)
                sendto(s4, p.q, 20, MSG_DONTWAIT, (const sockaddr *)&p.a, sizeof(p.a));
        miraEnvio = t + 400;
    }
    uint8_t b[1024];
    ssize_t n;
    while ((n = recvfrom(s4, b, sizeof(b), MSG_DONTWAIT, nullptr, nullptr)) > 0)
        for (auto &p : preguntas)
        {
            if (p.contestada || n < 20 || memcmp(b + 8, p.q + 8, 12) != 0)
                continue;
            p.contestada = true;
            for (ssize_t i = 20; i + 12 <= n;)
            {
                const int tipo = b[i] << 8 | b[i + 1], largo = b[i + 2] << 8 | b[i + 3];
                if (tipo == 0x20 && b[i + 5] == 1)
                {
                    uint8_t ip[4];
                    for (int z = 0; z < 4; z++)
                        ip[z] = b[i + 8 + z] ^ p.q[4 + z];
                    vistas.push_back(Direccion(Saca32(ip), (uint16_t)((b[i + 6] << 8 | b[i + 7]) ^ 0x2112)));
                    if (vistas.size() == 2)
                        miraFin = std::min(miraFin, t + 250); // two answers are enough to compare; a third gets a moment more
                    break;
                }
                i += 4 + largo + (-largo & 3);
            }
        }
    if (vistas.size() < 3 && AhoraMs() < miraFin)
        return false;
    mirado = true;
    if (!vistas.empty())
    {
        for (const auto &v : vistas)
            cambia |= v.sin_port != vistas[0].sin_port;
        if (std::none_of(entradas.begin(), entradas.end(), [&](const Entrada &e) { return Igual(e.dir, vistas[0]); }))
            entradas.push_back({"publica", vistas[0]});
    }
    return true;
}

// One key per direction, from both sides' one-use keys and the code: someone who learns the code later cannot open an old session.
bool Tunel::Llaves(const Codigo &codigo, const Bytes &publica, const std::string &invitado, const std::string &dueno)
{
    if (publica.size() != 91 || memcmp(publica.data(), SpkiP256, 26) != 0)
        return false;
    uint8_t junto[64];
    mbedtls_ecp_point suya;
    mbedtls_mpi comun;
    mbedtls_ecp_point_init(&suya);
    mbedtls_mpi_init(&comun);
    const bool bien = mbedtls_ecp_point_read_binary(&grupo, &suya, publica.data() + 26, 65) == 0 && mbedtls_ecp_check_pubkey(&grupo, &suya) == 0 &&
                      mbedtls_ecdh_compute_shared(&grupo, &comun, &suya, &secreta, Azar, nullptr) == 0 &&
                      mbedtls_mpi_write_binary(&comun, junto, 32) == 0;
    mbedtls_ecp_point_free(&suya);
    mbedtls_mpi_free(&comun);
    if (!bien)
        return false;
    memcpy(junto + 32, codigo.clave, 32);
    // HKDF-SHA256
    const auto *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    const std::string sal = invitado + dueno, para = "OQB directo sesion 1";
    uint8_t prk[32], k[64], t[128];
    mbedtls_md_hmac(md, (const uint8_t *)sal.data(), sal.size(), junto, 64, prk);
    memcpy(t, para.data(), para.size());
    t[para.size()] = 1;
    mbedtls_md_hmac(md, prk, 32, t, para.size() + 1, k);
    memcpy(t, k, 32);
    memcpy(t + 32, para.data(), para.size());
    t[32 + para.size()] = 2;
    mbedtls_md_hmac(md, prk, 32, t, 32 + para.size() + 1, k + 32);
    mbedtls_gcm_setkey(&manda, MBEDTLS_CIPHER_ID_AES, k, 256); // this side is always the guest
    mbedtls_gcm_setkey(&recibe, MBEDTLS_CIPHER_ID_AES, k + 32, 256);
    memset(junto, 0, sizeof(junto));
    memset(prk, 0, sizeof(prk));
    memset(k, 0, sizeof(k));
    memset(t, 0, sizeof(t));
    conLlaves = true;
    return true;
}

// Wire format: 8-byte counter, sealed [type][body], 16-byte tag.
bool Tunel::Manda(int por, const sockaddr_in &hacia, uint8_t tipo, const uint8_t *cuerpo, size_t n)
{
    uint8_t claro[1500], paquete[1536], nonce[12] = {};
    if (n + 1 > sizeof(claro))
        return false;
    claro[0] = tipo;
    if (n)
        memcpy(claro + 1, cuerpo, n);
    {
        std::lock_guard<std::recursive_mutex> l(m);
        if (!conLlaves || por < 0)
            return false;
        const uint64_t c = ++cuentaManda;
        memcpy(paquete, &c, 8);
        memcpy(nonce + 4, paquete, 8);
        mbedtls_gcm_crypt_and_tag(&manda, MBEDTLS_GCM_ENCRYPT, n + 1, nonce, 12, nullptr, 0, claro, paquete + 8, 16, paquete + 9 + n);
    }
    return sendto(por, paquete, n + 25, MSG_DONTWAIT, (const sockaddr *)&hacia, sizeof(hacia)) > 0;
}
const Entrada *Tunel::Suya(const sockaddr_in &d) const
{
    for (const auto &e : suyas)
        if (Igual(e.dir, d))
            return &e;
    return nullptr;
}

bool Tunel::Abre(const Codigo &codigo, const Carta &otra, const std::string &miNumero, const std::atomic<bool> &cancela)
{
    suyas = otra.entradas;
    if (!Llaves(codigo, otra.publica, miNumero, otra.yo))
        return false;
    const Entrada *publica = nullptr;
    for (const auto &e : suyas)
        if (e.tipo == "publica")
            publica = &e;
    const int64_t desde = AhoraMs();
    int64_t siguiente = 0;
    for (int vuelta = 0; !listo;)
    {
        const int64_t t = AhoraMs();
        if (cancela || cerrado || t - desde > 20000)
            return false;
        if (t >= siguiente)
        {
            const bool nada = caminos.empty();
            for (const auto &e : suyas)
                Manda(s4, e.dir, Toca);
            // One side's internet uses a different port for every destination: it opens many doors and the other tries ports until one matches.
            if (nada && publica && cambia != otra.cambia && t - desde > 2500)
            {
                if (cambia)
                {
                    while (abanico.size() < (size_t)Puertas)
                    {
                        const int s = Nuevo(0);
                        if (s < 0)
                            break;
                        abanico.push_back(s);
                    }
                    if (vuelta++ % 10 == 0)
                        for (int s : abanico)
                            Manda(s, publica->dir, Toca);
                }
                else
                    for (int i = 0; i < TirosPorVuelta; i++)
                    {
                        uint16_t azar;
                        randomGet(&azar, 2);
                        Manda(s4, Direccion(publica->dir.sin_addr.s_addr, (uint16_t)(1024 + azar % 64512)), Toca);
                    }
            }
            Elegir();
            siguiente = t + (nada ? 150 : 50);
        }
        Recibe(20, nullptr);
    }
    for (int s : abanico)
        if (s != camino.por)
            close(s);
    abanico.clear();
    if (camino.por != s4) // the door that matched becomes the tunnel's own
    {
        close(s4);
        s4 = camino.por;
        const int memoria = 1 << 18;
        setsockopt(s4, SOL_SOCKET, SO_RCVBUF, &memoria, sizeof(memoria));
    }
    std::lock_guard<std::recursive_mutex> l(m);
    abierto = true;
    oido = AhoraMs();
    return true;
}
// The guest picks: the best path that answered, a moment after the first one did.
void Tunel::Elegir()
{
    int64_t primero = INT64_MAX;
    for (const auto &c : caminos)
        primero = std::min(primero, c.second.cuando);
    if (caminos.empty() || AhoraMs() - primero < 200)
        return;
    auto c = caminos.find("casa");
    if (c == caminos.end())
        c = caminos.find("publica");
    if (c == caminos.end())
        c = caminos.begin();
    nombre = c->first;
    camino = c->second;
    Manda(camino.por, camino.hacia, Elige);
}

void Tunel::Recibe(int ms, const Datagrama &llega)
{
    std::vector<pollfd> fds{{s4, POLLIN, 0}};
    for (int s : abanico)
        fds.push_back({s, POLLIN, 0});
    if (poll(fds.data(), fds.size(), ms) <= 0)
        return;
    for (const auto &f : fds)
    {
        if (!(f.revents & (POLLIN | POLLERR)))
            continue;
        for (int i = 0; i < 128; i++)
        {
            uint8_t b[2048];
            sockaddr_in de{};
            socklen_t largo = sizeof(de);
            const ssize_t n = recvfrom(f.fd, b, sizeof(b), MSG_DONTWAIT, (sockaddr *)&de, &largo);
            if (n < 0)
                break; // nothing more, or a refused packet, which says nothing about the others
            Trata(f.fd, de, b, (size_t)n, llega);
        }
    }
}
void Tunel::Trata(int por, const sockaddr_in &de, const uint8_t *p, size_t n, const Datagrama &llega)
{
    if (n < 25 || n > 1600)
        return;
    uint8_t claro[1600], nonce[12] = {};
    uint64_t cuenta;
    memcpy(&cuenta, p, 8);
    memcpy(nonce + 4, p, 8);
    const size_t largo = n - 24;
    std::unique_lock<std::recursive_mutex> l(m);
    bool nuevo;
    if (!conLlaves || mbedtls_gcm_auth_decrypt(&recibe, largo, nonce, 12, nullptr, 0, p + n - 16, 16, p + 8, claro) != 0 || !Estrena(cuenta, nuevo))
        return;
    oido = AhoraMs();
    const uint8_t tipo = claro[0];
    // The other side's router may move it to another port in mid-session: follow the newest authentic packet.
    if (abierto && nuevo && tipo != Toca && tipo != Responde && (camino.por != por || !Igual(camino.hacia, de)))
        camino.por = por, camino.hacia = de;
    const uint8_t *cuerpo = claro + 1;
    switch (tipo)
    {
    case Toca:
        Manda(por, de, Responde);
        if (!abierto && !Suya(de))
            Manda(por, de, Toca); // an address that was not in the letter
        break;
    case Responde: {
        const Entrada *e = Suya(de);
        const std::string cual = por != s4 ? "abanico" : e ? e->tipo : "nueva";
        if (!caminos.count(cual))
            caminos[cual] = {por, de, AhoraMs()};
        break;
    }
    case Elige:
        listo = true;
        break;
    case Datos:
        l.unlock();
        if (llega)
            llega(cuerpo, largo - 1);
        break;
    case Tramo:
        LlegaTramo(cuerpo, largo - 1);
        break;
    case Recibido:
        LlegaRecibido(cuerpo, largo - 1);
        break;
    case Cierra:
        cerrado = true;
        break;
    }
}
// Each counter is accepted once; anything older than the window is refused.
bool Tunel::Estrena(uint64_t cuenta, bool &nuevo)
{
    nuevo = cuenta > mayor;
    if (nuevo)
    {
        if (cuenta - mayor >= Repeticiones)
            memset(vistos, 0, sizeof(vistos));
        else
            for (uint64_t i = mayor + 1; i <= cuenta; i++)
                vistos[i % Repeticiones / 64] &= ~(1ULL << (i % 64));
        mayor = cuenta;
    }
    else if (mayor - cuenta >= Repeticiones)
        return false;
    uint64_t &casilla = vistos[cuenta % Repeticiones / 64];
    const uint64_t marca = 1ULL << (cuenta % 64);
    if (casilla & marca)
        return false;
    casilla |= marca;
    return true;
}
bool Tunel::Bombea(int ms, const Datagrama &llega)
{
    Recibe(ms, llega);
    Cuida();
    std::lock_guard<std::recursive_mutex> l(m);
    return !cerrado;
}
void Tunel::MandaDatagrama(const uint8_t *p, size_t n)
{
    Via v;
    {
        std::lock_guard<std::recursive_mutex> l(m);
        if (!abierto || cerrado || n > 1440)
            return;
        v = camino;
    }
    Manda(v.por, v.hacia, Datos, p, n);
}

// ---- The reliable stream: numbered pieces, acknowledged with a map of what arrived after the first gap. This side writes very little
// (the handshake and the controls), so it needs none of the speed control of the computer's side.
bool Tunel::Escribe(const uint8_t *p, size_t n)
{
    std::lock_guard<std::recursive_mutex> l(m);
    if (!abierto || cerrado || porMandar.size() > 512)
        return false;
    while (n)
    {
        const size_t trozo = std::min(n, (size_t)Trozo);
        porMandar.emplace_back(p, p + trozo);
        p += trozo;
        n -= trozo;
    }
    Empuja();
    return true;
}
void Tunel::Empuja()
{
    while (!porMandar.empty() && enVuelo.size() < (size_t)std::min(64, suVentana))
    {
        Pieza &z = enVuelo[siguienteManda];
        z.datos = std::move(porMandar.front());
        porMandar.pop_front();
        z.enviada = AhoraUs();
        z.veces = 1;
        MandaTramo(siguienteManda++, z);
    }
}
void Tunel::MandaTramo(uint32_t numero, const Pieza &z)
{
    uint8_t b[4 + Trozo];
    Pon32(b, numero);
    memcpy(b + 4, z.datos.data(), z.datos.size());
    Manda(camino.por, camino.hacia, Tramo, b, 4 + z.datos.size());
}
long Tunel::Lee(uint8_t *a, size_t n)
{
    std::lock_guard<std::recursive_mutex> l(m);
    size_t van = 0;
    while (van < n && !entrantes.empty())
    {
        const Bytes &b = entrantes.front();
        const size_t toma = std::min(n - van, b.size() - leido);
        memcpy(a + van, b.data() + leido, toma);
        van += toma;
        leido += toma;
        if (leido == b.size())
        {
            entrantes.pop_front();
            leido = 0;
        }
    }
    return van ? (long)van : cerrado ? -1 : 0;
}
void Tunel::LlegaTramo(const uint8_t *p, size_t n)
{
    if (n < 5 || n > 4 + (size_t)Trozo)
        return;
    const uint32_t numero = Saca32(p);
    if (numero - siguienteRecibe < (uint32_t)VentanaRecibe && entrantes.size() + adelantadas.size() < (size_t)VentanaRecibe)
        adelantadas.emplace(numero, Bytes(p + 4, p + n));
    for (auto e = adelantadas.find(siguienteRecibe); e != adelantadas.end(); e = adelantadas.find(siguienteRecibe))
    {
        entrantes.push_back(std::move(e->second));
        adelantadas.erase(e);
        siguienteRecibe++;
    }
    uint8_t aviso[38] = {};
    Pon32(aviso, siguienteRecibe);
    const int libre = std::max(1, VentanaRecibe - (int)entrantes.size() - (int)adelantadas.size());
    aviso[4] = (uint8_t)libre, aviso[5] = (uint8_t)(libre >> 8);
    for (const auto &e : adelantadas)
    {
        const uint32_t i = e.first - siguienteRecibe - 1;
        if (i < 256)
            aviso[6 + i / 8] |= (uint8_t)(1 << (i % 8));
    }
    Manda(camino.por, camino.hacia, Recibido, aviso, sizeof(aviso));
}
void Tunel::LlegaRecibido(const uint8_t *p, size_t n)
{
    if (n != 38)
        return;
    const uint32_t hasta = Saca32(p);
    suVentana = std::max(1, p[4] | p[5] << 8);
    uint32_t masAlla = hasta;
    const int64_t t = AhoraUs();
    for (auto e = enVuelo.begin(); e != enVuelo.end();)
    {
        const int d = (int)(e->first - hasta);
        if (!(d < 0 || (d > 0 && d <= 256 && (p[6 + (d - 1) / 8] & 1 << ((d - 1) % 8)))))
        {
            ++e;
            continue;
        }
        if (d > 0)
            masAlla = e->first;
        if (e->second.veces == 1)
        {
            const double r = (double)(t - e->second.enviada) / 1000;
            varia = medido ? varia * .75 + std::abs(srtt - r) * .25 : r / 2;
            srtt = medido ? srtt * .875 + r * .125 : r;
            medido = true;
        }
        e = enVuelo.erase(e);
    }
    // Lost: three newer pieces arrived and it had time to arrive too (packets may overtake each other).
    for (auto &e : enVuelo)
        if ((int)(masAlla - e.first) >= 3 && (double)(t - e.second.enviada) / 1000 > srtt * 1.25 + 4)
        {
            e.second.enviada = t;
            e.second.veces++;
            MandaTramo(e.first, e.second);
        }
    Empuja();
}
// Sends again what got no answer in time, keeps both routers open, and notices when the other side is gone.
void Tunel::Cuida()
{
    std::lock_guard<std::recursive_mutex> l(m);
    if (!abierto || cerrado)
        return;
    const double plazo = std::min(std::max({srtt + 4 * varia, srtt * 1.25 + 30, 60.0}), 1000.0);
    const int64_t us = AhoraUs(), t = us / 1000;
    int van = 0;
    for (auto &e : enVuelo)
    {
        if ((double)(us - e.second.enviada) / 1000 < plazo * std::min(1 << std::min(e.second.veces - 1, 3), 8))
            continue;
        e.second.enviada = us;
        e.second.veces++;
        MandaTramo(e.first, e.second);
        if (++van == 16)
            break;
    }
    if (t - latido >= 1000)
    {
        latido = t;
        Manda(camino.por, camino.hacia, Latido);
    }
    if (t - oido > Silencio)
        cerrado = true;
}

// ---- The guest --------------------------------------------------------------------------
Invitado::Invitado(const std::string &id, const std::string &password, Registro log) : id(id), password(password), log(std::move(log))
{
    uint8_t n[12];
    randomGet(n, 12);
    yo = Hex(n, 12);
    try
    {
        hilo = std::thread(&Invitado::Corre, this);
    }
    catch (const std::system_error &) // the system has no thread left: the server is still there
    {
        termino = true;
        this->log("Direct: no thread available");
    }
}
Invitado::~Invitado()
{
    Para();
}
void Invitado::Para()
{
    fin = true;
    if (hilo.joinable())
        hilo.join();
}
void Invitado::Corre()
{
    int64_t t = AhoraMs();
    codigo.De(id, password);
    log("Direct: key ready in " + std::to_string(AhoraMs() - t) + " ms");
    t = AhoraMs();
    auto camino = std::make_shared<Tunel>();
    Redes redes(codigo.buzon, log);
    Bytes carta;
    int64_t siguiente = 0;
    size_t tenian = 0;
    while (!fin && camino->Valido())
    {
        redes.Paso(20, camino->Mira() ? -1 : camino->Socket());
        for (const auto &sellada : redes.Llegadas())
        {
            std::string texto;
            Carta c;
            if (!codigo.Abre(sellada.carta, texto) || !Lee(texto, redes.Hora(), c) || c.para != yo)
                continue;
            if (c.tipo != "aqui" && c.tipo != "lleno")
                continue;
            log("Direct: answered through " + sellada.red + " after " + std::to_string(AhoraMs() - t) + " ms");
            std::lock_guard<std::mutex> l(m);
            lleno = c.tipo == "lleno";
            respuesta = c;
            contestado = true;
            tunel = camino;
            termino = true;
            cv.notify_all();
            return;
        }
        if (!camino->Mira() || !redes.Abiertas())
            continue;
        if (carta.empty())
        {
            Carta c;
            c.tipo = "toca", c.yo = yo, c.cambia = camino->Cambia(), c.publica = camino->Publica(), c.entradas = camino->Entradas();
            carta = codigo.Sella(Escribe(c, redes.Hora()));
            log(std::string("Direct: knocking after ") + std::to_string(AhoraMs() - t) + " ms" + (c.cambia ? " (this internet changes ports)" : ""));
        }
        // Again every 3 seconds, and at once when another network opens: the first one may not be shared with the other side.
        if (AhoraMs() >= siguiente || redes.Abiertas() > tenian)
        {
            redes.Publica(carta);
            siguiente = AhoraMs() + 3000;
        }
        tenian = redes.Abiertas();
    }
    std::lock_guard<std::mutex> l(m);
    termino = true;
    cv.notify_all();
}
Invitado::Respuesta Invitado::Espera(int ms, const std::atomic<bool> &cancela)
{
    const int64_t hasta = AhoraMs() + ms;
    std::unique_lock<std::mutex> l(m);
    while (!termino && !cancela && AhoraMs() < hasta)
        cv.wait_for(l, std::chrono::milliseconds(50));
    return fallido || !contestado ? Respuesta::Nada : lleno ? Respuesta::Lleno : Respuesta::Si;
}
std::shared_ptr<Tunel> Invitado::Conecta(const std::atomic<bool> &cancela)
{
    Para();
    if (fallido || !contestado || !tunel)
        return nullptr;
    auto t = std::move(tunel);
    if (t->Abre(codigo, respuesta, yo, cancela))
        return t;
    fallido = true;
    return nullptr;
}
} // namespace Network::Directo
