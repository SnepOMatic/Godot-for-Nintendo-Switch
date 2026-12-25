#!/usr/bin/env bash
# Builds the Godot 3 Switch runtime from a clean checkout, for GitHub Actions. Runs as
# root in the devkitpro/devkita64 container (switch_builds.yml, switch_release.yml).
# modules/mono/generate_glue_switch.sh must have run first (it needs desktop Mono, so
# the workflows do that in a job of their own and pass its output on).
#   SWITCH_BUILD_NUMBER   release build number, shown in the .nro's version
# Output: bin/switch_release.mono.nro
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."

# C#/.NET: exelix11/mono-nx at this release, with its prebuilt SDK unpacked in it. It
# has to match the container's toolchain: change them together.
MONO_NX_REF=${MONO_NX_REF:-rel-3}
MONO_NX_ROOT=${MONO_NX_ROOT:-/opt/mono-nx}

for f in modules/mono/glue/mono_glue.gen.cpp modules/mono/glue/cs_glue_version.gen.h bin/GodotSharp_switch/GodotSharp.dll; do
	[ -f "$f" ] || { echo "::error::$f is missing: run modules/mono/generate_glue_switch.sh first"; exit 1; }
done

echo "::group::Host tools"
apt-get update
apt-get install -y --no-install-recommends python3 python3-pip python3-mako bison flex git curl unzip ca-certificates
python3 -m pip install --break-system-packages scons || python3 -m pip install scons
echo "::endgroup::"

echo "::group::devkitPro libraries"
dkp-pacman -Sy --noconfirm || true
for p in deko3d switch-pkg-config switch-mesa switch-sdl2 switch-freetype switch-harfbuzz \
	switch-bzip2 switch-zlib switch-libpng switch-libjpeg-turbo switch-libwebp \
	switch-bulletphysics switch-libtheora switch-libpcre2 switch-opusfile switch-mbedtls \
	switch-libvpx switch-miniupnpc switch-libzstd switch-wslay switch-curl; do
	dkp-pacman -S --needed --noconfirm "$p" || echo "::warning::could not install $p"
done
echo "::endgroup::"

echo "::group::mono-nx $MONO_NX_REF"
if [ ! -d "$MONO_NX_ROOT/dotnet_runtime/artifacts" ]; then
	git clone --depth 1 --branch "$MONO_NX_REF" https://github.com/exelix11/mono-nx.git "$MONO_NX_ROOT"
	curl -fL --retry 3 -o /tmp/mono-nx-sdk.zip \
		"https://github.com/exelix11/mono-nx/releases/download/$MONO_NX_REF/mono-nx-sdk-linux-x64.zip"
	unzip -q -o /tmp/mono-nx-sdk.zip -d "$MONO_NX_ROOT"
	rm /tmp/mono-nx-sdk.zip
fi
ls "$MONO_NX_ROOT/dotnet_runtime/artifacts/obj/mono"
echo "::endgroup::"

[ -f thirdparty/uam/generated/glsl/glsl_parser.cpp ] || bash drivers/deko3d/uam_generate.sh

# Same flags as engine-picker's build_engines.sh "godot3", without LTO.
scons platform=switch target=release tools=no deko3d=yes module_mono_enabled=yes \
	mono_nx_root="$MONO_NX_ROOT" lto=none -j"$(nproc)"

ls -l bin/switch_release.mono.nro
