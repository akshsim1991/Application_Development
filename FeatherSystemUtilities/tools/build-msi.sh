#!/usr/bin/env bash
# Builds build/FeatherSystemUtilities-<version>-x64.msi from build/*.exe. Needs WiX 3 (candle, light) or msitools (wixl).
set -euo pipefail; cd "$(dirname "$0")/.."
V="${1:?usage: tools/build-msi.sh <version, e.g. 3.12.0>}"; OUT="build/FeatherSystemUtilities-$V-x64.msi"
cp -f third_party/webview2/build/native/x64/WebView2Loader.dll build/WebView2Loader.dll
if command -v wixl >/dev/null; then wixl -a x64 -D Version="$V" -D BuildDir=build -o "$OUT" installer/feather.wxs
elif command -v candle >/dev/null; then candle -arch x64 -dVersion="$V" -dBuildDir=build -o build/feather.wixobj installer/feather.wxs && light -o "$OUT" build/feather.wixobj
else echo "Install WiX (Windows) or msitools (apt install msitools) first." >&2; exit 1; fi
echo "Built $OUT"
