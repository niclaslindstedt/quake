# Quake for macOS (id Software GPL source) — vanilla reference

Native macOS (Apple Silicon / x86_64) build of the original Quake source released by
id Software under the GPL (https://github.com/id-Software/Quake, commit `bf4ac42`).
It is meant as a **vanilla reference**: you can check how the original game works, looks and
performs. The engine in `Quake/WinQuake/` (software renderer) is unchanged except for 64-bit
and compiler fixes. The macOS platform layer (SDL2 video, input and audio, with OGG music in
place of CD audio) and the automation tooling live in `Quake/WinQuake/macos/` and `tools/`.

The first commit is the pristine upstream import, so `git diff <first commit>` shows every change.

## Requirements

    brew install sdl2 sdl2_mixer

## Game data (not included)

This repository contains source code only. Quake's game data is copyrighted: copy it from
your own copy of Quake:

    make data                          # from ~/Games/Quake
    make data GAMEDIR=/path/to/Quake   # id1/pak0.pak (+pak1.pak), id1/music/

The 2021 re-release data works as well: `make data` also extracts its English localization file
from `QuakeEX.kpf`.

## Build and run

    make             # build
    make run         # build if needed, then play (ARGS="+map e1m1" to pass options)

Cmd/Alt+Enter toggles fullscreen and Cmd+Q quits.

## Automation

    tools/agentshot.py --map e1m1 --pos 480 -352 88 --angles 0 90 0 --weapon rocketlauncher --out /tmp/shot

This loads the map, places the player, writes `/tmp/shot.png` and `/tmp/shot.json`
(fps, render timings, renderer counters, player state). See `AGENTS.md`.

## License

GPL v2: see `LICENSE`.
