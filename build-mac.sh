#!/bin/bash
# Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
# Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
# Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
# Compila OQB Remote Play para Mac con Apple Silicon. Las bibliotecas se esperan en Build/deps/mac (las prepara deps-mac.sh).
set -euo pipefail
cd "$(dirname "$0")"
D=Build/deps/mac; T=Build/mac; A="Build/recien-compilada.noindex/OQB Remote Play.app" # .noindex: el buscador de la Mac no la muestra
export DOTNET_CLI_TELEMETRY_OPTOUT=1
rm -rf "$T" "$A"
dotnet publish Source/Desktop/Client.csproj -c Release -r osx-arm64 --self-contained true -p:PublishTrimmed=false -p:PublishSingleFile=false -p:DebugType=none "-p:PathMap=$PWD=/nxrp" -o "$T" > Build/mac-build.log 2>&1 || { grep -E 'error' Build/mac-build.log | sort -u | head; exit 1; }
rm -rf "$T/runtimes/win-x64" "$T/DirectML.dll" "$T/onnxruntime.dll"
N="$T/runtimes/osx/native"; mkdir -p "$N"
for l in avcodec.59 avdevice.59 avfilter.8 avformat.59 avutil.57 swresample.4 swscale.6; do cp -L "$D/ff/lib/lib$l.dylib" "$N/"; done
cp "$D/libcimgui.dylib" "$N/"
cp -L "$D/SDL2.framework/SDL2" "$N/libSDL2.dylib"; cp -L "$D/SDL2_image.framework/SDL2_image" "$N/libSDL2_image.dylib"
cp -L "$D/usb/lib/libusb-1.0.0.dylib" "$N/libusb-1.0.dylib"
chmod u+w "$N"/*
install_name_tool -id @rpath/libSDL2.dylib "$N/libSDL2.dylib" 2>/dev/null
install_name_tool -id @rpath/libSDL2_image.dylib -change @rpath/SDL2.framework/Versions/A/SDL2 @rpath/libSDL2.dylib "$N/libSDL2_image.dylib" 2>/dev/null
install_name_tool -id @rpath/libusb-1.0.dylib "$N/libusb-1.0.dylib" 2>/dev/null
for l in "$N"/*.dylib; do strip -S "$l" 2>/dev/null || true; install_name_tool -add_rpath @loader_path "$l" 2>/dev/null || true; codesign -f -s - "$l" 2>/dev/null; done
mkdir -p "$A/Contents/MacOS" "$A/Contents/Resources"
cp -R "$T/." "$A/Contents/MacOS/"
I=Build/icono.iconset; rm -rf "$I"; mkdir -p "$I"
for z in 16 32 128 256 512; do sips -z $z $z Source/Desktop/icono_mac.png --out "$I/icon_${z}x$z.png" >/dev/null; sips -z $((z*2)) $((z*2)) Source/Desktop/icono_mac.png --out "$I/icon_${z}x$z@2x.png" >/dev/null; done
iconutil -c icns "$I" -o "$A/Contents/Resources/icono.icns"
V=$(tr -d '\r\n' < Source/Desktop/release_version.txt)
cat > "$A/Contents/Info.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleName</key><string>OQB Remote Play</string><key>CFBundleIdentifier</key><string>com.ohquebacan.nxremoteplay</string>
<key>CFBundleExecutable</key><string>OQB-Remote-Play</string><key>CFBundleIconFile</key><string>icono</string>
<key>CFBundlePackageType</key><string>APPL</string><key>CFBundleShortVersionString</key><string>${V%%-*}</string><key>CFBundleVersion</key><string>${V%%-*}</string>
<key>LSMinimumSystemVersion</key><string>13.0</string><key>NSHighResolutionCapable</key><true/>
<key>NSLocalNetworkUsageDescription</key><string>Para encontrar tu Switch en la red de casa.</string>
</dict></plist>
P
codesign -f -s - --deep "$A" 2>/dev/null; codesign -v "$A"
echo "Lista: $A"
# En .dmg: un .zip pierde la firma de los archivos .dll y macOS da la app por dañada.
rm -rf Build/dmg Build/NX-Remote-Play-Mac.dmg; mkdir Build/dmg; ditto "$A" "Build/dmg/OQB Remote Play.app"; ln -s /Applications Build/dmg/Applications
hdiutil create -quiet -volname "OQB Remote Play" -srcfolder Build/dmg -format UDZO -fs HFS+ Build/NX-Remote-Play-Mac.dmg; rm -rf Build/dmg
echo "Lista: Build/NX-Remote-Play-Mac.dmg"
