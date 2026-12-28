// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <netinet/in.h>
#include <mbedtls/ecp.h>
#include <mbedtls/gcm.h>

// Joining a room with its ID and password and no server of anybody's: the C++ side of Source/Desktop/Directo (see "Conectar sin
// servidor" in CAMBIOS-OQB.md; both must speak exactly the same). This Switch leaves a sealed letter in a mailbox of public networks, the
// computer with the other Switch answers, and both then reach each other directly over UDP. Only IPv4: the console has no IPv6.
namespace Network::Directo
{
using Registro = std::function<void(const std::string &)>;
using Bytes = std::vector<uint8_t>;

struct Entrada
{
    std::string tipo;
    sockaddr_in dir{};
};
struct Carta
{
    std::string tipo, yo, para;
    bool cambia = false;
    Bytes publica;
    std::vector<Entrada> entradas;
};

// What both sides derive from the code: the mailbox's name and the key that seals the letters.
struct Codigo
{
    std::string buzon;
    uint8_t clave[32] = {};
    void De(const std::string &id, const std::string &password);
    Bytes Sella(const std::string &datos) const;
    bool Abre(const Bytes &carta, std::string &datos) const;
};

// The direct, encrypted path. One thread calls Bombea(), which does all the receiving and the repeating; any thread may write.
class Tunel
{
  public:
    Tunel();
    ~Tunel();
    Tunel(const Tunel &) = delete;
    Tunel &operator=(const Tunel &) = delete;

    // How this console looks from outside. False = still asking.
    bool Mira();
    bool Valido() const { return s4 >= 0; }
    int Socket() const { return s4; }
    bool Cambia() const { return cambia; }
    const std::vector<Entrada> &Entradas() const { return entradas; }
    Bytes Publica() const;

    bool Abre(const Codigo &codigo, const Carta &otra, const std::string &miNumero, const std::atomic<bool> &cancela);
    const std::string &Camino() const { return nombre; }
    uint32_t Lejos() const { return camino.hacia.sin_addr.s_addr; }

    using Datagrama = std::function<void(const uint8_t *, size_t)>;
    // Waits up to `ms` for packets and handles them. False once the tunnel is closed.
    bool Bombea(int ms, const Datagrama &llega);
    // Bytes of the stream that arrived: > 0, 0 = nothing yet, -1 = closed.
    long Lee(uint8_t *a, size_t n);
    bool Escribe(const uint8_t *p, size_t n);
    void MandaDatagrama(const uint8_t *p, size_t n);

  private:
    struct Via
    {
        int por = -1;
        sockaddr_in hacia{};
        int64_t cuando = 0;
    };
    struct Pieza
    {
        Bytes datos;
        int64_t enviada = 0;
        int veces = 0;
    };
    struct Pregunta
    {
        sockaddr_in a{};
        uint8_t q[20] = {};
        bool contestada = false;
    };
    bool Llaves(const Codigo &codigo, const Bytes &publica, const std::string &invitado, const std::string &dueno);
    bool Manda(int por, const sockaddr_in &hacia, uint8_t tipo, const uint8_t *cuerpo = nullptr, size_t n = 0);
    void Trata(int por, const sockaddr_in &de, const uint8_t *p, size_t n, const Datagrama &llega);
    bool Estrena(uint64_t cuenta, bool &nuevo);
    void Elegir();
    void Recibe(int ms, const Datagrama &llega);
    void LlegaTramo(const uint8_t *p, size_t n);
    void LlegaRecibido(const uint8_t *p, size_t n);
    void MandaTramo(uint32_t numero, const Pieza &p);
    void Empuja();
    void Cuida();
    const Entrada *Suya(const sockaddr_in &d) const;

    int s4 = -1;
    std::vector<int> abanico;
    std::vector<Entrada> entradas, suyas;
    bool cambia = false;
    // asking the mirrors
    std::vector<Pregunta> preguntas;
    std::vector<sockaddr_in> vistas;
    int64_t miraDesde = 0, miraEnvio = 0, miraFin = 0;
    bool mirado = false;

    mutable std::recursive_mutex m;
    mbedtls_ecp_group grupo;
    mbedtls_mpi secreta;
    mbedtls_ecp_point punto;
    mbedtls_gcm_context manda, recibe;
    bool conLlaves = false, abierto = false, listo = false, cerrado = false;
    uint64_t cuentaManda = 0, mayor = 0, vistos[64] = {};
    std::map<std::string, Via> caminos;
    Via camino;
    std::string nombre;
    int64_t oido = 0, latido = 0;

    std::deque<Bytes> porMandar, entrantes;
    size_t leido = 0;
    std::map<uint32_t, Pieza> enVuelo;
    std::map<uint32_t, Bytes> adelantadas;
    uint32_t siguienteManda = 0, siguienteRecibe = 0;
    int suVentana = 2048;
    double srtt = 100, varia = 50;
    bool medido = false;
};

// Knocks on the code's mailbox from a thread of its own, so the search of the local network goes on meanwhile.
class Invitado
{
  public:
    Invitado(const std::string &id, const std::string &password, Registro log);
    ~Invitado();
    enum class Respuesta
    {
        Nada,
        Si,
        Lleno
    };
    Respuesta Espera(int ms, const std::atomic<bool> &cancela);
    // After an answer: opens the tunnel. Null = the two connections cannot reach each other.
    std::shared_ptr<Tunel> Conecta(const std::atomic<bool> &cancela);

  private:
    void Corre();
    void Para();
    const std::string id, password;
    Registro log;
    Codigo codigo;
    std::string yo;
    std::shared_ptr<Tunel> tunel;
    std::mutex m;
    std::condition_variable cv;
    bool contestado = false, lleno = false, termino = false, fallido = false;
    Carta respuesta;
    std::atomic<bool> fin{false};
    std::thread hilo;
};
} // namespace Network::Directo
