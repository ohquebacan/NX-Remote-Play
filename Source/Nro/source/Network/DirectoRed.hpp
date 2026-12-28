// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#pragma once
#include "Directo.hpp"
#include "../HostProtocol/network_list.h"

// The public networks that pass the sealed letters (RedPublica.cs): MQTT and Nostr over secure WebSockets, all of them driven by one thread.
namespace Network::Directo
{
int64_t AhoraUs();
int Azar(void *, unsigned char *b, size_t n);
std::string Hex(const uint8_t *p, size_t n);
std::string Base64(const uint8_t *p, size_t n);
bool DeBase64(const std::string &s, Bytes &b);

// The networks to use now: the list on the SD card, or the ones built in.
ListaRedes Lista();
// Keeps a list that was just downloaded, for this app and for the host module. False: it was not usable, and the one there stays.
bool GuardaLista(const std::string &texto);

struct Llegada
{
    std::string red;
    Bytes carta;
};
class Red;
class Redes
{
  public:
    Redes(const std::string &buzon, Registro log);
    ~Redes();
    // Waits up to `ms` for any network (or for `otro`, a socket of the caller) and moves every one of them on.
    void Paso(int ms, int otro);
    size_t Abiertas() const;
    void Publica(const Bytes &carta);
    std::vector<Llegada> Llegadas();
    // The time according to those networks: a console's clock may be far off, and both they and the other side refuse old letters.
    int64_t Hora() const;

  private:
    std::string buzon;
    Registro log;
    std::vector<std::unique_ptr<Red>> redes;
    int64_t desde;
    std::string evento; // the letter as Nostr wants it, signed once
    Bytes firmada;
};
} // namespace Network::Directo
