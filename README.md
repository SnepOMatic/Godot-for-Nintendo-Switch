<div align="center">

# Godot 4 for Nintendo Switch

Godot 4.8 as Nintendo Switch homebrew, with a native GPU renderer and C# support.

[![Latest release](https://img.shields.io/github/v/release/SnepOMatic/Godot-for-Nintendo-Switch?label=release)](https://github.com/SnepOMatic/Godot-for-Nintendo-Switch/releases/latest)

[Play a game](#play-a-game) · [What it supports](#what-it-supports) · [Known limitations](#known-limitations) · [Shader FAQ](#why-does-it-say-compiling-shaders) · [Building](#how-to-build)

</div>

---

The aim is to run existing Godot games, including ones exported for Android or desktop, with little or no change. You
normally start it from the [Switch Picker](https://github.com/SnepOMatic/Switch-Picker-for-Godot-and-RenPy), which lists your games
and installs and updates this engine for you.

This branch is Godot 4. For Godot 3 games, see the
[Godot 3 branch](https://github.com/SnepOMatic/Godot-for-Nintendo-Switch/tree/3.6.3-stable_switch); the picker chooses the right one by itself.
[README-original.md](README-original.md) is about Godot itself.

## Play a game

1. Install the [Switch Picker](https://github.com/SnepOMatic/Switch-Picker-for-Godot-and-RenPy#install).
2. In the picker, press <kbd>+</kbd> and install **Godot 4**.
3. Copy the game's `.pck`, or its Android `.apk`, to `sdmc:/godot/` on the SD card.
4. Choose it in the picker. The first run stutters while its shaders compile.

To install the engine by hand, copy `godot4_loader.nro` from the
[latest release](https://github.com/SnepOMatic/Godot-for-Nintendo-Switch/releases/latest) to `sdmc:/switch/engines/`.

To export your own game, use the normal Godot 4 editor: export for Android, Linux or Windows, or just a `.pck`.

## What it supports

### Games
- **Godot 4 games** exported as a `.pck` (`--main-pack`), from Godot 4.0 up to 4.8.
- **Android exports** (`.apk`), run as they are: the project is read straight from
  the APK.
- **Android games with native libraries (GDExtensions)**: the arm64 library is loaded from the APK, or from a
  `.so` file next to the game or in `sdmc:/godot/lib/`. Experimental: libraries that only need a C library work
  (first one: GHandAir's flight physics); ones that use Java, OpenGL ES or other parts of Android don't.
  The log says which library was loaded, or why not. Windows and Linux versions of such a game have no library
  the Switch can use, so take the Android one.
- **Desktop exports**: the picker extracts the `.pck` from a downloaded zip
  or from an executable with an embedded pack.
- **Browser (web) exports**: the picker downloads their `index.pck`.
- **C# / .NET games** (`module_mono_enabled=yes`), through
  [mono-nx](https://github.com/exelix11/mono-nx)'s statically linked Mono runtime.
  They need the .NET class library in `sdmc:/switch/godot4/dotnet/`: install it from the
  picker's Settings, or unpack `dotnet.zip` from a release there.
  The runtime is .NET 9, so games built for .NET 10 (the default from Godot 4.8 on) may not start.
- **[Voxel Tools](https://github.com/Zylann/godot_voxel)** is built in, for games that need that module.

### Rendering
One engine file has three renderers. From the picker, games use **Vulkan** unless you choose another, for all games
(Settings, *3D renderer*) or for one (<kbd>Y</kbd> on the game, *Renderer*):
- **Vulkan** (the picker's default): Godot's own Vulkan renderer on Mesa's NVK driver, linked in.
  The fastest in the 3D game measured so far (Disc Golf City), with much quicker shader
  compiling, and 100 to 200 MB more memory in use there.
- **deko3d**: a native `RenderingDevice` backend on devkitPro's
  low-level GPU API, running Godot's **Mobile** renderer for 2D and 3D.
  Shaders go SPIR-V → GLSL (SPIRV-Cross) → DKSH (uam, compiled on the console).
- **OpenGL 3 / Compatibility** (`--rendering-driver opengl3 --rendering-method
  gl_compatibility`) over switch-mesa/nouveau. In the picker, hold **L**
  while launching a game, or choose it in the settings.
- The picker starts every game with the Mobile renderer, including projects
  set to Forward+.

### Shaders and caching
Compiling shaders on the console is slow, so results are cached on the SD card. Vulkan's are in
`sdmc:/switch/godot4/nvk_cache/` and the game's own data. For deko3d:
- **Material shaders** compile per variant on first use (default) or all at load
  (`--switch-shaders=upfront`, the picker's "Compile shaders" setting).
- **Specialized pipelines** (constants compiled in, ~3× faster on the GPU than the
  general shader) are built once and kept in `sdmc:/switch/godot4/spec/`.
- **Baked shader caches**: a `<game>.pck.dksh` next to the game (`--switch-dksh`)
  skips on-device compiling entirely.

The first run through a game stutters while its shaders compile; later runs load
them from the cache.

#### Why does it say "Compiling shaders"?
The game needs shaders that aren't on the SD card yet, and may stand still until they are done (Vulkan and deko3d).
The second number is how many it has asked for *so far*: a new level, material or effect adds more, so it can go from
"3 / 10" to "12 / 30". Once it has caught up the message goes away, and the next batch counts from zero. On Vulkan
the message can stay a little longer without a count, while the driver finishes the GPU code. Closing the game from HOME
is safe; what was finished is kept.

### Input
- Player 1 on handheld mode or the first connected controller (Joy-Cons / Pro
  Controller), as a standard Godot joypad.
- Button layout: by label (Switch A = Godot's A, the default) or by position
  (`--switch-buttons=positional`).
- Touch screen as `InputEventScreenTouch` / drag events.
- **Keymaps** for keyboard-only games: `<game>.pck.keymap` maps buttons and sticks
  to keyboard keys (`--switch-keymap`).

### Performance options
Most are in the picker's settings for each game; all are launch flags:
- **Boost clocks** (`--switch-clocks=boost`): performance-mode CPU/GPU clocks.
- **3D render scale** (`--switch-render-scale=0.5…1.0`): 3D drawn at a lower
  resolution and upscaled; 2D/UI stays sharp.
- **Dynamic resolution** (`--switch-dynamic-res=30,0.5`): the 3D resolution drops
  as far as the floor when the GPU can't hold the frame rate, and comes back when
  it can (the control law is Ounce2NX's). Pair it with **FSR 1** upscaling
  (`--switch-upscale=fsr`) for a sharper picture at lower scales.
- **Sharpening** (`--switch-sharpen=0.5`, the picker's "Sharpening" row): AMD
  FSR 1's RCAS contrast-adaptive sharpening, as in Ounce2NX's sharpen stage. It
  runs with FSR upscaling, or alone at full resolution.
- **Physics rate** (`--switch-physics=N`): ticks per second, at most 3 physics steps
  per frame so slow games don't slow down further. Don't go below the game's own
  rate for fast physics objects: Jolt's continuous collision sweeps movement, not
  rotation, so thin spinning bodies can tunnel through the ground.
- **Quality overrides** (`--switch-quality=msaa:N,ssaa:N,…`,
  `--switch-setting=<project setting>=<value>`).

### Compatibility fixes
- **Scenes saved by Godot 4.0–4.3**: those versions stored `CONNECT_INHERITED` as
  flag 16, which Godot 4.4+ reads as `CONNECT_APPEND_SOURCE_OBJECT`, so every
  signal handler was called with one argument too many (buttons and triggers did
  nothing). The bit is cleared when such scenes load.
- Platform name: games that check `OS.get_name()` can be given a different one
  (`--switch-os-name=Android`, …) to take their mobile or desktop code paths.

### Diagnostics
- **Logs**: `sdmc:/godot/logs/godot4_<date>_<time>.txt` for every run.
- **Crashes**: `sdmc:/godot/crash_godot4.txt` (registers, backtrace offsets from
  the module base printed in the log).
- **Closing a game remotely**: create `sdmc:/switch/exit_request`; the engine
  checks about once a second and shuts down as for HOME → Close.
- `--switch-perf` (frame timing), `--switch-debug-draw=<mode>` (unshaded,
  wireframe, overdraw, …), `--switch-env=NAME=value` (driver diagnosis switches).
- deko3d driver errors: `sdmc:/godot/deko3d_errors.txt` with `deko3d_debug=yes`;
  shaders that take uam a long time are saved to `sdmc:/godot/slow_shaders/`.

## Known limitations
- The Vulkan and deko3d renderers are still in development, and haven't been tested with every renderer feature.
- 3D-heavy games can be slow on the Tegra X1; render scale and boost clocks help.
- Shader compilation stutters on first runs (see above).
- Only player 1 is supported.

## Releases
Push a tag that ends in `-switch`. GitHub Actions builds the Godot 3 and Godot 4 engines from the heads of both
branches and publishes them together ([`switch_release.yml`](.github/workflows/switch_release.yml)); the picker
then offers them as an update. Every push also builds this engine, as a check
([`switch_builds.yml`](.github/workflows/switch_builds.yml)). Only the Switch is built; the upstream platform
workflows are kept for merging but not run.

## For developers: run a game over nxlink

You need a Switch running homebrew (hbmenu), a PC on the same network with
devkitPro's `nxlink` (devkitPro tools, or `/opt/devkitpro/tools/bin/nxlink` in
WSL / the `devkitpro/devkita64` image), and:

1. **The engine**: `godot4_loader.nro` from the
   [latest release](https://github.com/SnepOMatic/Godot-for-Nintendo-Switch/releases/latest), or
   `bin/switch_template_release.mono.nro` after building it yourself.
2. **A game**: copy its `.pck` (or Android `.apk`) to `sdmc:/godot/` on the SD
   card (over FTP, USB, or by taking the card out).
3. **On the Switch**: open hbmenu and press **Y** to start the netloader.
4. **On the PC**: send the engine with the game's path:

   ```
   nxlink -a <switch-ip> -s godot4_loader.nro \
     --args '--main-pack "sdmc:/godot/My Game.pck" --rendering-driver vulkan --rendering-method mobile'
   ```

   - Everything for the engine goes in **one** `--args` string; quote paths that
     contain spaces (as above).
   - `-s` keeps the console output on your PC; leave it out to just launch.
   - The netloader shows the Switch's IP address.

The game starts with the Vulkan renderer. Useful extras inside `--args`:
`--switch-clocks=boost` (faster clocks), `--switch-render-scale=0.75` (3D at
75% resolution), `--rendering-driver deko3d` instead of `vulkan`, or `--rendering-driver opengl3
--rendering-method gl_compatibility` for OpenGL. For a C#
game add `--switch-dotnet` and unpack a release's `dotnet.zip` in
`sdmc:/switch/godot4/dotnet/`. Expect
the first run to stutter while shaders compile; logs are in
`sdmc:/godot/logs/`.

## How to build?
Read [BUILD_SWITCH.md](BUILD_SWITCH.md). In short, with devkitPro's devkitA64,
libnx, deko3d and the switch portlibs installed, and Python's `zstandard`:

```
bash drivers/deko3d/uam_generate.sh        # once: uam's generated sources
scons platform=switch target=template_release deko3d=yes \
      module_mono_enabled=yes mono_nx_root=../mono-nx
```

For Vulkan, run `bash misc/switch/nvk/build.sh` first (needs Docker) and add `nvk_lib=bin/nvk/libvulkan.a`.

For C# games, run `bash misc/switch/generate_glue.sh` before `scons`. It makes the
`GodotSharp.dll` that goes into the `.nro` (needs the .NET 10 SDK, and builds the Linux editor).

[`misc/switch/ci_build.sh`](misc/switch/ci_build.sh) is what GitHub Actions runs, with every library and Voxel Tools.

For C#, `mono_nx_root` points at a clone of
[exelix11/mono-nx](https://github.com/exelix11/mono-nx) with its prebuilt SDK
(`mono-nx-sdk-linux-x64.zip` from its releases) extracted in the clone's root. Use
the devkitPro toolchain the SDK was built with (`devkitpro/devkita64:20260219` for
`rel-3`). Leave out `module_mono_enabled` for a build without C#.

## Help
[Open an issue](https://github.com/SnepOMatic/Godot-for-Nintendo-Switch/issues) with the game's name and, if they exist, the newest file in
`sdmc:/godot/logs/` and `sdmc:/godot/crash_godot4.txt`.

## Credits
* **The Godot Engine contributors**, for Godot itself.
* **Stary2001**, whose [Switch port](https://github.com/Stary2001/godot) this is
  based on — the heavy lifting!
* **devkitPro / switchbrew**, for devkitA64, libnx, the portlibs and the
  `devkitpro/devkita64` toolchain image.
* **fincs** (devkitPro), for **deko3d** and the **uam** shader compiler that the
  native renderer is built on, and for the nouveau port behind the OpenGL renderer.
  This port would never have been possible without their work.
* **exelix11**, for [mono-nx](https://github.com/exelix11/mono-nx), the Mono/.NET
  runtime and SDK for the Switch that C# support is built on.
* **danfromtico**, for [mesa-switch](https://github.com/danfromtico/mesa-switch), Mesa's NVK Vulkan
  driver on the Switch, and **bavvtm** for [the first Godot port on it](https://github.com/bavvtm/godot-platform-switch)
  and driver patches. [Licences](misc/switch/nvk/NOTICE.txt).
* **The Mesa project**, for NVK, and whose GLSL compiler uam is built from, and **switch-mesa /
  nouveau** for OpenGL on the console.
* **The Khronos Group**, for glslang and SPIRV-Cross, used to turn Godot's
  shaders into deko3d ones.
* **Ounce2NX** ([traumzip/Ounce2NX](https://github.com/traumzip/Ounce2NX), MIT),
  for uam fixes (integer multiplies by negative constants, NaN-exact compares,
  dropped blocks, spill ordering, scheduler barriers), the register cap and the
  dynamic resolution control law.
* **cpasjuste**, for help with development.
* **fhidalgosola / utnad**, for their port and help with development.

This is a personal, unofficial project. It isn't affiliated with the Godot Foundation or Nintendo, and comes without
any warranty.
