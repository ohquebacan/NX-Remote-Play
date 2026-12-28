# Cambios de OH! QUÉ BACÁN

Basado en NX Remote Play 1.0.0-beta.2, de ElectroTamp (GPL-2.0). Cambios del 24 al 28 de diciembre de 2026.

## Switch

El módulo `4E5852656D6F7465` está recompilado con Atmosphère 1.12.3. El oficial usa 1.12.2, que solo reconoce hasta el firmware 23.5, y por eso se cerraba al encender en 23.6. La app lleva el logo nuevo; el resto del paquete es el oficial.

Para compilarlo, con devkitPro y las herramientas de Atmosphère:

```bash
git clone -b 1.12.3 https://github.com/Atmosphere-NX/Atmosphere.git
cd Atmosphere
git apply ../Source/Host/atmosphere-patch/nxrp-libstratosphere.patch
cp -R ../Source/Host stratosphere/nxremoteplay
make -C libraries/libstratosphere nx_release
make -C stratosphere/nxremoteplay ATMOSPHERE_CHECKED_LIBSTRATOSPHERE=1 CONFIG_JSON=nxremoteplay.json nx_release
```

### Menos hilos (`+oqb.3`)

Los programas del sistema comparten 608 hilos. Con varios módulos encendidos casi no queda ninguno, y al abrir un juego mientras se transmite la consola se cerraba con un error. El módulo pasó de 24 hilos a 19 en reposo.

- `Source/Host/source/hidplus/con_manager.cpp`, `sysmodule/main.c`, `modes/PunchProbe.c`, `modes/PunchProbe.h`: los controles por red, los botones y el espejo de controles usan un solo hilo. Si no hay hilos para otra persona, se rechaza su conexión en vez de cerrar la consola.
- `Source/Host/source/modes/UsbAuto.c`: dos hilos del USB se crean solo cuando se conecta un equipo por cable.
- `Source/Host/source/nxrp_layers.cpp`, `nxrp_video/applet_mitm_dbgpump.cpp`: los hilos opcionales solo se crean si quedan al menos 12 libres.
- `Source/Host/source/nxrp_video/applet_mitm_am.cpp`, `nxrp_video_runtime.cpp`: un hilo menos, y se reintenta la conexión con `appletOE` si está ocupada al encender.
- `Source/Host/source/nxrp_video/applet_mitm_log.cpp`, `applet_mitm_log.hpp`, `applet_mitm_service.cpp`: el registro anota cuántos hilos usa cada programa.

### Diseño nuevo (`+oqb.4`)

- `Source/Nro/source/Scenes/SceneHost.cpp`, `Common.hpp`, `main.cpp`, `UI/UI.cpp`, `UI/UI.hpp`, `Scenes/Estilo.hpp` e `Idioma.hpp` (nuevos), `romfs/`: la app de la consola usa el mismo diseño que las de Mac y Windows, en español o inglés según el idioma de la consola. Al salir de un juego con B se cierra la conexión.
- `Source/Nro/source/Platform/Regreso.hpp` (nuevo), `main.cpp`, `Scenes/Scenes.hpp`: si otra app la abre con `--volver "sdmc:/ruta.nro"`, al salir regresa a esa app.
- `Source/Nro/source/Network/UpdateCheck.cpp`, `UpdateCheck.hpp`: busca versiones nuevas en esta página y distingue `+oqb.N`.
- `Source/Host/source/hidplus/con_manager.cpp`, `con_manager.hpp`: cada jugador tiene un control de otro color.

### La sala se cierra sola (`+oqb.5`)

- `Source/Host/source/modes/PunchWake.c`, `Viewers.c`, `Viewers.h`: si la sala está abierta y nadie se conecta en 5 minutos, se cierra. No se cierra con alguien conectado, con el cable a una computadora ni con la app abierta en pantalla.
- `Source/Nro/source/Scenes/SceneHost.cpp`: «Cierre automático» en Ajustes, para apagarlo o encenderlo. Se guarda en `/config/nxremoteplay/auto_close.txt`.
- `Source/Nro/source/Network/LogExport.cpp`: el registro anota ese ajuste.

## Mac

La app de escritorio funciona en Mac con chip Apple. `deps-mac.sh` prepara las bibliotecas y `build-mac.sh` arma la app.

- `Source/Desktop/Platform/DynamicLibraryLoader.cs`: carga las bibliotecas de Mac.
- `Source/Desktop/Platform/Resources.cs`: guarda los ajustes en la carpeta del usuario.
- `Source/Desktop/Platform/Specific.Mac/MacDesktop.cs` (nuevo): elegir carpeta y copiar capturas.
- `Source/Desktop/Platform/Specific.Win/WinUsbDriver.cs`, `Source/Desktop/Program.cs`, `Source/Desktop/GUI/DesktopView.cs`, `Source/Desktop/GUI/DesktopStreamUi.cs`: lo que es solo de Windows no se usa en Mac.
- `Source/Desktop/Core/UpdateCheck.cs`: en Mac busca versiones nuevas en esta página.

La cámara virtual no está disponible en Mac.

## Mac y Windows (`+oqb.2`)

Las dos apps comparten código y diseño, en español e inglés.

- `Source/Desktop/GUI/DesktopOqb.cs`, `DesktopPaginas.cs`, `DesktopAjustes.cs`, `DesktopJuego.cs` y `Source/Desktop/Core/Idioma.cs` (nuevos): ventanas y textos.
- `Source/Desktop/GUI/DesktopView.cs`, `DesktopStreamUi.cs`, `DesktopTextInput.cs`, `PlayerCore.cs`, `Components/SDLContext.cs`, `Source/Desktop/App/ClientApp.cs`, `Program.cs`, `Core/Options.cs`, `Upscaling/UpscaleMenu.cs`: usan el diseño nuevo.
- `Source/Desktop/Platform/DynamicLibraryLoader.cs`: en Mac busca bien las bibliotecas de video. En `+oqb.1` no se veía el juego.
- `Source/Desktop/Targets/FileOutput/Mp4ShownVideo.cs`: en Mac graba con el codificador de Apple.
- `Source/Desktop/Core/UpdateCheck.cs`: busca versiones nuevas en esta página y distingue `+oqb.N`.

### Correcciones (`+oqb.3`)

- `Source/Desktop/GUI/DesktopTextInput.cs`, `DesktopView.cs`, `DesktopPaginas.cs`: el ID ya no se borra al escribir la clave.
- `Source/Desktop/Sources/PunchSource.cs`, `Bridge/DesktopPunchHost.cs`: en Mac ya conecta por internet, y avisa si falta el permiso de red local.
- `Source/Desktop/Core/Idioma.cs`: los textos de esos avisos.

### Imágenes nuevas (`+oqb.4`)

- `Source/Desktop/GUI/DesktopOqb.cs`, `DesktopPaginas.cs` y `Source/Desktop/Platform/Resources/Desktop/` (`cable_casa.png`, `cable_usb.png`, `consola_sala.png`, `consola_juego.png`): cable y consola nuevos. En la app de la Switch y en la página del navegador, la misma consola.

## Invitar por Wi-Fi y cable que se corta (`+oqb.4`)

- `Source/Desktop/GUI/DesktopView.cs`, `DesktopJuego.cs`, `DesktopStreamUi.cs`, `Bridge/DesktopBrowserSession.cs`: Invitar también funciona con la Switch por Wi-Fi. El enlace se abre solo al tocar Invitar, y el invitado usa el puesto de esta computadora.
- `Source/Desktop/Sources/PunchSource.cs`, `UdpmClient.cs`: pide una imagen completa cuando entra un invitado.
- `Source/Desktop/GUI/DesktopRespaldo.cs`: si el cable se corta tres veces seguidas, sigue por Wi-Fi con la misma Switch.

## Conectar sin servidor (`+oqb.4`)

Las apps de Mac y Windows se encuentran con el ID y la clave por redes públicas y se conectan directo entre ellas. Si no lo logran, usan el servidor, como antes.

- `Source/Desktop/Directo/` (nuevo): `RedPublica.cs` (Nostr y MQTT), `Buzon.cs` (mensajes cifrados con el código), `Tunel.cs` (conexión directa y cifrada) y `Directo.cs` (la une a la sala).
- `Source/Desktop/Bridge/DesktopBridgeSession.cs`, `NativeForwarder.cs`, `Source/Desktop/GUI/DesktopView.cs`, `DesktopJuego.cs`: la sala se abre aunque el servidor no responda, y nadie sale del juego si el servidor se cae.
- `Source/Desktop/Sources/PunchSource.cs`: para entrar busca en la red de casa, luego directo y al final por el servidor.
- `Source/Desktop/Core/Options.cs`, `GUI/DesktopAjustes.cs`, `Core/Idioma.cs`: el ajuste «Conectar sin servidor» y sus avisos.
- `Source/Desktop/Directo/PuertaWeb.cs` (nuevo) y `Bridge/BrowserRtcHost.cs`: también entran navegadores con solo el código, incluso con datos móviles.
- `Source/Nro/source/Network/Directo.cpp`, `DirectoRed.cpp` (nuevos), `PunchConnector.cpp` y `StreamLoop.inc`: la app de Switch también entra a una sala sin servidor. Si nadie contesta, usa el servidor, como antes.
- `Source/Rendezvous/Web/directo.js` (nuevo) y `app.js`: la página se encuentra con la computadora sin servidor.
- `Source/Rendezvous/pagina-publica.py` (nuevo): arma la copia de la página que se publica y que queda guardada en el teléfono.
- `Source/Desktop/Bridge/UltimaImagen.cs` (nuevo): quien entra mientras la pantalla de la Switch está quieta ve la imagen enseguida.
- `Source/Desktop/Bridge/DesktopBrowserSession.cs`, `Directo/Directo.cs`, `GUI/DesktopJuego.cs` y `DesktopView.cs`: la página también entra con la Switch por Wi-Fi. En la misma red de casa se abre sola al conectar; en una sala por internet, al tocar Invitar. Antes solo contestaba con el cable. Por Wi-Fi en casa, cada invitado del navegador tiene su propio puesto en la Switch (hasta 2), solo con su control; si no queda ninguno, o el módulo no los conoce, comparte el de la computadora y la sala dice «Mac + iPhone» hasta que se libere uno.
- `Source/Host/source/modes/Viewers.c`, `Viewers.h` y `PunchProbe.c`: puestos de solo control. Se piden con `NXLAN1 CONTROL <id>`, no llevan video ni sonido y no crean ningún hilo: los atiende el de quien ya está viendo la imagen, y terminan cuando no queda nadie viéndola. Además, las preguntas repetidas de una misma entrada ya no apartan un segundo puesto durante 8 segundos.
- `Source/Desktop/GUI/DesktopJuego.cs`: un solo QR abre esa página con el código ya puesto, en casa y por internet. El enlace de casa con la dirección de la computadora queda de respaldo.

La idea de encontrarse por redes públicas viene de [Trystero](https://github.com/dmotz/trystero) y la de probar muchos puertos, de [HyperDHT](https://github.com/holepunchto/hyperdht), los dos con licencia MIT.

## Página del navegador (`+oqb.2`)

- `Source/Rendezvous/Web/`: diseño nuevo para entrar y para jugar, en español e inglés (`idioma.js`), con pantalla completa y la opción de llenar la pantalla.
- `Source/Rendezvous/BridgeSignalingServer.cs`: sirve los archivos nuevos y permite buscar actualizaciones.

### Acomodar botones (`+oqb.5`)

- `Source/Rendezvous/Web/pads.js` (nuevo), `app.js`, `index.html`, `app.css`, `idioma.js` y `Source/Rendezvous/BridgeSignalingServer.cs`: cuatro acomodos listos para los botones en pantalla (Normal, Grandes, Pequeños y Retro) y uno propio, con lugar, tamaño y transparencia. Se guarda en el teléfono, aparte para vertical y horizontal.

## Android

Desde la `+oqb.7` no se ofrece app de Android: el teléfono entra por la página del navegador, igual que un iPhone. `Source/Android` queda como estaba en el proyecto original, sin compilar.

## Nombre (`+oqb.4`)

- La app se llama OQB Remote Play en Mac, Windows, Switch y la página web. El crédito a NX Remote Play, de ElectroTamp, y la licencia GPL-2.0 están en «Más información».
- El programa de Mac y Windows pasa a llamarse `OQB-Remote-Play`. No cambian `NX-Remote-Play.nro`, las carpetas de ajustes ni los nombres de las descargas.
- Ya no se muestra el saludo del servidor con el nombre original. Los demás avisos del servidor siguen saliendo.

## Proyecto original más visible (`+oqb.6`)

- `Source/Nro/source/Scenes/SceneHost.cpp`, `Network/UpdateCheck.hpp`: el inicio de la app de Switch nombra a ElectroTamp, y «Más información» lleva el enlace y el QR de su proyecto.
- `Source/Desktop/GUI/DesktopOqb.cs`, `DesktopAjustes.cs`, `Source/Desktop/Core/UpdateCheck.cs`: lo mismo en el inicio y en Ayuda de las apps de Mac y Windows; al tocarlo se abre su proyecto.
- `Source/Rendezvous/Web/index.html`, `app.css`, `idioma.js`: su nombre es un enlace en la página del navegador.
- El módulo de Switch es el mismo de la `+oqb.5`.

## Sin servidor (`+oqb.7`)

La consola ya no usa el servidor del proyecto original, y las apps tampoco lo tienen de respaldo. En Ajustes se puede poner uno propio.

- `Source/Host/source/modes/Directo.c`, `Directo.h`, `Source/Host/source/net/Cifra.c`, `Cifra.h` (nuevos), `modes/PunchWake.c`, `net/server_config.h`: con la sala abierta, el módulo deja y lee mensajes cifrados en dos redes MQTT públicas, y abre una conexión directa y cifrada con cada invitado. No usa hilos nuevos.
- `Source/Host/source/net/network_list.h` (nuevo, con copia en `Source/Nro/source/HostProtocol/`), `Source/Desktop/Directo/ListaRedes.cs` (nuevo), `Source/Rendezvous/Web/redes.txt` (nuevo) y `directo.js`: la lista de redes se publica junto a la página y se puede cambiar sin una versión nueva. Las apps la bajan al abrirse, y la de Switch la deja en `/config/nxremoteplay/networks.txt` para el módulo. Las que vienen dentro quedan de reserva.
- `Source/Desktop/Sources/PunchSource.cs`, `Core/ServerAddress.cs`, `Bridge/DesktopBridgeSession.cs`, `Source/Nro/source/Network/PunchConnector.cpp`, `RendezvousClient.cpp`: sin servidor puesto, no se busca ninguno.

### Menos hilos (`+oqb.7`)

- `Source/Host/source/modes/HostThreads.c`, `HostThreads.h` (nuevos), `UsbAuto.c`, `PunchProbe.c`, `Viewers.c`, `nxrp_layers.cpp`, `nxrp_video/`: el módulo crea los hilos de transmitir al abrir la sala y los devuelve al cerrarla. Si no alcanzan, la sala no se abre y lo avisa, en vez de cerrar la consola.

## El teléfono directo a la Switch (`+oqb.8`)

El navegador de un teléfono entra a la consola sin una Mac o PC en medio, por el Wi-Fi de casa o desde otro internet. El módulo habla WebRTC, lo mismo que usan los navegadores para las videollamadas.

- `Source/Host/source/net/WebRtc.c`, `WebRtc.h`, `WebRtcCifra.c`, `WebRtcCifra.h` (nuevos): lo mínimo de WebRTC, escrito para este módulo: ICE, DTLS 1.2, SRTP y los canales de datos. Reenvía lo que se pierde.
- `Source/Host/source/modes/DirectoWeb.c`, `DirectoWeb.h` (nuevos): la partida con un navegador. Sube o baja la calidad según lo que aguanta su internet.
- `Source/Host/source/modes/Directo.c`, `Directo.h`, `PunchProbe.c`: la sala reconoce a un navegador y le contesta. Con la consola por cable a una computadora no contesta ella, para que no haya dos respuestas.
- `Source/Host/source/modes/Viewers.c`, `Viewers.h`: quitar los controles, echar a alguien y los dispositivos de confianza funcionan igual con un navegador.
- `Source/Rendezvous/Web/directo.js`, `app.js`, `index.html`, `idioma.js`: la página pregunta a la computadora y a la consola, y entra con la primera que contesta.

Cada teléfono usa un hilo de la consola, la mitad que una app, y unos 320 KB de memoria. Hacen falta el módulo y la página de esta versión.

## Aviso de memoria y app de Mac que se actualiza sola (`+oqb.9`)

- `Source/Host/nxremoteplay.json`: el módulo ya no se cierra al abrir la sala cuando a la consola le faltan hilos; ahora muestra el aviso.
- `Source/Host/source/nxrp_video/applet_mitm_donor.cpp`: si el juego abre una página web de la consola mientras se transmite, el módulo reconoce también las dos ventanas nuevas y no toma memoria hasta que se cierran.
- `Source/Host/source/modes/HostThreads.c`, `PunchWake.c`, `nxrp_video/applet_mitm_service.cpp`, `Source/Nro/source/Scenes/Idioma.hpp`: si alguien está conectado y se abre un juego que ya no cabe junto con la transmisión, la sala se cierra con un aviso y el juego sigue. Antes la consola podía quedarse sin hilos y detenerse.
- `Source/Desktop/Core/SelfUpdate.cs`, `UpdateCheck.cs`, `GUI/DesktopView.cs`, `GUI/DesktopAjustes.cs`: la app de Mac se actualiza sola con un botón. Comprueba la descarga y, si la versión nueva no abre, vuelve a la anterior.
- Cada archivo nuevo lleva el aviso de autor de OH! QUÉ BACÁN, y cada archivo de NX Remote Play que se cambió dice quién lo cambió y cuándo. Los avisos de ElectroTamp y de los demás proyectos siguen como estaban. El README explica qué pide la licencia a quien use este código.
