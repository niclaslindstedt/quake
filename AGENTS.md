# Quake 1 — vanilla reference

## Purpose

This directory is a **reference copy of the original Quake (1996)**. Use it to check how the
original game does things, and how it looks and behaves: engine code, renderer, physics,
networking, menus, console, file formats. Its value depends on it staying vanilla:

- **Do not "improve" the engine.** No bug fixes to game behavior, no renderer upgrades, no new
  features, no modernised defaults. When you answer "how does Quake do X", answer from the code
  as id wrote it.
- The only acceptable changes are those needed to compile and run on modern macOS and Linux:
  platform layer, 64-bit correctness and compiler fixes. Keep them minimal and comment them.
  Add any new deviation to the list below.
- When you cite behavior, cite the source file and function (e.g. `WinQuake/sv_phys.c:SV_Physics_Toss`).

## Layout

```
quake/
  Makefile            make / make data / make run / make clean  (wraps Quake/WinQuake/Makefile.sdl)
  run.sh              starts the engine with -basedir .  (extra args are passed through)
  config/default.cfg  key bindings installed as id1/default.cfg (NOT from id, see Deviations)
  tools/agentshot.py  automation: place player, screenshot, fps/render stats (see Agent tooling)
  id1/                game data: local only, git-ignored, NEVER commit or publish
    pak0.pak          2021 re-release pak: shareware + registered content in one file
    music/trackNN.ogg CD soundtrack (stands in for CD audio)
    localization/loc_english.txt   extracted from the re-release QuakeEX.kpf (see below)
    agent_*.cfg       scratch cfgs written (and removed) by tools/agentshot.py
  Quake/              source of https://github.com/id-Software/Quake (commit bf4ac42) + SDL2 port
    WinQuake/         the engine that is built (software renderer, NetQuake)
      sdl/            new SDL2 platform layer (macOS + Linux) and agent commands (all new code lives here)
      Makefile.sdl    build file for this port; output in WinQuake/build-darwin/quake or build-linux/quake
      gl_*.c          GLQuake renderer: in the tree for reference, NOT built
    QW/               QuakeWorld client/server source; only the client is built (`make qwcl`, below)
      Makefile.sdl    builds QW/build-darwin/qwcl or build-linux/qwcl (id's client, software renderer)
      sdl/            the client's SDL2 layer: copies of WinQuake/sdl's video, sound and CD files
    qw-qc/            QuakeWorld QuakeC source: reference only
```

## Game data (never committed)

The repository contains **source code only**. Paks, music, localization and every other
id asset are git-ignored (`.gitignore`). Never add them, not even with `git add -f`. Check
`git status` before committing. To set up a checkout from your own Quake install:

```
make data                      # GAMEDIR defaults to ~/Games/Quake
make data GAMEDIR=/path/to/Quake
```

This copies `id1/pak*.pak` and `id1/music/`, extracts `localization/loc_english.txt` from
`QuakeEX.kpf` (re-release installs), and installs `config/default.cfg`. On this machine the
original install is `~/Games/Quake`: a Windows install with the hipnotic, rogue, ad and quoth mods
and others. Only `id1` is used here.

## Build and run

Builds on macOS (arm64/x86_64, clang) and Linux (x86_64/aarch64, gcc or clang) with one
makefile (`Quake/WinQuake/Makefile.sdl`, picks the OS from `uname -s`). Dependencies:

- macOS: `brew install sdl2 sdl2_mixer` (Homebrew include/lib paths are added automatically)
- Debian/Ubuntu: `apt install build-essential libsdl2-dev libsdl2-mixer-dev zlib1g-dev libgl1-mesa-dev libglu1-mesa-dev`

Flags come from `sdl2-config` and `pkg-config` (`SDL2_mixer`, `zlib`). `make CC=clang` or `CC=gcc` picks the compiler.

```
make                          # build
make run                      # build if needed, then play
make run ARGS="+map e1m1"     # pass engine args: -width 800 -height 600 -fullscreen -scale 1 -hidden ...
./run.sh +timedemo demo1      # benchmark; prints "N frames X seconds Y fps"
```

- Default resolution is 640x480 (8-bit software renderer). The window is scaled by an integer
  factor to fit the desktop. Max is 1280x1024 (`MAXWIDTH`/`MAXHEIGHT` in `r_shared.h`).
- Alt+Enter (Cmd+Enter on macOS) toggles fullscreen; Cmd+Q quits on macOS; `` ` `` opens the console.
- `config.cfg` is written to `id1/` on a clean quit (SIGTERM counts as clean, through SDL_QUIT).
  Delete it to get the defaults back. `agent_quit` does not write it.
- The engine prints `PackFile:` / `FindFile:` lines for every file it loads. That is original behavior.
- On Linux the console background reads `(Linux Quake 1.30) 1.09` instead of `1.09`: id's own
  `#ifdef __linux__` in `draw.c:Draw_ConsoleBackground`. Everything else renders identically.

### The original QuakeWorld client (`make qwcl`)

```
make qwcl                     # Quake/QW/build-<os>/qwcl: id's QuakeWorld client (2.40), software renderer
mkdir -p qw && cp some.qwd qw/
SDL_VIDEODRIVER=offscreen Quake/QW/build-linux/qwcl -basedir . -nosound -nocdaudio +timedemo some
```

Use it to check that a client recording (`.qwd`) plays in the original program, or to connect to a
QuakeWorld server as the 1997 client did. It reads `id1/` and writes into `qw/` (git-ignored).
It has none of the agent commands; `screenshot` writes `qw/quakeNN.pcx`. The server (`QW/server`)
is not built.

## Agent tooling

Use this to look at how the original game renders a place, or to measure it.
`screencapture` does not work from the agent sandbox, so always use these tools.

### tools/agentshot.py (start here)

```
tools/agentshot.py --map e1m1 --out /tmp/q1/e1m1
tools/agentshot.py --map e1m1 --pos 480 -100 88 --angles 20 180 0 --weapon lightning \
    --pause --bench 120 --out /tmp/q1/shot
tools/agentshot.py --map dm3 --pos ... --angles ... --nohud --cmd "r_drawviewmodel 0" --out /tmp/q1/x
tools/agentshot.py --demo demo1 --out /tmp/q1/demo1        # timedemo fps + a mid-demo screenshot
tools/agentshot.py --game hipnotic --map hip1m1 --out /tmp/q1/hip1m1   # a mission pack beside id1
tools/agentshot.py --renderer gl --map e1m1 --out /tmp/q1/gl  # GLQuake
```

The script runs a hidden window (`--show` to see it) with sound off (`--sound` turns it on).
It waits until the map is loaded and the console has retracted, then:

1. turns on `+mlook` (so the pitch from `--angles` holds; without it the view recentres the
   pitch while standing), and enables god and notarget (`--no-god`, `--no-notarget` to skip)
2. gives the weapon and ammo, then selects the weapon
3. runs `setpos`, then any `--cmd` lines
4. waits `--settle` frames (default 30)
5. runs `setpos` again and pauses the world if `--pause` (hides the pause plaque)
6. measures `--bench` frames (default 60), captures the screenshot (or at `--shot-at`), and quits

Outputs: `<out>.png` (native engine resolution, exactly the 8-bit frame through the palette),
`<out>.ents.<T>.json` for each `--ents` time,
`<out>.json` and `<out>.log` (engine stdout). The JSON is also printed to stdout. Exit code 0 means
success. A run takes about 2–3 s.
Engine errors (unknown map or demo, `Host_Error`, `Sys_Error`) make the run fail in about a second.
The interface is the same as in the Quake 2 reference repo (`niclaslindstedt/quake2`).

Headless (Linux servers, CI, containers): the window is created hidden and the capture is
taken from the 8-bit buffer, so no display is needed: with no display SDL picks its `offscreen`
driver (`SDL_VIDEODRIVER=dummy` also works). GLQuake runs there too: SDL's offscreen driver makes
its GL context through EGL (Mesa's llvmpipe), so `--renderer gl` needs no `xvfb-run` either. The engine log has a `VID: SDL video driver X, renderer Y`
line. The `opengl` SDL render driver is only a hint; without GL, SDL falls back to its
`software` renderer, which does not change the 8-bit frame.

- Weapons: `axe shotgun supershotgun nailgun supernailgun grenadelauncher rocketlauncher lightning`,
  or `1`–`8`, or `sg ssg ng sng gl rl lg`.
- Other options: `--skill 0-3`, `--fov`, `--width/--height`, `--timeout`.
- `--pos` is the player **origin**; the eye is origin + 22 z (`state.eye` in the JSON).
- `--angles` is pitch yaw roll in degrees: pitch > 0 looks **down**, yaw 0 = +X, 90 = +Y.
  Angles sent by the server are quantised to 360/256 degrees (vanilla protocol), so expect
  e.g. -19.7 for -20. (Quake 2 sends 16-bit angles, so its results are almost exact.)
- Find coordinates with `getpos` in the console, or read `state.setpos` from a previous run's
  JSON: it is a ready-to-paste `setpos` line. The default spawn of e1m1 is `480 -352 88`, yaw 90.

JSON fields:
- `bench.fps`: real frame rate. It is **capped at 72** by `Host_FilterTime`, which is vanilla.
- `bench.fps_uncapped`: 1000 / (render_ms + present_ms).
- `bench.frame_ms`, `bench.render_ms` and `bench.present_ms`: avg/min/max. `render_ms` runs from the
  start of `R_RenderView` until the frame is complete (3D view + 2D); `present_ms` is palette
  conversion + SDL.
- `bench.per_frame_avg`: the `r_speeds` counters (`faceclip`, `polys_considered`, `polys_drawn`)
  plus alias models drawn, visible entities, surface-cache builds (`c_surf`), and out-of-surfaces/edges.
- `state`: the player **in the captured frame** (written by `agent_capture` on the frame it saves):
  map, levelname, origin, eye, angles, `setpos`, weapon, health, armor, ammo, items bits,
  monsters/secrets counts, skill, time (client), `realtime` (the host's clock, which
  GLQuake scrolls its sky and ripples its water on), `sv_time` (server game time of that frame),
  paused, view leaf and contents, resolution, refdef rect, fov, viewsize.
- `bench_state`: the same fields at the end of the bench (before the screenshot).
- A `--pos` inside solid does not stick: the game puts the player back where they stood (the
  spawn on a fresh map), and `state.origin` and the picture both show that place. Compare
  `state.origin` with `--pos` to tell.

### Console commands (sdl/agent.c; not in vanilla Quake)

| Command | Effect |
|---|---|
| `setpos x y z [pitch yaw roll]` | Teleport the local player (needs a local server). Zeroes velocity and sends `svc_setangle`. |
| `getpos` | Print the current position as a `setpos ...` line. |
| `agent_when_ready <cmds>` | Run `<cmds>` once the client is fully signed on, the console has retracted, and `agent_settle` (default 10) frames have passed. |
| `agent_sleep <frames> <cmds>` | Run `<cmds>` after N presented frames. Quote multiple commands: `agent_sleep 10 "god; impulse 7"`. |
| `agent_capture <file.png> [state.json]` | Write the next finished frame as a PNG at native resolution; with a second path, also write the state JSON (`{"state": {...}}`) of that same frame. |
| `agent_bench <frames> <file.json>` | Measure the next N frames and write bench + state JSON (also prints a summary line). |
| `agent_info [file.json]` | Write the state JSON (or print to stdout) and print a `setpos` line. |
| `agent_key <key>` | Press and release a key (key names as for `bind`: `ESCAPE`, `ENTER`, `MOUSE1`, ...), as if typed (`keys.c:Key_Event`). |
| `agent_quit` | Exit immediately: no quit menu, no `config.cfg` write. |
| `agent_ents <file.json> [classname-prefix]` | Write every live server entity (only those whose classname starts with the prefix, e.g. `monster_`, when given) as JSON (fields below) and print `agent_ents: N entities -> file`. Needs a local server. |
| `agent_at <seconds> <cmds>` | Run `<cmds>` once the **server's** game time (`sv.time`, the QuakeC `time`) is at least `<seconds>`: checked once per presented frame, so it fires on the first frame at or after that time. Up to 32 pending, fired in the order queued; a time already passed fires on the next frame. Waits while no server runs; not cleared by a map change. Quote multiple commands. |
| `agent_loadtimes 0\|1` | GE timing addition. With 1, the first frame drawn in a newly loaded map prints the map's load by stage, in ms: `load: <stage> <ms> ms <count>x` (a stage met more than once, as each brush model's read, adds up) and `load: total`. Stages: `sv.start`, `bsp.geometry`, `bsp.textures`, `bsp.lighting`, `bsp.faces`, `bsp.rest` (one BSP read), `sv.world`, `sv.models`, `sv.spawn` (the entities' spawn functions), `sv.settle` (the first physics frames and the baselines), `cl.serverinfo`, `cl.models`, `cl.sounds`, `cl.newmap` (the renderer's new map), `frame.first` (from there until the first frame is drawn). Set it before the map loads: `./run.sh -hidden -nosound +agent_loadtimes 1 +map e1m1 +agent_when_ready agent_quit`. A demo's load starts at `cl.serverinfo`. |
| `-hidden` (command-line option) | Create the window hidden; rendering and capture still work. |
| `-agentstep` (command-line option) | Every main-loop pass is one accepted host frame on a fake 1/72 s clock, run as fast as the machine allows. With `host_framerate 0.0138889` a run repeats bit for bit (see below). |

#### Entities at a game time (`agent_ents`, `agent_at`, `--ents`, `--shot-at`, `--fixed`)

```
tools/agentshot.py --map e1m3 --skill 1 --fixed --ents 0,3 --ents-filter monster_ --shot-at 3 --out /tmp/q1/e1m3
```

- `--ents T[,T...]`: server times in seconds. At each, `agent_ents` writes `<out>.ents.<T>.json`
  (`<T>` exactly as given). `--ents-filter PREFIX` limits them to classnames starting with
  PREFIX (default: all). The paths are in the result JSON under `ents`.
- `--shot-at T`: take the screenshot on the frame drawn right after server time T instead of after
  `--settle`/`--bench`. The run quits only after the last `--ents`/`--shot-at` time.
- `--fixed`: passes `-agentstep` and sets `host_framerate 0.0138889` (1/72 s per server frame) before
  the map loads. Without it the step follows the wall clock, and the number of times the
  main loop calls the host between two accepted frames (each call draws one random number,
  vanilla `host.c:_Host_Frame`) changes the monsters' random choices, so runs differ. With it,
  the entity files and the screenshot repeat byte for byte (checked on e1m3 and e2m2, two runs
  each). It runs faster than real time, so the `bench` fps numbers mean nothing in this mode.
- `--pause` freezes `sv.time`, so it is refused together with `--ents`/`--shot-at`.
- god and notarget are still on by default (`--no-god`, `--no-notarget`); they are applied when
  the client is ready, after the player has entered.
- The JSON at `--ents 0` (or `1.2`) is the first frame after loading, before the player has entered.
- At most 31 `--ents`/`--shot-at` times in one run.

**Times.** `sv.time` is **1.2** when a map has loaded (measured: the first sample on e1m3 and
e2m2 reads `1.2000000000000002`; the server starts at 1.0 and runs two 0.1 s frames while
spawning). The next server frame is **1.3** (it also steps 0.1 s). With `--fixed` every frame
after that adds 0.0138889, so sample times land on 1.3 + k/72 (asking for 3 gives
`3.008334720693529`, the first frame at or after 3). The player is in the world from sv.time
1.3278 on e1m3 (two frames after 1.3). Use the `time` in each file, not the time asked for.
`agent_at` reads its time as a double, so `agent_at 1.2` fires on the 1.2 frame.

`agent_ents` JSON (floats printed with 9 significant digits, so they round-trip; NaN/inf as `null`):

```
{"map": "e1m3", "skill": 1, "time": 1.2000000000000002, "source": "game", "filter": "monster_",
 "entities": [{"num": 54, "classname": "monster_zombie", "targetname": "t79", "target": "",
   "model": "progs/zombie.mdl", "origin": [40, -468, -359.96875], "angles": [0, 90, 0],
   "mins": [-16, -16, -24], "maxs": [16, 16, 40], "velocity": [0, 0, -80], "health": 60,
   "takedamage": 2, "deadflag": 0, "movetype": 4, "solid": 3, "flags": 544, "onground": true,
   "groundentity": 0, "waterlevel": 1, "frame": 0, "nextthink": 1.34089792, "enemy": -1,
   "spawnflags": 256}, ...]}
```

- `time` is `sv.time` (double, 17 digits). `skill` is the `skill` cvar. `map` is the server's map name.
  `source` is always `"game"`: the fields are the engine's own `entvars_t`, which every progs.dat
  (every mod) has, so a mod gets the same dump (the other references say `"engine"` for a mod whose
  game code has no agent code).
- `num` is the entity number; free entities are skipped. Strings that are unset are `""`.
- `origin`, `angles`, `mins`, `maxs` (relative to origin), `velocity`, `health`, `frame`,
  `nextthink` are the entity's fields as the game holds them.
- `takedamage`, `deadflag`, `movetype`, `solid`, `flags`, `waterlevel`, `spawnflags` are the
  integer values of those fields. `onground` is the FL_ONGROUND bit (512) of `flags`.
- `groundentity` is the number of the entity it stands on (0 = the world) when `onground`,
  else -1. `enemy` is the enemy's entity number, or -1 when none (the world).

Vanilla commands that are useful here: `god`, `notarget`, `noclip`, `give <2-8|s|n|r|c|h> [n]`,
`impulse <n>` (weapon select, 9 = all weapons), `map`, `skill`, `pause` (needs `pausable 1`),
`showpause 0`, `viewsize 120` (no HUD), `fov`, `r_drawviewmodel 0`, `r_speeds 1`,
`r_dspeeds 1`, `timedemo demo1`, `screenshot` (writes `id1/quakeNN.pcx`).

You can also drive the engine by hand: `./run.sh -hidden -nosound +map e1m1 +agent_when_ready exec agent_x.cfg`.
Write the cfg as `id1/agent_x.cfg` (in the gamedir root: with only the shareware `pak0.pak`,
vanilla `COM_FindFile` refuses any path containing `/`), and end it with `agent_quit`.
Engine paths are limited to `MAX_OSPATH` (128 chars), so keep `-basedir` short (agentshot
passes `-basedir .`). Always make sure no `quake` process is left running (`pkill -f 'build-.*/quake'`).

## Data caveat: the re-release progs.dat

The only data available is the **2021 re-release** `pak0.pak`. Its maps, models, sounds and
textures are the originals, plus `.lit` files that this engine ignores. But its **`progs.dat`
(the QuakeC game logic) is the re-release version, not 1.06/1.09.** It uses only standard
builtins, so it runs on this engine, with these differences:

- It prints localization keys (`$qc_got_item`, `$map_start_e1`) with `{}`/`{0}` placeholders
  instead of literal text. These are resolved by `sdl/loc.c` using `id1/localization/loc_english.txt`.
- It reads and writes the cvars `campaign` and `horde`. These are registered as dummies in `sv_main.c`.
- Maps contain a `fog` worldspawn key, which gives a harmless "'fog' is not a field" warning.

The freely redistributable **shareware 1.06** `pak0.pak` (episode 1 only, original `progs.dat`
and `default.cfg` inside, no localization file) also works: `loc.c` then passes strings through
unchanged. It is what to use for testing where the full data isn't available (e.g. CI or cloud
machines): download `quake106.zip` (e.g. from ftp.gwdg.de's idstuff mirror), extract
`ID1/PAK0.PAK` from `resource.1` (an LHA archive; `7z x` or `lha`/`lhasa` can read it) into
`id1/pak0.pak`. Never commit it either.

For **original QuakeC game logic** (monsters, weapons, items), the 1.06 QuakeC source is not in
this repo. Treat `id1` gameplay details that come from progs as "re-release", not vanilla.
`Quake/qw-qc/` is the QuakeWorld variant: close, but not identical.

### The same in every reference (`../quake`, `../quake2`, `../quake3`, `../rtcw`)

The four reference repos keep one agent interface; this table is the same in each AGENTS.md, so keep
them in step when one changes. Where a game differs, the cell says how.

| Piece | Quake | Quake II | Quake III | RtCW |
|---|---|---|---|---|
| `agentshot.py` map run: `--map --pos --angles --weapon --skill --fov --nohud --settle --bench --pause --cmd --width --height --show --sound --timeout --out` | yes | yes | yes (`--skill` is the bots' skill) | yes |
| `--demo` (timedemo + a capture) | yes | yes | yes | yes |
| `--game` (a mission pack or mod beside the base folder) | `-game` | `game` | `fs_game` | `fs_game` |
| `--ents`, `--ents-filter`, `--shot-at` (game time, s) | `sv.time` (map loads at 1.2) | level time (first frame 0.2) | since map start | since map start |
| `--fixed` (runs repeat byte for byte) | `-agentstep` + 1/72 s | `fixedtime` MS | `-agentstep` MS | `-agentstep` MS |
| `agent_ents` under a mod's own game code (`"source"`: `"game"` = every field, `"engine"` = only what the engine shares with any game, the rest `null`) | every field in every mod (`entvars_t` is the same in every progs.dat) | mission packs: every field (their library has the agent code); other mods: `"engine"` | Team Arena: every field (its qagame is built from this source); other mods: `"engine"` | other mods: `"engine"` |
| `state` = the screenshot's frame, `bench_state` = end of the bench | yes | yes | yes | yes |
| Headless Linux with no display | software and GL run (SDL offscreen) | soft runs offscreen; GL starts `xvfb-run` itself | starts `xvfb-run` itself | starts `xvfb-run` itself |
| Commands `setpos getpos agent_when_ready agent_sleep agent_capture <png> [state.json] agent_bench agent_info agent_quit agent_ents agent_at agent_key agent_loadtimes` | yes | yes | yes | yes |
| Pausing the world | vanilla `pause` (`pausable 1`) | vanilla `pause` | `agent_pause` | `agent_pause` |
| Hiding the HUD | vanilla `viewsize 120` | `agent_hud 0` | vanilla `cg_draw2D 0` | vanilla `cg_draw2D 0` |
| Game-specific extras | `--renderer soft\|gl` | `--renderer soft\|gl` | `--bots`, `--gametype`, `--maxfps`, `--windowed` | `--mp --team --class`, `--save/--load`, `agent_pregame`, `agent_team`, `--maxfps`, `--windowed` |

## Deviations from upstream id source

All in `Quake/WinQuake/`. To see the exact edits, diff against upstream id-Software/Quake commit bf4ac42 (`git log` here starts with the pristine upstream import).

Platform layer (new files in `sdl/`, shared by macOS and Linux, replacing `sys_linux.c`, `vid_x.c`, `snd_linux.c`, `cd_linux.c`):
- `sys_sdl.c`: main loop, timers (SDL performance counter), file I/O. Heap defaults to 64 MB
  (original Linux: 8 MB; use `-mem N`). Sleeps 1 ms per frame, except during timedemo.
- `vid_sdl.c`: 8-bit framebuffer → palette → ARGB texture → SDL renderer. Also input
  (key mapping, relative mouse grabbed only while `key_dest == key_game`).
- `snd_sdl.c`: Quake's DMA ring buffer, consumed by an SDL_mixer post-mix callback at 44.1 kHz.
- `cd_sdl.c`: `CDAudio_*` plays `<gamedir>/music/trackNN.{ogg,mp3,flac,wav}`. Adds a `cd` command.
- `loc.c`: re-release string localization (not original).
- `agent.c`: automation commands (`setpos`, `agent_*`) and a PNG writer. These are debug aids,
  not original. `vid_sdl.c` calls `Agent_Frame` once per presented frame and supports `-hidden`.
- `agent.c`: `agent_ents` (entity dump as JSON) and `agent_at` (commands at a server time). They
  only read the server's state; game behaviour is unchanged.
- GE timing addition (map-load stages, `agent_loadtimes`): `Agent_LoadStage` in `agent.c`, its
  prototype in `quakedef.h`, and one-line calls marked `// GE timing addition` in `sv_main.c`
  (`SV_SpawnServer`), `model.c` (`Mod_LoadBrushModel`) and `cl_parse.c` (`CL_ParseServerInfo`). They
  read the clock only; game behaviour is unchanged.
- `sys_sdl.c`: `-agentstep` (opt-in, for repeatable agent runs) calls `Host_Frame` once per
  loop pass with a fake time of 1/72 s + 1e-6, with no sleep, so no call is rejected by the 72 fps
  cap. Without the option the loop is unchanged.
- GLQuake (`build-*/glquake`, built beside `quake` by `Makefile.sdl` from id's `gl_*.c` with
  `-DGLQUAKE`): `vid_sdl.c`'s `GLQUAKE` half opens an SDL GL window and carries `gl_vidnt.c`'s
  palette, gamma (`Check_Gamma`: 0.7 unless `-gamma`), `GL_Init` (no multitexture),
  `GL_BeginRendering` and `GL_EndRendering`; `agent.c` reads the shot with `glReadPixels` and reports
  `"renderer": "gl"` (the software counters read 0). id's GL files are built as they are, with the
  implicit-declaration and return-type errors turned back into warnings; on macOS
  `sdl/darwin-gl/GL/` maps `<GL/gl.h>` and `<GL/glu.h>` to the OpenGL framework's headers. `agentshot.py --renderer gl`
  runs it; headless it renders through SDL's offscreen driver and EGL (Mesa's llvmpipe).
- x86 assembly is not used (`id386` = 0). The C fallbacks are id's own.

Engine edits (64-bit and compiler fixes only):
- QuakeC strings: `pr_strings + ofs` / `ptr - pr_strings` replaced with `PR_GetString` /
  `PR_SetEngineString` (`pr_edict.c`). Engine-side strings outside the progs block get negative
  indices into a table. `G_STRING`/`E_STRING` in `progs.h` use it.
- Edict size rounded up to 8 bytes; surface cache blocks are 8-byte aligned (`d_surf.c`).
- `STRUCT_FROM_LINK` and `D_SCAlloc` use `offsetof`; pointer→int casts fixed (`d_edge.c`, `snd_mem.c`).
- Missing includes and prototypes (`net_udp.c`, `world.h`, `quakedef.h`).
- Re-release hooks: `PF_VarString` and `PF_WriteString` (`pr_cmds.c`) and the server info message
  (`sv_main.c`) pass strings through `LOC_GetString`. `PF_VarString`'s buffer is 1024 (was 256).
- `r_main.c:R_RenderView_` always sets `r_time1` (originally only when `r_speeds`, `r_dspeeds`
  or `r_timegraph` was on), so the agent can report render time. It has no visible effect.
- Built with `-fcommon` because the code relies on tentative definitions shared across files
  (gcc >= 10 and clang >= 11 default to `-fno-common`).

Data not from id:
- `config/default.cfg` (installed as `id1/default.cfg`) is hand-written: the re-release pak ships none. It has a classic-style layout
  plus WASD, mouse1 attack and `+mlook`. **Don't use it as a reference for the original default
  bindings.**

QuakeWorld client (`Quake/QW/`; built only by `make qwcl`):
- `Makefile.sdl`: id's `Makefile.Linux` client objects without the x86 assembly and the X11, OSS and
  Linux CD files; `-Dstricmp=strcasecmp` as id's makefile has, `-fcommon`.
- `sdl/vid_sdl.c`, `sdl/snd_sdl.c`, `sdl/sdl_audio.h`, `sdl/cd_sdl.c`: WinQuake's SDL files with the
  GLQuake half and the agent hooks left out, `Sys_DoubleTime` for the clock, empty
  `VID_LockBuffer`/`VID_UnlockBuffer`, and music read from `id1/music`.
- 64-bit and compiler fixes, each marked `SDL port`: `STRUCT_FROM_LINK` with `offsetof`
  (`common.h`), `d_edge.c` and `d_surf.c` as in WinQuake, `md4.c` 4-byte `UINT4` (wrong map
  checksums otherwise), `common.c:Info_RemoveKey` moving the text with `memmove` (`strcpy` on overlapping
  text scrambled the player's info, and servers refused him), includes in `quakedef.h` and `net_chan.c`, `int` where id left it implicit (`menu.c`,
  `screen.c`: gcc 14 and clang refuse it), and `r_sprite.c:R_SetupAndDrawSprite`
  stepping by `sizeof (*pv)` (with 8-byte pointers it stepped one float too few and overran the
  stack in `D_DrawSprite`).

## Where things are (WinQuake)

| Area | Files |
|---|---|
| Main loop / host | `host.c` (`Host_Frame`, 72 fps cap in `Host_FilterTime`), `host_cmd.c` |
| Server / physics | `sv_main.c`, `sv_phys.c`, `sv_move.c` (monster stepping), `sv_user.c`, `world.c` (hull traces) |
| QuakeC VM | `pr_exec.c`, `pr_edict.c` (entity parsing, progs loading), `pr_cmds.c` (builtins) |
| Client | `cl_main.c`, `cl_parse.c` (protocol), `cl_input.c`, `cl_tent.c`, `cl_demo.c`, `view.c` (bob, roll, damage kick, palette shifts), `chase.c` |
| Software renderer | `r_*.c` (front end: BSP, edges, alias models, particles), `d_*.c` (rasterisers, surface cache), `draw.c` (2D) |
| Models / BSP loading | `model.c`, `bspfile.h`, `modelgen.h`, `spritegn.h` |
| UI | `menu.c`, `console.c`, `sbar.c` (status bar), `screen.c`, `keys.c` |
| Sound | `snd_dma.c` (spatialisation, channels), `snd_mix.c`, `snd_mem.c` (WAV loading/resampling) |
| Filesystem / utils | `common.c` (pak files, `COM_*`, parsing), `cmd.c`, `cvar.c`, `zone.c` (hunk/zone/cache memory), `wad.c`, `mathlib.c` |
| Networking | `net_main.c`, `net_dgrm.c`, `net_udp.c`, `net_loop.c`, `protocol.h` |
