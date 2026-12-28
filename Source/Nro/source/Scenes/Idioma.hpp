// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#pragma once
#include <cstring>
#include <string>
#include <switch.h>

// Spanish when the console is in Spanish, English otherwise.
namespace Idioma
{
inline bool Es = true;

inline void Detectar()
{
    u64 code = 0;
    if (R_FAILED(setInitialize()))
        return;
    if (R_SUCCEEDED(setGetSystemLanguage(&code)))
        Es = std::strncmp(reinterpret_cast<const char *>(&code), "es", 2) == 0;
    setExit();
}

inline const char *L(const char *es, const char *en)
{
    return Es ? es : en;
}

// A message of the network code or the host module in the interface's language; an unknown one stays as it is.
inline std::string Tr(const std::string &text)
{
    if (!Es)
        return text;
    static constexpr const char *Messages[][2] = {
        {"Starting...", "Empezando…"},
        {"Looking for the Switch on this network...", "Buscando la Switch en tu red…"},
        {"Found the Switch on this network. Connecting...", "La encontramos en tu red. Conectando…"},
        {"Contacting the server...", "Hablando con el servidor…"},
        {"Waking the Switch...", "Llamando a la Switch…"},
        {"Waiting for the Switch to respond...", "Esperando que responda la Switch…"},
        {"Connecting to the Switch...", "Conectando con la Switch…"},
        {"Starting the video stream...", "Preparando la imagen…"},
        {"The console is already connected to another device.", "Esa Switch ya está conectada a otro equipo."},
        {"A Switch with that Session ID is on this network, but the password was wrong.", "Encontramos esa Switch, pero la clave no es correcta."},
        {"The connection to the console ended.", "La otra Switch cerró la sala o se quedó sin internet."},
        {"Video: never received hello from the console.", "La Switch no mandó la imagen. Vuelve a intentarlo."},
        {"Video: never received the handshake response from the console.", "La Switch no mandó la imagen. Vuelve a intentarlo."},
        {"Video: the console rejected the handshake", "La otra Switch no aceptó la conexión. Usen la misma versión en las dos."},
        {"Nobody answered that ID and password.", "Nadie respondió con ese ID y clave. Revísalos, y que la sala siga abierta."},
        {"Couldn't look up the server name", "No encontramos el servidor. Revisa tu internet y el servidor en Ajustes."},
        {"No console is registered with that Session ID and Password.", "No hay ninguna sala con ese ID y clave. Revisa que esté abierta en la otra Switch."},
        {"Couldn't reach the server", "No pudimos llegar al servidor. Revisa tu internet y el servidor en Ajustes."},
        {"The console didn't answer.", "La Switch no respondió. Revisa que esté encendida, con la sala abierta y sin otro equipo conectado."},
        {"Couldn't parse the console's address", "La otra Switch dio una dirección que no entendimos. Vuelve a intentarlo."},
        {"Couldn't open a local socket", "Esta Switch no pudo abrir la conexión. Cierra la app y ábrela de nuevo."},
        {"Couldn't connect to the Switch. The network", "No pudimos conectar. Tu red puede estar bloqueando la conexión: prueba con otra red o con datos del celular."},
        {"Could not reach the public networks", "No pudimos llegar a las redes públicas. Revisa tu internet."},
        {"Could not reach the rendezvous server", "No pudimos llegar al servidor. Revisa tu internet."},
        {"Unexpected server reply", "El servidor respondió algo que no entendimos."},
        {"Your Session ID was already taken", "Tu ID ya estaba en uso, así que te dimos un código nuevo."},
        {"Your Session ID was more than 60 days old", "Tu código tenía más de 60 días, así que te dimos uno nuevo."},
        {"The console is too busy to open the room", "La consola está muy cargada para abrir la sala. Cierra el juego o reinicia, y prueba otra vez."},
        {"The console is too busy to stream", "La consola está muy cargada para transmitir ese juego. Cerramos la sala para que el juego siga."},
        {"Could not create the file on the SD card.", "No se pudo crear el archivo en la SD."},
        {"Writing the file failed", "No se pudo guardar. La SD puede estar llena o protegida."},
    };
    for (const auto &message : Messages)
        if (text.compare(0, std::strlen(message[0]), message[0]) == 0)
            return message[1];
    return text;
}
} // namespace Idioma
