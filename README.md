# ReTwilight

Ray traced lighting and hair physics for Link, as a mod for
[Dusklight](https://github.com/TwilitRealm/dusklight) 2.0.0.

> **Status: beta (0.1.0).** Ray tracing and hair physics are both experimental. The mod may
> misbehave or crash the game, so back up your save before using it. Linux x86_64 only for now.

This repository contains no game files. You need your own copy of the game, as required by Dusklight.

## What you get today

- **Long shadows** cast by the sun and moon, which follow the time of day.
- **Real shadows for characters**, traced from their actual meshes.
- **Dynamic lights** from torches and effects, with traced shadows and one light bounce.
- **Hair physics** for Link: gravity, inertia and a gentle breeze.
- **Hair that reacts to the light**: it receives the traced shadows and lights like the rest of the
  scene, and on high quality the loose locks cast shadows too.
- **Optional RT cores mode** (beta) for sun and moon shadows.
- **Everything is opt-in**, with a tabbed settings window in English and Spanish.

## Screenshots

Original game on the left, ReTwilight with ray traced lighting on the right, captured in shader mode.

![Ordon Village: original and ray traced](docs/screenshots/village.jpg)

![Ordon Ranch: original and ray traced](docs/screenshots/ranch.jpg)

![Forest path: original and ray traced](docs/screenshots/forest.jpg)

## Goals

ReTwilight aims for ray tracing that is as native to the game and as complementary to it as
possible, together with effects such as strand hair and any other technology that improves the game
without losing the vision of the original art.

Ray tracing here respects the original look: it adds to the game's lighting and does not replace it
to make the game "realistic" for its own sake.

The end goal is to build tools for modifying the game's graphics freely using Vulkan, not just
another filter in the style of ReShade. This is a direction for the project: today only the optional
RT cores mode for sun and moon shadows uses Vulkan directly.

The hair is the mod's own implementation: strands rooted on the game's hair mesh, simulated on the
CPU and drawn with WebGPU. It does not use AMD TressFX, NVIDIA HairWorks or any other hair library.

## Features

**Ray traced lighting (beta)**

- Sun and moon shadows traced against the level and the characters.
- Dynamic lights from torches and effects, with traced shadows.
- One bounce of indirect light.
- Floor reflections (experimental, off by default).

**Traced in 3D, not a screen filter**

- Rays are tested against the 3D geometry of the scene, so an object can cast a shadow even when it
  is off screen. Screen-space effects, such as typical ReShade filters, cannot do that.
- The effect is applied to the 3D scene before the HUD is drawn, so the HUD is not affected.
- Dynamic lights come from the game itself, and their shadows are traced.
- Sun and moon shadows are new: they can be long at low angles and do not appear in the original game.

Rays are traced in shaders (software) by default.

**RT cores (beta, off by default)**

Sun and moon shadows can instead use the GPU's ray tracing hardware through Vulkan
(`VK_KHR_ray_query`). Enable it in the Shadows tab: *Sun shadows run on: RT cores*. Linux only for
now. Shadows arrive a few frames late, and dynamic lights and bounce light still use shaders. If the
GPU does not support it, the mod falls back to shaders.

**Link's hair (beta)**

- Gravity and inertia on the original hair while the cap is off.
- Additional strand locks, matched to the original hairstyle.
- A light breeze, weaker indoors.
- Quality levels: original, physics only, very low, medium and high.

## Installation

Requires Dusklight 2.0.0 on Linux x86_64 and your own copy of the game.

1. Download `retwilight.dusk` from the
   [Releases page](https://github.com/TheVixcho/ReTwilight/releases). Do not unzip it.
2. Copy it into the `mods` folder of your Dusklight data directory:

   ```sh
   mkdir -p ~/.local/share/TwilitRealm/Dusklight/mods
   cp retwilight.dusk ~/.local/share/TwilitRealm/Dusklight/mods/
   ```

3. Start Dusklight, load your game and open the mods menu: **ReTwilight (BETA)** should be listed
   and enabled.
4. **Everything in the mod is off by default**, so the first start costs nothing. Open *ReTwilight
   settings* and turn on what you want, one feature at a time, watching your frame rate.

You can also point Dusklight at any folder of mods with `--mods /path/to/folder`.

To update, replace the file with the new one. To uninstall, delete it.

## Settings

The settings window is available in English and Spanish, with help text for every option.
See [docs/SETTINGS.md](docs/SETTINGS.md) or [docs/AJUSTES.md](docs/AJUSTES.md).

## Known limitations

- Only tested in game on Linux x86_64. Builds for other platforms are unverified.
- The RT cores mode only works on Linux.
- The wolf's fur is still being tuned; the mane can look feathery.
- No extra strands with the Zora armor.
- Bounce light is grainy.
- GPU performance has not been measured.

## Building from source

Requires CMake, Ninja, Git and a C++ compiler. Dusklight v2.0.0 is downloaded on the first configure.

```sh
cmake -B build -G Ninja
cmake --build build
```

To use an existing Dusklight checkout, add `-DDUSKLIGHT_DIR=/path/to/dusklight`.

The package is written to `build/mods/retwilight.dusk`.

## AI assistance

See [AI_DECLARATION.md](AI_DECLARATION.md) for how AI tools are used in this project.

## Contact

Discord: `thevixcho`

## Reporting problems

Open an [issue](https://github.com/TheVixcho/ReTwilight/issues) with your GPU, distribution, the
place in the game and what happened. Review logs before attaching them: they may include local paths.

## En español

ReTwilight añade iluminación con ray tracing y física al pelo de Link en Dusklight 2.0.0. Es una
versión **beta**: puede fallar o cerrar el juego, así que guarda una copia de tu partida. Por ahora
solo funciona en Linux. Para instalar, descarga `retwilight.dusk` de Releases y cópialo sin
descomprimir en `~/.local/share/TwilitRealm/Dusklight/mods/`. Todo viene desactivado por defecto: actívalo en los ajustes del mod. Se traza con shaders; los núcleos
RT están en beta y se activan en la pestaña Sombras. El trazado es sobre la geometría 3D: un objeto proyecta sombra aunque no salga en
pantalla, y no afecta al HUD. Descarga `retwilight.dusk` desde las releases, cópialo a la carpeta de mods y
ajústalo en **Mods > ReTwilight > Ajustes de ReTwilight**. Detalles en [docs/AJUSTES.md](docs/AJUSTES.md)
y [CHANGELOG.md](CHANGELOG.md).

Nuestra intención es lograr un ray tracing lo más nativo y complementario posible, junto con efectos
como el pelo en mechones y toda tecnología que mejore el juego sin perder la visión del arte
original. El ray tracing busca respetar la esencia: complementa la iluminación del juego, no la
cambia para volverlo "realista sin más". El objetivo final es crear herramientas para modificar los gráficos libremente usando Vulkan, no un
filtro más como ReShade; hoy solo el modo opcional de núcleos RT (sombras de sol y luna) usa Vulkan
directamente. El pelo es una implementación propia del mod; no usa AMD
TressFX ni NVIDIA HairWorks.

Mejoras actuales: sombras alargadas de sol y luna, sombras reales de los personajes, luces dinámicas
con rebote, físicas de pelo y pelo que reacciona a las luces y sombras trazadas.

Contacto en Discord: `thevixcho`.

## License and credits

Released under [CC0 1.0](LICENSE). The sun and moon direction code comes from the shadow mod example
in the Dusklight repository (CC0). ReTwilight is an unofficial fan project, not affiliated with
Nintendo or with the Dusklight team.
