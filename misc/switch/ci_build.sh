#!/usr/bin/env bash
# Builds the Godot 4 Switch runtime from a clean checkout, for GitHub Actions. Runs as
# root in the devkitpro/devkita64 container (switch_builds.yml, switch_release.yml).
#   SWITCH_BUILD_NUMBER   release build number, shown in the .nro's version
# Output: bin/switch_template_release.mono.nro
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."

# C#/.NET: exelix11/mono-nx at this release, with its prebuilt SDK unpacked in it. It
# has to match the container's toolchain: change them together.
MONO_NX_REF=${MONO_NX_REF:-rel-3}
MONO_NX_ROOT=${MONO_NX_ROOT:-/opt/mono-nx}
# Voxel Tools (a module many games use), plus our small Switch patch.
VOXEL_REF=${VOXEL_REF:-5c13111d4589f0a2b0ea7fb07837776ab714230b}

echo "::group::Host tools"
apt-get update
apt-get install -y --no-install-recommends python3 python3-pip python3-mako bison flex git curl unzip patch ca-certificates
python3 -m pip install --break-system-packages scons zstandard || python3 -m pip install scons zstandard
echo "::endgroup::"

echo "::group::devkitPro libraries"
dkp-pacman -Sy --noconfirm || true
for p in deko3d switch-pkg-config switch-mesa switch-sdl2 switch-freetype switch-harfbuzz \
	switch-bzip2 switch-zlib switch-libpng switch-libjpeg-turbo switch-libwebp \
	switch-libtheora switch-libpcre2 switch-opusfile switch-mbedtls switch-libvpx \
	switch-miniupnpc switch-libzstd switch-wslay switch-curl; do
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

echo "::group::Voxel Tools $VOXEL_REF"
if [ ! -d modules/voxel ]; then
	git init -q modules/voxel
	git -C modules/voxel fetch -q --depth 1 https://github.com/Zylann/godot_voxel.git "$VOXEL_REF"
	git -C modules/voxel checkout -q FETCH_HEAD
	git -C modules/voxel apply "$PWD/misc/switch/voxel_switch.patch"
fi
echo "::endgroup::"

[ -f thirdparty/uam/generated/glsl/glsl_parser.cpp ] || bash drivers/deko3d/uam_generate.sh

# The Vulkan driver, if it was built first (nvk/build.sh; switch_release.yml does).
NVK_LIB=${NVK_LIB:-}
if [ -z "$NVK_LIB" ] && [ -f bin/nvk/libvulkan.a ]; then NVK_LIB=bin/nvk/libvulkan.a; fi
[ -n "$NVK_LIB" ] || echo "::notice::No Vulkan driver: building with deko3d and OpenGL only"

# Same flags as engine-picker's build_engines.sh "godot4", without LTO: linking with it
# needs more memory than the runners have.
scons platform=switch target=template_release deko3d=yes disable_xr=no \
	disable_path_overrides=no module_mono_enabled=yes mono_nx_root="$MONO_NX_ROOT" nvk_lib="$NVK_LIB" \
	voxel_gpu=no voxel_sqlite=no voxel_tests=no lto=none -j"$(nproc)"

ls -l bin/switch_template_release.mono.nro
