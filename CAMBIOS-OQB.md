# Cambios de OH! QUÉ BACÁN

Basado en NX Remote Play 1.0.0-beta.2, de ElectroTamp (GPL-2.0). Cambios del 24 de diciembre de 2026.

## Switch

El módulo `4E5852656D6F7465` está recompilado con Atmosphère 1.12.3, sin cambios en su código. El oficial usa 1.12.2, que solo reconoce hasta el firmware 23.5, y por eso se cerraba al encender en 23.6. El resto del paquete es el oficial.

Para compilarlo, con devkitPro y las herramientas de Atmosphère:

```bash
git clone -b 1.12.3 https://github.com/Atmosphere-NX/Atmosphere.git
cd Atmosphere
git apply ../Source/Host/atmosphere-patch/nxrp-libstratosphere.patch
cp -R ../Source/Host stratosphere/nxremoteplay
make -C libraries/libstratosphere nx_release
make -C stratosphere/nxremoteplay ATMOSPHERE_CHECKED_LIBSTRATOSPHERE=1 CONFIG_JSON=nxremoteplay.json nx_release
```

## Mac

La app de escritorio funciona en Mac con chip Apple. `deps-mac.sh` prepara las bibliotecas y `build-mac.sh` arma la app.

- `Source/Desktop/Platform/DynamicLibraryLoader.cs`: carga las bibliotecas de Mac.
- `Source/Desktop/Platform/Resources.cs`: guarda los ajustes en la carpeta del usuario.
- `Source/Desktop/Platform/Specific.Mac/MacDesktop.cs` (nuevo): elegir carpeta y copiar capturas.
- `Source/Desktop/Platform/Specific.Win/WinUsbDriver.cs`, `Source/Desktop/Program.cs`, `Source/Desktop/GUI/DesktopView.cs`, `Source/Desktop/GUI/DesktopStreamUi.cs`: lo que es solo de Windows no se usa en Mac.
- `Source/Desktop/Core/UpdateCheck.cs`: en Mac busca versiones nuevas en esta página.

La cámara virtual no está disponible en Mac.

## Android y Windows

Son los archivos oficiales, sin cambios.
