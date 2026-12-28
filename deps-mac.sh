#!/bin/bash
# Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
# Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
# Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
# Prepara en Build/deps/mac las bibliotecas que usa la app de Mac (Apple Silicon). Necesita Xcode y Homebrew.
set -euo pipefail
cd "$(dirname "$0")"; mkdir -p Build/deps/mac; cd Build/deps/mac
# El prefijo /nxrp es solo un nombre: así las bibliotecas no llevan dentro la carpeta de quien las compila.
export MACOSX_DEPLOYMENT_TARGET=13.0
baja() { [ -f "$1" ] || curl -sfL -o "$1" "$2"; echo "$3  $1" | shasum -a 256 -c - >/dev/null || { echo "Suma distinta: $1"; exit 1; }; }
if [ ! -d ff ]; then
  baja ff.txz https://ffmpeg.org/releases/ffmpeg-5.1.6.tar.xz f4fa066278f7a47feab316fef905f4db0d5e9b589451949740f83972b30901bd
  rm -rf ffmpeg-5.1.6; tar xf ff.txz
  (cd ffmpeg-5.1.6 && ./configure --extra-cflags=-Werror=unguarded-availability-new --prefix=/nxrp --enable-shared --disable-static --disable-programs --disable-doc --disable-debug --disable-autodetect --enable-videotoolbox --enable-audiotoolbox --install-name-dir=@rpath && make -j6 && make install DESTDIR="$PWD/../ff.t") > ff.log 2>&1
  mv ff.t/nxrp ff; rm -rf ff.t
fi
if [ ! -d usb ]; then
  baja libusb.tbz https://github.com/libusb/libusb/releases/download/v1.0.27/libusb-1.0.27.tar.bz2 ffaa41d741a8a3bee244ac8e54a72ea05bf2879663c098c82fc5757853441575
  rm -rf libusb-1.0.27; tar xf libusb.tbz
  (cd libusb-1.0.27 && ac_cv_func_pipe2=no ./configure --prefix=/nxrp --disable-static && make -j6 && make install DESTDIR="$PWD/../usb.t") > usb.log 2>&1
  mv usb.t/nxrp usb; rm -rf usb.t
fi
for x in "SDL2 SDL release-2.30.12/SDL2-2.30.12.dmg" "SDL2_image SDL_image release-2.8.8/SDL2_image-2.8.8.dmg"; do
  read -r n repo r <<< "$x"; [ -d $n.framework ] && continue
  curl -sfL -o $n.dmg "https://github.com/libsdl-org/$repo/releases/download/$r"; mkdir -p m_$n
  hdiutil attach -quiet -nobrowse -readonly -mountpoint "$PWD/m_$n" $n.dmg; cp -R m_$n/$n.framework .; hdiutil detach -quiet "$PWD/m_$n"
done
[ -d cimgui ] || git clone -q --depth 1 -b 1.89.6dock --recurse-submodules --shallow-submodules https://github.com/cimgui/cimgui.git
cp -L SDL2.framework/SDL2 libSDL2.dylib; chmod u+w libSDL2.dylib
install_name_tool -id @rpath/libSDL2.dylib libSDL2.dylib 2>/dev/null; codesign -f -s - libSDL2.dylib 2>/dev/null
# El menú usa la misma versión que la app de Windows, con su soporte para ventanas de SDL dentro.
G=cimgui/imgui
clang++ -std=c++11 -O2 -arch arm64 -dynamiclib -install_name @rpath/libcimgui.dylib -DIMGUI_DISABLE_OBSOLETE_FUNCTIONS=1 '-DIMGUI_IMPL_API=extern "C"' \
  -Icimgui -I$G -F. -ISDL2.framework/Headers cimgui/cimgui.cpp $G/imgui.cpp $G/imgui_draw.cpp $G/imgui_demo.cpp $G/imgui_tables.cpp $G/imgui_widgets.cpp \
  $G/backends/imgui_impl_sdl2.cpp $G/backends/imgui_impl_sdlrenderer2.cpp -L. -lSDL2 -framework Cocoa -Wl,-rpath,@loader_path -o libcimgui.dylib
echo Listas
