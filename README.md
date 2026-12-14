<div align="center">
  <img src="res/logo.png" width="160" alt="VoxelWreck logo">
  <h1>VoxelWreck</h1>
  <p><b>A voxel destruction sandbox on a custom C++ / OpenGL 3.3 engine</b></p>

  <a href="../../releases/latest"><img src="https://img.shields.io/github/v/release/stz-dev/VoxelWreck?style=flat-square&label=download" alt="Latest release"></a>
  <img src="https://img.shields.io/badge/platform-Windows-0078d6?style=flat-square" alt="Platform">
  <img src="https://img.shields.io/badge/C%2B%2B-17-00599c?style=flat-square" alt="C++17">
  <img src="https://img.shields.io/badge/OpenGL-3.3-5586a4?style=flat-square" alt="OpenGL 3.3">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-green?style=flat-square" alt="MIT"></a>
  <img src="https://img.shields.io/badge/mods-Lua-2c2d72?style=flat-square" alt="Lua mods">

  <p>
    <a href="README.md"><img src="https://img.shields.io/badge/lang-en-red?style=flat-square" alt="English"></a>
    <a href="README.ru.md"><img src="https://img.shields.io/badge/lang-ru-blue?style=flat-square" alt="Русский"></a>
  </p>
</div>

Every wall, roof and tree is made of voxels you can smash, cut, burn and blow up.
Buildings lose their supports and collapse, fire spreads through wood, fuel flows and
burns, and you can drive, fly or sail through the wreckage you made.

![Destruction](docs/screenshots/destruction.jpg)

## Contents

- [Features](#features)
- [Screenshots](#screenshots)
- [Download](#download)
- [Controls](#controls)
- [Modding](#modding)
- [Building from source](#building-from-source)
- [Command-line options](#command-line-options)
- [Changelog](#changelog)

## Features

- **Fully destructible worlds.** Structural physics: masonry bonds to masonry, wood and metal hang on it, glass and fabric carry nothing. Break the columns and the building falls.
- **Random worlds.** Up to 10 world slots, random city or the classic map, 4 sizes from 512×512 to 2048×1536 voxels. Rename, copy, delete and import `.vxm` maps. Worlds are stored compressed.
- **29 tools.** Sledgehammer, rifles, shotgun, rocket and grenade launchers, pipe bombs, C4, blowtorch, laser cutter, flamethrower, railgun, airstrike, grab gun, rope, beam builder, jerrycan, water bucket and more.
- **Fire and liquids.** Fire spreads, smokes and burns out. Fuel and water flow like in block-building games: pour fuel, light it, put it out with water.
- **10 vehicles.** Car, van, pickup, sports car, truck, bus, tank, plane, helicopter and boat. Real fuel tanks in litres that can leak.
- **Circuits.** Wires, levers, buttons and lamps; a powered wire sets off C4.
- **Enemies through mods.** Chasers, gunners, kamikaze bombers and menders that rebuild what you broke, with spawn rules (night, rain, rooftops, after X voxels destroyed…).
- **Map editor** with custom materials, building presets and spawn points.
- **Renderer.** Deferred lighting, sun and near shadows, voxel GI, SSAO, SSR, fog, rain, day/night. Chunk meshes live in shared GPU buffers and are drawn with multi-draw calls.

## Screenshots

| | |
|---|---|
| ![Explosion](docs/screenshots/explosion.jpg) | ![Fire](docs/screenshots/fire.jpg) |
| ![Plane](docs/screenshots/plane.jpg) | ![Enemies](docs/screenshots/enemies.jpg) |
| ![Random world](docs/screenshots/world.jpg) | ![Night and rain](docs/screenshots/night_rain.jpg) |

## Download

Get `VoxelWreck_portable.zip` from the **[latest release](../../releases/latest)**, unpack it anywhere and run `VoxelWreck.exe`. No installation needed.

**Requirements:** Windows 10/11 (64-bit), a GPU with OpenGL 3.3, about 2 GB of free RAM (6 GB for the huge world size).

## Controls

| Key | Action |
|---|---|
| Mouse / LMB | Aim / use tool (throw: hold and release) |
| RMB | Alternative action (C4: detonate) |
| W A S D | Move · Shift run · Space jump |
| 1–0, wheel | Tool slots · Tab inventory |
| E | Pick up / enter or leave vehicle / flip a lever |
| F | Free-fly camera |
| T | Slow motion |
| H / F3 / F11 | Hints / debug / fullscreen |
| Esc | Menu |

**Vehicles:** W/S throttle, A/D steer, Space handbrake. The plane and helicopter fly where the mouse points; W/S/A/D take manual control. Plane: Shift/Ctrl thrust. Helicopter: Shift/Space up, Ctrl down. Tank: the turret follows the mouse, LMB fires.

## Modding

Mods are Lua scripts in the `mods` folder and are switched on in **Menu → Mods**. A mod can add tools, react to explosions and resets, spawn objects and define enemies:

```lua
function onInit()
  -- chasers come for the player at night
  game.defineEnemy("Stalker", {
    kind = "chaser", hp = 60, speed = 30, damage = 9, color = {120, 30, 35},
    spawn = {where = "near_player", minDist = 90, maxDist = 170, max = 3, interval = 20, night = true},
  })
end
```

Full API: [`mods/README.txt`](mods/README.txt) · examples: [`mods/example`](mods/example), [`mods/enemies`](mods/enemies).

## Building from source

You need **MinGW-w64 g++** (C++17) or **MSVC**. Lua 5.4 is included in `third_party/lua`.

```bat
build.bat            :: builds VoxelWreck.exe
make_portable.bat    :: builds and packs dist\VoxelWreck_portable.zip
```

```
src/          engine and game (render, physics, structure, fire, liquid, vehicles, enemies, UI, editor)
mods/         mod API docs and example mods
res/          icon and logo
third_party/  Lua
```

## Command-line options

| Option | Purpose |
|---|---|
| `--demo` | Scripted fly-through with an FPS log |
| `--firedemo` | Large fire stress test |
| `--genshot --wsize N` | Generate a random world of size N (0–3) and take screenshots |
| `--memlog` | Write memory use per loading stage to `mem_log.txt` |

## Changelog

See [CHANGELOG.md](CHANGELOG.md) and the [releases page](../../releases).

## License

[MIT](LICENSE). Lua 5.4 in `third_party/lua` is © Lua.org, PUC-Rio, MIT license.
