#!/usr/bin/env bash
# Makes dotnet.zip: the .NET 9 class library for C# games (Godot 3 and 4), as built by
# mono-nx for its runtime, which is the one linked into the engines. engine-picker unpacks
# it to sdmc:/switch/godot4/dotnet/.
#   make_dotnet.sh <build number> <output.zip>
# When the contents change, change DOTNET_ID in switch_release.yml too.
set -euo pipefail
BUILD=$1
OUT=$(realpath -m "$2")
MONO_NX_REF=rel-3 # As in ci_build.sh.
SHA256=0df7a0ade0a367cddd190c932de7c09bb4d4bec085598bfda58e2d92eec4f625

W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
curl -fL --retry 3 -o "$W/sd_files.zip" "https://github.com/exelix11/mono-nx/releases/download/$MONO_NX_REF/sd_files.zip"
echo "$SHA256  $W/sd_files.zip" | sha256sum -c -
unzip -q "$W/sd_files.zip" -d "$W/sd"
mkdir -p "$W/out/framework" "$W/out/etc" "$(dirname "$OUT")"
MONO=$(dirname "$(find "$W/sd" -type d -name framework_net9.0 | head -1)")
cp "$MONO"/lib_net9.0/*.dll "$MONO"/framework_net9.0/*.dll "$W/out/framework/"
cp "$MONO/etc/icudt77l.dat" "$W/out/etc/"
[ -s "$W/out/framework/System.Private.CoreLib.dll" ]
echo "9.0-b$BUILD" > "$W/out/version.txt"
rm -f "$OUT"
(cd "$W/out" && zip -q -9 -r "$OUT" framework etc version.txt)
ls -l "$OUT"
