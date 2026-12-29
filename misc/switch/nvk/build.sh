#!/usr/bin/env bash
# Builds the Vulkan driver for the Switch engine: Mesa's NVK as a static library, from
# danfromtico/mesa-switch with the patches next to this script. Needs Docker; about 20 minutes
# the first time (it makes a Docker image with the tools), a few minutes after that.
#   bash misc/switch/nvk/build.sh [output folder, default bin/nvk]
# Then build the engine with nvk_lib=bin/nvk/libvulkan.a (engine-picker's build_engines.sh and
# ci_build.sh do that by themselves). Licences: NOTICE.txt.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT="${1:-$HERE/../../../bin/nvk}"
WORK="${WORK:-$HOME/nvk}"   # In WSL this is its own disk, much faster than /mnt/...
MESA_REF=d952058cfe717439c685856a4931bfa1f3e1e3f7   # 24 Dec 2026, Mesa 26.3.1
RUST=nightly-2026-12-27
IMAGE=mesa-switch-nvk
trap 'echo "== FAILED at line $LINENO"' ERR
START=$SECONDS

docker info >/dev/null || { echo "Docker isn't running."; exit 1; }
mkdir -p "$OUT" "$WORK"
OUT="$(cd "$OUT" && pwd)"
cd "$WORK"

echo "== sources"
if [ ! -d mesa/.git ]; then
	git init -q mesa
	git -C mesa remote add origin https://github.com/danfromtico/mesa-switch.git
fi
git -C mesa cat-file -e "$MESA_REF^{commit}" 2>/dev/null || git -C mesa fetch -q --depth 1 origin "$MESA_REF"
git -C mesa checkout -q -f "$MESA_REF"
cd mesa
for p in "$HERE"/patches/*.patch; do git apply --whitespace=nowarn "$p"; echo "   $(basename "$p")"; done

# The same toolchain as the engine's builds, the libraries the driver needs, and Rust's
# standard library for the console's CPU (build-switch.sh doesn't choose a target itself).
sed -i "s|^FROM devkitpro/devkita64:latest|FROM devkitpro/devkita64:20260219|; s|--default-toolchain nightly|--default-toolchain $RUST|" Docker.rust
grep -q "devkita64:20260219" Docker.rust && grep -q "$RUST" Docker.rust
cat >> Docker.rust <<'DOCKER'
RUN rustup target add aarch64-unknown-linux-gnu
RUN dkp-pacman -Sy --noconfirm || true; \
    for p in switch-libelf switch-libexpat switch-zlib switch-libzstd; do \
        dkp-pacman -S --needed --noconfirm $p || echo "could not install $p"; done
ENV MESA_SWITCH_RUST_TARGET=aarch64-unknown-linux-gnu
DOCKER
sed -i "s|^IMAGE_NAME=.*|IMAGE_NAME=\"$IMAGE\"|; s|-Doptimization=1|-Doptimization=2|" build-switch.sh
# Rust parts that run during the build (proc macros) are for the PC, not the console.
printf "[binaries]\nrust = '/root/.cargo/bin/rustc'\n" > native-rust.txt
sed -i 's|    --cross-file switch_cross_file.txt \\|    --cross-file switch_cross_file.txt --native-file native-rust.txt -Dnvk-build-id='"$MESA_REF"' \\|' build-switch.sh
grep -q native-rust.txt build-switch.sh
chmod +x ./*.sh

echo "== driver"
bash build-switch.sh

echo "== result"
LIB="$(find builddir-switch -name libvulkan.a -size +1M | head -1)"
[ -n "$LIB" ] || { echo "no libvulkan.a was made"; exit 1; }
cp "$LIB" "$OUT/libvulkan.a"
mkdir -p "$OUT/lib"
for l in expat zstd z; do
	docker run --rm "$IMAGE" cat "/opt/devkitpro/portlibs/switch/lib/lib$l.a" > "$OUT/lib/lib$l.a"
	[ -s "$OUT/lib/lib$l.a" ]
done
ls -lh "$OUT/libvulkan.a" "$OUT/lib"
echo "== DONE in $(((SECONDS - START) / 60)) min"
