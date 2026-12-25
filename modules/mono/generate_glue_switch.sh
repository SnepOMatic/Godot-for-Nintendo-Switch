#!/bin/bash
# Generates the C# bindings the Switch build of the mono module needs:
#   modules/mono/glue/mono_glue.gen.cpp                       (engine side)
#   modules/mono/glue/GodotSharp/GodotSharp/Generated/        (C# side)
# and builds GodotSharp.dll from them. Only an editor build with C# can generate them,
# so this builds the headless Linux editor first (needs: mono-complete, a dotnet SDK).
# Rerun after changing anything exposed to scripts (ClassDB) or the module's C# sources.
set -euo pipefail
cd "$(dirname "$0")/../.."
JOBS=${JOBS:-$(nproc)}

scons platform=server target=release_debug tools=yes module_mono_enabled=yes \
	mono_glue=no build_cil=no copy_mono_root=no -j"$JOBS"

EDITOR_BIN=$(ls -t bin/godot_server.*tools*.mono | head -1)
echo "== generating glue with $EDITOR_BIN"
"$EDITOR_BIN" --generate-mono-glue modules/mono/glue
test -s modules/mono/glue/mono_glue.gen.cpp

OUT=bin/GodotSharp_switch
CSPROJ=modules/mono/glue/GodotSharp/GodotSharp/GodotSharp.csproj
echo "== building GodotSharp.dll"
if command -v dotnet >/dev/null 2>&1; then
	dotnet build "$CSPROJ" -c Release -o "$OUT"
elif [ -x "$HOME/.dotnet/dotnet" ]; then
	"$HOME/.dotnet/dotnet" build "$CSPROJ" -c Release -o "$OUT"
else
	echo "no dotnet SDK found: glue generated, GodotSharp.dll NOT built"
	exit 1
fi
ls -la "$OUT" modules/mono/glue/mono_glue.gen.cpp
