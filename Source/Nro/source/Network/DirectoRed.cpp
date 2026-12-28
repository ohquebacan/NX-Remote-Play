// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#include "DirectoRed.hpp"
#include "DnsClient.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <errno.h>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <nlohmann/json.hpp>
#include <switch.h>

namespace Network::Directo
{
constexpr int Clase = 21877; // Nostr: relays pass this kind of event on and do not keep it

// The clock of the networks minus this console's, in seconds.
static std::atomic<int64_t> g_desfase{0};

static int64_t FechaHttp(const std::string &texto) // "Fri, 25 Dec 2026 16:10:19 GMT"
{
    static const char Meses[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char mes[4] = {};
    int dia = 0, ano = 0, h = 0, m = 0, s = 0;
    if (sscanf(texto.c_str(), "%*3s, %d %3s %d %d:%d:%d", &dia, mes, &ano, &h, &m, &s) != 6)
        return 0;
    const char *p = strstr(Meses, mes);
    if (!p)
        return 0;
    const int64_t n = (p - Meses) / 3 + 1, y = ano - (n <= 2), era = y / 400, yoe = y - era * 400;
    const int64_t doy = (153 * (n + (n > 2 ? -3 : 9)) + 2) / 5 + dia - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (era * 146097 + doe - 719468) * 86400 + h * 3600 + m * 60 + s;
}

// ---- One network: TCP, TLS, WebSocket, and then MQTT 3.1.1 or Nostr. Never waits; Paso() does what can be done now.
class Red
{
  public:
    Red(const char *servidor, uint16_t puerto, const char *ruta, bool mqtt, int64_t cuando)
        : nombre(servidor), puerto(puerto), ruta(ruta), mqtt(mqtt), cuando(cuando)
    {
    }
    ~Red() { Cierra(); }

    const std::string nombre;
    std::deque<Bytes> llegadas;
    std::string fallo; // why the last attempt ended; read and cleared by the owner
    bool Abierta() const { return lista; }
    int Socket() const { return s; }
    bool EsperaEscribir() const { return s >= 0 && (fase == Conectando || !salida.empty()); }

    void Paso(const std::string &buzon)
    {
        const int64_t t = AhoraUs() / 1000;
        if (s < 0)
        {
            if (t >= cuando)
                Empieza(t);
            return;
        }
        if (!lista && t - desde > 15000)
            return Falla("no answer");
        if (fase == Conectando)
        {
            pollfd p{s, POLLOUT, 0};
            if (poll(&p, 1, 0) <= 0)
                return;
            int error = 0;
            socklen_t n = sizeof(error);
            getsockopt(s, SOL_SOCKET, SO_ERROR, &error, &n);
            if (error)
                return Falla(strerror(error));
            fase = Cifrando;
        }
        if (fase == Cifrando)
        {
            const int r = mbedtls_ssl_handshake(&ssl);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
                return;
            if (r != 0)
                return Falla("TLS " + std::to_string(r));
            uint8_t llave[16];
            randomGet(llave, 16);
            salida = "GET " + std::string(ruta) + " HTTP/1.1\r\nHost: " + nombre + (puerto == 443 ? "" : ":" + std::to_string(puerto)) +
                     "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + Base64(llave, 16) + "\r\nSec-WebSocket-Version: 13\r\n" +
                     (mqtt ? "Sec-WebSocket-Protocol: mqtt\r\n" : "") + "\r\n";
            fase = Subiendo;
        }
        Vacia();
        Lee(buzon);
        if (s >= 0 && lista && mqtt && t - latido > 25000)
        {
            latido = t;
            Envia(std::string("\xC0\x00", 2));
        }
    }
    void Publica(const std::string &buzon, const Bytes &carta, const std::string &evento)
    {
        if (!lista)
            return;
        if (mqtt)
            Envia(Paquete(0x30, Texto("oqbdirecto/" + buzon) + std::string(carta.begin(), carta.end())));
        else
            Envia(evento);
    }

  private:
    enum
    {
        Conectando,
        Cifrando,
        Subiendo,
        Hablando
    } fase = Conectando;
    const uint16_t puerto;
    const char *const ruta;
    const bool mqtt;
    int64_t cuando, desde = 0, latido = 0, espera = 4000;
    int s = -1;
    bool lista = false;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config config;
    std::string salida, entrada, mensaje, junto;
    size_t intento = 0; // bytes offered to a write that could not finish: TLS wants the same ones again

    static int Manda(void *c, const unsigned char *b, size_t n)
    {
        const ssize_t r = send(((Red *)c)->s, b, n, MSG_DONTWAIT | MSG_NOSIGNAL);
        return r >= 0 ? (int)r : errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? MBEDTLS_ERR_SSL_WANT_WRITE : -1;
    }
    static int Recibe(void *c, unsigned char *b, size_t n)
    {
        const ssize_t r = recv(((Red *)c)->s, b, n, MSG_DONTWAIT);
        return r >= 0 ? (int)r : errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? MBEDTLS_ERR_SSL_WANT_READ : -1;
    }
    void Empieza(int64_t t)
    {
        uint32_t ip = 0;
        cuando = t + espera;
        if (!Dns::ResolveBlocking(nombre, ip, 1000))
        {
            fallo = "name not found";
            return;
        }
        s = socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0)
            return;
        fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
        mbedtls_ssl_init(&ssl);
        mbedtls_ssl_config_init(&config);
        mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
        // The certificate is not checked: a console's clock and its list of authorities are often out of date, and nothing here rests on it.
        // These networks belong to strangers anyway, so the letters are sealed with the code before they get this far.
        mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_NONE);
        mbedtls_ssl_conf_min_version(&config, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);
        mbedtls_ssl_conf_rng(&config, Azar, nullptr);
        mbedtls_ssl_set_bio(&ssl, this, Manda, Recibe, nullptr);
        if (mbedtls_ssl_setup(&ssl, &config) != 0 || mbedtls_ssl_set_hostname(&ssl, nombre.c_str()) != 0)
            return Falla("no memory");
        fase = Conectando;
        desde = latido = AhoraUs() / 1000;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = ip;
        a.sin_port = htons(puerto);
        if (connect(s, (sockaddr *)&a, sizeof(a)) != 0 && errno != EINPROGRESS && errno != EWOULDBLOCK && errno != EAGAIN)
            Falla(strerror(errno));
    }
    void Cierra()
    {
        if (s < 0)
            return;
        close(s);
        s = -1;
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&config);
        lista = false;
        intento = 0;
        salida.clear(), entrada.clear(), mensaje.clear(), junto.clear();
    }
    void Falla(const std::string &porque)
    {
        Cierra();
        fallo = porque;
        cuando = AhoraUs() / 1000 + espera;
        espera = std::min<int64_t>(espera * 2, 60000);
    }
    void Vacia()
    {
        while (s >= 0 && !salida.empty())
        {
            if (!intento)
                intento = std::min(salida.size(), (size_t)8192);
            const int r = mbedtls_ssl_write(&ssl, (const unsigned char *)salida.data(), intento);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
                return;
            if (r <= 0)
                return Falla("write " + std::to_string(r));
            salida.erase(0, (size_t)r);
            intento = 0;
        }
    }
    // One whole WebSocket message, masked as a client must.
    void Trama(uint8_t tipo, const std::string &datos)
    {
        std::string b(1, (char)(0x80 | tipo));
        if (datos.size() < 126)
            b += (char)(0x80 | datos.size());
        else if (datos.size() < 65536)
            b += (char)(0x80 | 126), b += (char)(datos.size() >> 8), b += (char)datos.size();
        else
            return;
        char m[4];
        randomGet(m, 4);
        b.append(m, 4);
        const size_t inicio = b.size();
        b += datos;
        for (size_t i = 0; i < datos.size(); i++)
            b[inicio + i] ^= m[i & 3];
        salida += b;
        Vacia();
    }
    void Envia(const std::string &datos) { Trama(mqtt ? 2 : 1, datos); }

    void Lee(const std::string &buzon)
    {
        unsigned char b[4096];
        while (s >= 0)
        {
            const int r = mbedtls_ssl_read(&ssl, b, sizeof(b));
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
                break;
            if (r <= 0)
                return Falla("closed " + std::to_string(r));
            entrada.append((const char *)b, (size_t)r);
            if (entrada.size() > (1u << 19))
                return Falla("oversized message");
            while (s >= 0 && Una(buzon))
                ;
        }
    }
    // Handles one piece of what arrived; false when it is not complete yet.
    bool Una(const std::string &buzon)
    {
        if (fase == Subiendo)
        {
            const size_t fin = entrada.find("\r\n\r\n");
            if (fin == std::string::npos)
                return false;
            std::string cabeza = entrada.substr(0, fin + 2);
            entrada.erase(0, fin + 4);
            if (cabeza.find(" 101") > 12)
            {
                Falla("refused: " + cabeza.substr(0, std::min<size_t>(cabeza.find("\r\n"), 40)));
                return false;
            }
            for (const char *campo : {"\r\nDate: ", "\r\ndate: "})
                if (const size_t d = cabeza.find(campo); d != std::string::npos)
                    if (const int64_t hora = FechaHttp(cabeza.substr(d + 8, 29)))
                        g_desfase = hora - (int64_t)time(nullptr);
            fase = Hablando;
            if (mqtt)
            {
                uint8_t n[10];
                randomGet(n, 10);
                Envia(Paquete(0x10, Texto("MQTT") + std::string("\x04\x02\x00\x3c", 4) + Texto("o" + Hex(n, 10))));
            }
            else // limit 0: only letters sent from now on
                Envia("[\"REQ\",\"s\",{\"kinds\":[" + std::to_string(Clase) + "],\"#x\":[\"" + buzon + "\"],\"limit\":0}]");
            return true;
        }
        const auto *p = (const uint8_t *)entrada.data();
        if (entrada.size() < 2)
            return false;
        size_t i = 2;
        uint64_t largo = p[1] & 127;
        if (largo == 126)
        {
            if (entrada.size() < 4)
                return false;
            largo = (uint64_t)p[2] << 8 | p[3];
            i = 4;
        }
        else if (largo == 127)
        {
            if (entrada.size() < 10)
                return false;
            largo = 0;
            for (; i < 10; i++)
                largo = largo << 8 | p[i];
        }
        if (largo > (1u << 18) || (p[1] & 0x80))
        {
            Falla("invalid message");
            return false;
        }
        if (entrada.size() < i + largo)
            return false;
        const uint8_t tipo = p[0] & 15;
        const bool ultima = p[0] & 0x80;
        const std::string datos = entrada.substr(i, (size_t)largo);
        entrada.erase(0, i + (size_t)largo);
        if (tipo == 8)
        {
            Falla("closed by the network");
            return false;
        }
        if (tipo == 9)
            Trama(10, datos);
        if (tipo >= 8)
            return true;
        mensaje += datos;
        if (mensaje.size() > (1u << 18))
        {
            Falla("oversized message");
            return false;
        }
        if (!ultima)
            return true;
        const std::string todo = std::move(mensaje);
        mensaje.clear();
        if (mqtt)
        {
            junto += todo;
            while (s >= 0 && Mqtt(buzon))
                ;
        }
        else
            Nostr(todo);
        return true;
    }
    static std::string Texto(const std::string &t) { return std::string{(char)(t.size() >> 8), (char)t.size()} + t; }
    static std::string Paquete(uint8_t tipo, const std::string &cuerpo)
    {
        std::string b(1, (char)tipo);
        size_t n = cuerpo.size();
        do
        {
            const uint8_t d = n % 128;
            n /= 128;
            b += (char)(n ? d | 128 : d);
        } while (n);
        return b + cuerpo;
    }
    bool Mqtt(const std::string &buzon)
    {
        const auto *p = (const uint8_t *)junto.data();
        size_t largo = 0, i = 1;
        for (int giro = 0;; giro += 7)
        {
            if (i >= junto.size())
                return false;
            if (giro > 21)
            {
                Falla("invalid packet");
                return false;
            }
            largo |= (size_t)(p[i] & 127) << giro;
            if (!(p[i++] & 128))
                break;
        }
        if (junto.size() < i + largo)
            return false;
        const int tipo = p[0] >> 4;
        const std::string c = junto.substr(i, largo);
        junto.erase(0, i + largo);
        const auto *q = (const uint8_t *)c.data();
        if (tipo == 2)
        {
            if (largo < 2 || q[1] != 0)
                Falla("refused the connection");
            else
                Envia(Paquete(0x82, std::string("\x00\x01", 2) + Texto("oqbdirecto/" + buzon) + std::string(1, '\0')));
        }
        else if (tipo == 9)
        {
            if (largo < 3 || q[2] == 0x80)
                Falla("refused the mailbox");
            else
                Lista();
        }
        else if (tipo == 3 && largo >= 2)
        {
            const size_t inicio = 2 + (q[0] << 8 | q[1]);
            if (inicio <= largo)
                llegadas.emplace_back(q + inicio, q + largo);
        }
        return s >= 0;
    }
    void Nostr(const std::string &texto)
    {
        const auto j = nlohmann::json::parse(texto, nullptr, false);
        if (!j.is_array() || j.size() < 2 || !j[0].is_string())
            return;
        const std::string tipo = j[0].get<std::string>();
        if (tipo == "EOSE")
            Lista();
        else if (tipo == "CLOSED")
            Falla("closed the mailbox");
        else if (tipo == "EVENT" && j.size() > 2 && j[2].is_object() && j[2].contains("content") && j[2]["content"].is_string())
        {
            Bytes b;
            if (DeBase64(j[2]["content"].get<std::string>(), b))
                llegadas.push_back(std::move(b));
        }
    }
    void Lista()
    {
        lista = true;
        espera = 4000;
    }
};

// ---- Nostr's signature (BIP-340 over secp256k1), with a throwaway key: it identifies nobody and protects nothing.
static void Sha(const std::string &d, uint8_t h[32])
{
    mbedtls_sha256_ret((const unsigned char *)d.data(), d.size(), h, 0);
}
static std::string Etiqueta(const char *t, const std::string &d)
{
    uint8_t h[32];
    Sha(t, h);
    const std::string e((const char *)h, 32);
    Sha(e + e + d, h);
    return {(const char *)h, 32};
}
static std::string Evento(const std::string &buzon, const Bytes &carta, int64_t hora)
{
    mbedtls_ecp_group g;
    mbedtls_ecp_point p, r;
    mbedtls_mpi d, k, e;
    mbedtls_ecp_group_init(&g);
    mbedtls_ecp_point_init(&p), mbedtls_ecp_point_init(&r);
    mbedtls_mpi_init(&d), mbedtls_mpi_init(&k), mbedtls_mpi_init(&e);
    const auto bytes = [](const mbedtls_mpi &v) {
        std::string b(32, '\0');
        mbedtls_mpi_write_binary(&v, (unsigned char *)b.data(), 32);
        return b;
    };
    std::string salida;
    // Both points must have an even Y; the opposite scalar gives the same X with the other Y.
    bool bien = mbedtls_ecp_group_load(&g, MBEDTLS_ECP_DP_SECP256K1) == 0 && mbedtls_ecp_gen_keypair(&g, &d, &p, Azar, nullptr) == 0 &&
                mbedtls_ecp_gen_keypair(&g, &k, &r, Azar, nullptr) == 0;
    if (bien && mbedtls_mpi_get_bit(&p.Y, 0))
        bien = mbedtls_mpi_sub_mpi(&d, &g.N, &d) == 0;
    if (bien && mbedtls_mpi_get_bit(&r.Y, 0))
        bien = mbedtls_mpi_sub_mpi(&k, &g.N, &k) == 0;
    if (bien)
    {
        const std::string px = bytes(p.X), rx = bytes(r.X), publica = Hex((const uint8_t *)px.data(), 32);
        const std::string texto = Base64(carta.data(), carta.size()), etiquetas = "[[\"x\",\"" + buzon + "\"]]", cuando = std::to_string(hora);
        uint8_t id[32];
        Sha("[0,\"" + publica + "\"," + cuando + "," + std::to_string(Clase) + "," + etiquetas + ",\"" + texto + "\"]", id);
        const std::string reto = Etiqueta("BIP0340/challenge", rx + px + std::string((const char *)id, 32));
        bien = mbedtls_mpi_read_binary(&e, (const unsigned char *)reto.data(), 32) == 0 && mbedtls_mpi_mul_mpi(&e, &e, &d) == 0 &&
               mbedtls_mpi_add_mpi(&e, &e, &k) == 0 && mbedtls_mpi_mod_mpi(&e, &e, &g.N) == 0;
        const std::string firma = rx + bytes(e);
        if (bien)
            salida = "[\"EVENT\",{\"id\":\"" + Hex(id, 32) + "\",\"pubkey\":\"" + publica + "\",\"created_at\":" + cuando + ",\"kind\":" +
                     std::to_string(Clase) + ",\"tags\":" + etiquetas + ",\"content\":\"" + texto + "\",\"sig\":\"" +
                     Hex((const uint8_t *)firma.data(), 64) + "\"}]";
    }
    mbedtls_mpi_free(&d), mbedtls_mpi_free(&k), mbedtls_mpi_free(&e);
    mbedtls_ecp_point_free(&p), mbedtls_ecp_point_free(&r);
    mbedtls_ecp_group_free(&g);
    return salida;
}

#ifndef REDES_SD
#define REDES_SD "sdmc:"
#endif
static std::mutex g_listaTurno;
static std::string LeeArchivo()
{
    std::string s;
    if (FILE *f = fopen(REDES_SD REDES_PATH, "rb"))
    {
        s.resize(REDES_FILE_MAX + 1);
        s.resize(fread(s.data(), 1, s.size(), f));
        fclose(f);
    }
    return s;
}
ListaRedes Lista()
{
    std::lock_guard<std::mutex> l(g_listaTurno);
    const std::string s = LeeArchivo();
    ListaRedes lista;
    Redes_Read(&lista, s.data(), s.size());
    return lista;
}
bool GuardaLista(const std::string &texto)
{
    ListaRedes lista;
    if (!Redes_Read(&lista, texto.data(), texto.size()))
        return false;
    std::lock_guard<std::mutex> l(g_listaTurno);
    if (LeeArchivo() == texto)
        return true;
    // Written in one go over the old one: a file cut short has no last line and is not used.
    FILE *f = fopen(REDES_SD REDES_PATH, "wb");
    if (!f)
        return false;
    const bool bien = fwrite(texto.data(), 1, texto.size(), f) == texto.size();
    return fclose(f) == 0 && bien;
}

// The other side keeps some of them open; one in common is enough. The later ones start only if the first have not brought an answer.
Redes::Redes(const std::string &buzon, Registro log) : buzon(buzon), log(std::move(log)), desde(AhoraUs() / 1000)
{
    const ListaRedes lista = Lista();
    // The console is in the first MQTT ones; a computer, in all of them.
    for (int i = 0; i < REDES_PER_KIND; i++)
    {
        const int retraso = i == 0 ? 0 : i == 1 ? 1500 : 3000;
        if (i < lista.mqtts)
            redes.push_back(std::make_unique<Red>(lista.mqtt[i].servidor, lista.mqtt[i].seguro, lista.mqtt[i].ruta, true, desde + (i < 2 ? 0 : 1500)));
        if (i < lista.nostrs && i < 5)
            redes.push_back(std::make_unique<Red>(lista.nostr[i].servidor, lista.nostr[i].seguro, lista.nostr[i].ruta, false, desde + retraso));
    }
}
Redes::~Redes() = default;
int64_t Redes::Hora() const
{
    return (int64_t)time(nullptr) + g_desfase;
}
size_t Redes::Abiertas() const
{
    return (size_t)std::count_if(redes.begin(), redes.end(), [](const auto &r) { return r->Abierta(); });
}
void Redes::Paso(int ms, int otro)
{
    std::vector<pollfd> fds;
    if (otro >= 0)
        fds.push_back({otro, POLLIN, 0});
    for (const auto &r : redes)
        if (r->Socket() >= 0)
            fds.push_back({r->Socket(), (short)(POLLIN | (r->EsperaEscribir() ? POLLOUT : 0)), 0});
    if (fds.empty())
        svcSleepThread((uint64_t)ms * 1000 * 1000);
    else
        poll(fds.data(), fds.size(), ms);
    for (auto &r : redes)
    {
        const bool estaba = r->Abierta();
        r->Paso(buzon);
        if (!estaba && r->Abierta())
            log("Direct: " + r->nombre + " ready at " + std::to_string(AhoraUs() / 1000 - desde) + " ms");
        if (!r->fallo.empty())
        {
            log("Direct: " + r->nombre + ": " + r->fallo);
            r->fallo.clear();
        }
    }
}
void Redes::Publica(const Bytes &carta)
{
    if (carta != firmada)
    {
        firmada = carta;
        evento = Evento(buzon, carta, Hora());
    }
    for (auto &r : redes)
        r->Publica(buzon, carta, evento);
}
std::vector<Llegada> Redes::Llegadas()
{
    std::vector<Llegada> v;
    for (auto &r : redes)
    {
        for (auto &b : r->llegadas)
            v.push_back({r->nombre, std::move(b)});
        r->llegadas.clear();
    }
    return v;
}
} // namespace Network::Directo
