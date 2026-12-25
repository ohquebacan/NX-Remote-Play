# Cambios de OH! QUÉ BACÁN

Basado en NX Remote Play 1.0.0-beta.2, de ElectroTamp (GPL-2.0). Cambios del 24 y 25 de diciembre de 2026.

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

## Página del navegador (`+oqb.2`)

- `Source/Rendezvous/Web/`: diseño nuevo para entrar y para jugar, en español e inglés (`idioma.js`), con pantalla completa y la opción de llenar la pantalla.
- `Source/Rendezvous/BridgeSignalingServer.cs`: sirve los archivos nuevos y permite buscar actualizaciones.

## Android

El APK es el oficial, sin cambios. El código de `Source/Android` ya tiene el logo nuevo, pero todavía no hay un APK armado con él.
