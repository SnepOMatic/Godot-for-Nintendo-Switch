#!/usr/bin/env bash
# Makes bin/GodotSharp_switch/GodotSharp.dll, the C# API that matches this engine. The Switch
# build packs it into the .nro (platform/switch/SCsub). Only an editor build can generate its
# sources, so this builds the Linux editor first (needs a .NET 10 SDK, and the usual packages
# for building Godot on Linux).
# Does nothing if the file is already there for this version; FORCE=1 makes it again (after
# changing anything exposed to scripts).
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."
JOBS=${JOBS:-$(nproc)}
OUT=bin/GodotSharp_switch
RUNTIME=net9.0 # mono-nx
API=$(python3 -c 'import version as v; print("%d.%d.%d.%s" % (v.major, v.minor, v.patch, v.status))')-$RUNTIME
# Raise the number after changing GodotSharp's own C# files.
VERSION=$API-2

if [ "${FORCE:-0}" != 1 ] && [ -s "$OUT/GodotSharp.dll" ] && [ "$(cat "$OUT/version.txt" 2>/dev/null)" = "$VERSION" ]; then
	echo "== GodotSharp.dll for $VERSION is up to date"
	exit 0
fi

DOTNET=$(command -v dotnet || true)
[ -n "$DOTNET" ] || DOTNET="$HOME/.dotnet/dotnet"
[ -x "$DOTNET" ] || { echo "no .NET SDK found (dotnet)"; exit 1; }

# The generated sources only change with the engine's API: keep the ones for this version.
GENERATED=modules/mono/glue/GodotSharp/GodotSharp/Generated
if [ "${FORCE:-0}" = 1 ] || [ ! -d "$GENERATED" ] || [[ "$(cat "$OUT/version.txt" 2>/dev/null)" != "$API"* ]]; then
# Everything that isn't part of the script API is left out, to build faster.
scons platform=linuxbsd target=editor module_mono_enabled=yes module_voxel_enabled=no tests=no lto=none \
	debug_symbols=no accesskit=no -j"$JOBS"
EDITOR_BIN=$(ls -t bin/godot.linuxbsd.editor*.mono | head -1)
echo "== generating the C# sources with $EDITOR_BIN"
"$EDITOR_BIN" --headless --generate-mono-glue modules/mono/glue
fi
echo "== building GodotSharp.dll"
# modules/mono/SdkPackageVersions.props (not in git), which the project needs.
python3 -c 'import sys; sys.path.insert(0, "modules/mono/build_scripts"); import build_assemblies as b; b.generate_sdk_package_versions()'
rm -rf "$OUT"
mkdir -p "$OUT"
"$DOTNET" build modules/mono/glue/GodotSharp/GodotSharp/GodotSharp.csproj -c Release -p:GodotSwitchRuntime=$RUNTIME
cp modules/mono/glue/GodotSharp/GodotSharp/bin/Release/GodotSharp.dll "$OUT/"
echo "$VERSION" > "$OUT/version.txt"
ls -l "$OUT"
