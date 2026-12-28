// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using System;
using System.Collections.Generic;
using System.Globalization;

namespace NxRemotePlay.Client.Core;

// The interface in Spanish or English (OH! QUE BACAN fork). New texts are written in both languages where they are used, with
// Idioma.L("español", "English"); messages that come from the shared connection code stay in English there and are looked up here
// when they are shown.
internal static class Idioma
{
    // "" = the computer's language, "es" or "en" (Options.Language)
    public static bool Es { get; private set; }

    public static void Aplicar(string? elegido) =>
        Es = (string.IsNullOrEmpty(elegido) ? CultureInfo.CurrentUICulture.TwoLetterISOLanguageName : elegido) == "es";

    public static string L(string es, string en) => Es ? es : en;

    static readonly Dictionary<string, string> Mensajes = new(StringComparer.Ordinal)
    {
        ["Ready"] = "En línea",
        ["Local network"] = "En tu red",
        ["Internet"] = "Por internet",
        ["Looking for the Switch on this network..."] = "Buscando la Switch en tu red…",
        ["If macOS asks for access to your local network, allow it."] = "Si macOS pide acceso a la red local, permítelo.",
        ["macOS is blocking the connection to the Switch. Allow OQB Remote Play in System Settings, Privacy & Security, Local Network."] = "macOS bloquea la conexión con la Switch. Activa OQB Remote Play en Ajustes, Privacidad y seguridad, Red local.",
        ["That Switch is not on this network."] = "Esa Switch no está en tu red. Para entrar desde fuera, enciende Conectar por internet en Ajustes, Conexión.",
        ["Nobody answered that ID and password."] = "Nadie respondió a ese ID y clave. Revisa que estén bien y que la sala siga abierta en el otro equipo.",
        ["The two connections could not reach each other directly."] = "Encontramos la sala, pero tu internet y el de la otra persona no lograron conectarse. Prueben con otra red.",
        ["Waking the Switch..."] = "Llamando a la Switch…",
        ["Waiting for the Switch to respond..."] = "Esperando que responda la Switch…",
        ["Connecting to the Switch..."] = "Conectando con la Switch…",
        ["The Switch did not offer UDP media; using the TCP connection."] = "Conectando por otro camino…",
        ["Media over UDP"] = "Recibiendo la imagen…",
        ["Enter the five-character Session ID and Password shown on the Switch."] = "Escribe el ID y la clave que salen en la Switch. Son cinco letras o números cada uno.",
        ["The server has no IPv4 address."] = "El servidor no tiene una dirección que podamos usar.",
        ["No Switch is hosting with that ID and password."] = "No hay ninguna sala con ese ID y clave. Revisa que la sala esté abierta en la otra Switch.",
        ["The Switch did not answer. Check that Hosting is enabled and it is available."] = "La Switch no respondió. Revisa que esté encendida y con la sala abierta.",
        ["The Switch is already connected to another device."] = "Esa Switch ya está conectada a otro equipo.",
        ["The Switch returned an invalid authentication challenge."] = "La Switch respondió algo que no entendimos. Vuelve a intentarlo.",
        ["The Switch password was incorrect."] = "La clave no es correcta.",
        ["The connection closed."] = "La conexión se cerró.",
        ["The server response was too long."] = "El servidor respondió algo que no entendimos.",
        ["The connection to the Switch ended."] = "Se cortó la conexión con la Switch.",
        ["Invalid media header length."] = "Llegaron datos dañados de la Switch.",
        ["Invalid media packet."] = "Llegaron datos dañados de la Switch.",
        ["The Switch did not accept the USB connection (it may still be closing the previous session). Reconnecting automatically."] = "La Switch todavía está cerrando la conexión anterior. Lo intentamos de nuevo solos.",
        ["The Switch's USB connection ended."] = "Se cortó la conexión USB con la Switch.",
        ["The host route is expired or invalid."] = "El código ya venció. Pide uno nuevo.",
        ["Switch ownership recovery is not configured."] = "Esta Switch todavía no puede abrir una sala.",
        ["Missing bridge address."] = "No pudimos saber la dirección de esta computadora.",
        ["The Switch has no Session ID yet; try again in a moment."] = "La Switch todavía no tiene un código. Prueba en un momento.",
        ["Rendezvous needs the updated server to set up bridge ownership."] = "El servidor necesita actualizarse para abrir la sala.",
        ["Bridge server has no IPv4 address."] = "El servidor no tiene una dirección que podamos usar.",
        ["Browser WebRTC needs an even UDP port from 2 to 65534."] = "El puerto de video debe ser un número par entre 2 y 65534.",
        ["The USB driver install was cancelled. Press USB Switch to try again."] = "Cancelaste el controlador USB. Entra otra vez a Conectar por USB para instalarlo.",
        ["USB driver installed. Unplug the USB cable and plug it back in."] = "Controlador USB instalado. Desconecta el cable y vuelve a ponerlo.",
        ["USB driver installed. Restart Windows if the Switch is not found."] = "Controlador USB instalado. Reinicia Windows si no encuentra la Switch.",
        ["USB driver installed."] = "Controlador USB instalado.",
        ["The downloaded USB driver did not match its expected checksum, so it was not installed."] = "El controlador USB se bajó mal y no lo instalamos.",
        ["The downloaded USB driver is missing its installer file."] = "El controlador USB se bajó incompleto.",
        ["A task was canceled."] = "La conexión se canceló o tardó demasiado.",
        ["The operation was canceled."] = "La conexión se canceló o tardó demasiado.",
        ["Checking..."] = "Buscando…",
        ["Up to date"] = "Al día",
        ["Could not check"] = "No se pudo revisar",
        ["Not checked"] = "Sin revisar",
        ["Installed"] = "Instalada",
        ["Not installed"] = "Sin instalar",
        // picture upscaling (Upscaling/UpscaleLadder.cs)
        ["Off"] = "No",
        ["Smooth"] = "Suave",
        ["Sharpen"] = "Nítida",
        ["Cartoon and anime"] = "Dibujos y anime",
        ["AI for games"] = "IA para juegos",
        ["AI for video and photos"] = "IA para video y fotos",
        ["AI for anime"] = "IA para anime",
        ["Standard"] = "Normal",
        ["Light"] = "Ligera",
        ["Medium"] = "Media",
        ["Max"] = "Máxima",
        ["High"] = "Alta",
        ["A clean, even enlargement with no sharpening tricks. The lightest choice."] = "Agranda parejo, sin retoques. La más ligera.",
        ["Crisper edges and text. Light on any graphics card."] = "Bordes y letras más claros. Va bien en cualquier tarjeta.",
        ["Cleans up and sharpens drawn outlines, for cartoon-style games. Can smooth away fine texture."] = "Limpia los contornos en juegos con estilo de dibujo. Puede borrar detalles finos.",
        ["The NVIDIA driver's own AI enhancement. RTX cards only, and it must be switched on in the NVIDIA app (RTX Video Enhancement, Super Resolution). Its effect is mild; set its quality to 4 there (not Auto) for the strongest result. The AI for games levels are usually crisper on game pictures."] = "La mejora de la propia NVIDIA. Solo en tarjetas RTX, y hay que activarla en la app de NVIDIA (RTX Video, calidad 4).",
        ["A neural network trained on game footage rebuilds lost detail. Higher levels look better but need a stronger graphics card."] = "Una IA entrenada con juegos recupera detalles. Los niveles altos se ven mejor, pero piden más tarjeta gráfica.",
        ["A neural network for natural-looking pictures, good at cleaning up video compression. Higher levels need a stronger graphics card."] = "Una IA para imágenes naturales. Limpia bien los bloques del video. Los niveles altos piden más tarjeta gráfica.",
        ["Large networks for drawn animation. The heaviest choices: they need a powerful graphics card to keep up."] = "Para animación dibujada. Son las más pesadas: piden una tarjeta gráfica potente.",
    };

    static readonly (string En, string Es)[] Comienzos =
    {
        ("Update available: ", "Hay una nueva: "),
        ("Bridge Mode • ", "Sala abierta • "),
        ("USB • Browser sharing ready", "Conectada por USB"),
        ("USB Viewer: setting up bridge ownership", "Preparando la sala (solo la primera vez)"),
        ("USB Viewer: connecting bridge", "Preparando la sala…"),
        ("USB Viewer: bridge acknowledgement lost", "La sala se cerró. Desconecta y vuelve a conectar"),
        ("USB Viewer: reconnecting", "Volviendo a conectar…"),
        ("USB Viewer", "Conectada por USB"),
        ("Bridge paused", "La sala está en pausa: no llega la imagen por USB"),
        ("Native hosting unavailable", "No se pudo abrir la sala. Lo intentamos de nuevo"),
        ("Connection refused", "El servidor no aceptó la conexión."),
        ("No such host is known", "No encontramos el servidor. Revisa tu internet."),
        ("nodename nor servname provided", "No encontramos el servidor. Revisa tu internet."),
        ("Network is unreachable", "No hay internet."),
        ("No route to host", "No hay camino hasta la Switch. Revisa tu red."),
    };

    // A message from the shared code in the interface's language; one that is not known stays as it is.
    public static string Tr(string? text)
    {
        if (string.IsNullOrEmpty(text) || !Es) return text ?? "";
        if (Mensajes.TryGetValue(text, out var es)) return es;
        foreach (var (en, start) in Comienzos)
            if (text.StartsWith(en, StringComparison.Ordinal)) return start.EndsWith(' ') ? start + text[en.Length..] : start;
        return text;
    }
}
