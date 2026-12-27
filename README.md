<div align="center">

# Godot 3 for Nintendo Switch

Godot 3.6.3 as Nintendo Switch homebrew, with a native GPU renderer and C# support.

[![Latest release](https://img.shields.io/github/v/release/SnepOMatic/Godot-for-Nintendo-Switch?label=release)](https://github.com/SnepOMatic/Godot-for-Nintendo-Switch/releases/latest)

[Play a game](#play-a-game) · [What works](#what-works) · [Troubleshooting](#troubleshooting) · [Building](#building)

</div>

---

The aim is to run existing Godot 3 games, including Android builds, with little or no change. You normally start it from the
[Switch Picker](https://github.com/SnepOMatic/Switch-Picker-for-Godot-and-RenPy), which lists your games and installs and
updates this engine for you.

This branch is Godot 3. For Godot 4 games, see the
[Godot 4 branch](https://github.com/SnepOMatic/Godot-for-Nintendo-Switch/tree/4.7.2-unstable-switch); the picker chooses the right one by itself.
[README-original.md](README-original.md) is about Godot itself.

## Play a game

1. Install the [Switch Picker](https://github.com/SnepOMatic/Switch-Picker-for-Godot-and-RenPy#install).
2. In the picker, press <kbd>+</kbd> and install **Godot 3**.
3. Copy the game's `.pck`, or its Android `.apk`, to `sdmc:/godot/` on the SD card.
4. Choose it in the picker.

To install the engine by hand, copy `godot3_loader.nro` from the
[latest release](https://github.com/SnepOMatic/Godot-for-Nintendo-Switch/releases/latest) to `sdmc:/switch/engines/`.

To export your own game, use the normal Godot 3 editor: export a `.pck`, or an Android build.

## What works

- **deko3d** (default): a native renderer for the console's GPU. Shaders are compiled on the console and kept in
  `sdmc:/godot/shadercache/`, so the first run of a game stutters and later ones don't.
- **OpenGL (GLES3)**: hold <kbd>L</kbd> while launching in the picker, or choose it in the picker's settings.
- **C# games**, through [mono-nx](https://github.com/exelix11/mono-nx). They need the .NET class library in
  `sdmc:/switch/godot4/dotnet/`, which Godot 4 shares: install it from the picker's Settings, or unpack `dotnet.zip`
  from a release there.
- **Controllers**, with buttons by label (Switch A is Godot's A) or by position.
- **Touch**: a tap is a left click, and <kbd>ZL</kbd> + tap a right click.
- **Keyboard-only games**: a keymap next to the game (`<game>.pck.keymap`) turns buttons into keys. The picker can make one.
- **Performance mode**: higher CPU, GPU and memory clocks.

## Options

The picker sets these for you. For your own launchers and nxlink:

| Option | What it does |
| --- | --- |
| `--main-pack <file>` | The game |
| `--rendering-driver deko3d` / `opengl3` | The renderer |
| `--switch-buttons=positional` | Buttons by position instead of by label |
| `--switch-clocks=boost` | Performance mode |
| `--switch-keymap <file>` | A keymap other than `<game>.pck.keymap` |
| `--switch-dotnet` | Needed for C# games |
| `--switch-log` | Write a log to `sdmc:/godot/logs/` |

## Troubleshooting

[Open an issue](https://github.com/SnepOMatic/Godot-for-Nintendo-Switch/issues) with the game's name and, if they exist, the newest file in
`sdmc:/godot/logs/`, `sdmc:/godot/crash_godot3.txt` and `sdmc:/godot/hang_godot3.txt`.

## Building

With [devkitPro](https://devkitpro.org/wiki/Getting_Started)'s devkitA64, libnx and deko3d. The full list of libraries is in
[`misc/switch/ci_build.sh`](misc/switch/ci_build.sh), which is what GitHub Actions runs.

```bash
bash modules/mono/generate_glue_switch.sh       # C# bindings: needs mono-complete and a .NET SDK
scons platform=switch target=release tools=no deko3d=yes \
      module_mono_enabled=yes mono_nx_root=../mono-nx
```

The result is `bin/switch_release.mono.nro`. `mono_nx_root` is a clone of mono-nx (`rel-3`) with its prebuilt SDK unpacked in it.
Without C#, leave out the first command, `module_mono_enabled` and `mono_nx_root`; the file is then `bin/switch_release.nro`.

### Releasing

Push a tag that ends in `-switch`. It publishes the Godot 3 and Godot 4 engines together, built from the heads of both branches:
see [`switch_release.yml`](.github/workflows/switch_release.yml).

## Credits

- **The Godot Engine contributors**, for Godot itself
- **[Stary2001](https://github.com/Stary2001/godot)**, whose Switch port this is based on: the heavy lifting!
- **devkitPro / switchbrew**, for devkitA64, libnx and the libraries
- **fincs** (devkitPro), for deko3d, the uam shader compiler and the nouveau port. This wouldn't exist without their work.
- **exelix11**, for [mono-nx](https://github.com/exelix11/mono-nx), which C# support is built on
- **cpasjuste** and **fhidalgosola / utnad**, for their ports and help with development

This is a personal, unofficial project. It isn't affiliated with the Godot Foundation or Nintendo, and comes without any warranty.
