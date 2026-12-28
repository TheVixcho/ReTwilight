# ReTwilight

Ray traced lighting and hair physics for Link, as a mod for
[Dusklight](https://github.com/TwilitRealm/dusklight) 2.0.0.

> **Status: beta (0.1.0).** Ray tracing and hair physics are both experimental. The mod may
> misbehave or crash the game, so back up your save before using it. Linux x86_64 only for now.

This repository contains no game files. You need your own copy of the game, as required by Dusklight.

## Features

**Ray traced lighting (beta)**

- Sun and moon shadows traced against the level and the characters.
- Dynamic lights from torches and effects, with traced shadows.
- One bounce of indirect light.
- Floor reflections (experimental, off by default).

Rays are traced in shaders. Hardware ray tracing cores are not used.

**Link's hair (beta)**

- Gravity and inertia on the original hair while the cap is off.
- Additional strand locks, matched to the original hairstyle.
- A light breeze, weaker indoors.
- Quality levels: original, physics only, very low, medium and high.

## Installation

1. Download `retwilight.dusk` from the [latest release](https://github.com/TheVixcho/ReTwilight/releases).
2. Copy it to `~/.local/share/TwilitRealm/Dusklight/mods`.
3. Start the game and open **Mods > ReTwilight > ReTwilight settings**.

To uninstall, delete the file.

## Settings

The settings window is available in English and Spanish, with help text for every option.
See [docs/SETTINGS.md](docs/SETTINGS.md) or [docs/AJUSTES.md](docs/AJUSTES.md).

## Known limitations

- Linux x86_64 only. There is no Windows or macOS build yet.
- The wolf's fur is untested and may crash the game.
- No extra strands with the Zora armor.
- Bounce light is grainy.
- GPU performance has not been measured.

## Building from source

Requires CMake, Ninja, Clang and the Dusklight v2.0.0 source with its submodules.

```sh
git clone --recursive --branch v2.0.0 https://github.com/TwilitRealm/dusklight ../dusklight-src
cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build build
```

The package is written to `build/mods/retwilight.dusk`.

## Reporting problems

Open an [issue](https://github.com/TheVixcho/ReTwilight/issues) with your GPU, distribution, the
place in the game and what happened. Review logs before attaching them: they may include local paths.

## En español

ReTwilight añade iluminación con ray tracing y física al pelo de Link en Dusklight 2.0.0. Es una
versión **beta**: puede fallar o cerrar el juego, así que guarda una copia de tu partida. Por ahora
solo funciona en Linux. Descarga `retwilight.dusk` desde las releases, cópialo a la carpeta de mods y
ajústalo en **Mods > ReTwilight > Ajustes de ReTwilight**. Detalles en [docs/AJUSTES.md](docs/AJUSTES.md)
y [CHANGELOG.md](CHANGELOG.md).

## License and credits

Released under [CC0 1.0](LICENSE). The sun and moon direction code comes from the shadow mod example
in the Dusklight repository (CC0). ReTwilight is an unofficial fan project, not affiliated with
Nintendo or with the Dusklight team.
