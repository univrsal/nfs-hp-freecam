![img](screenshot.jpg)

# NFS Hot Pursuit (2010) walkaround

A mod that lets you leave the car and walk or fly around the map in first person.
Also skips all the intro sequences and the autolog login screen.

Targets the Steam version 1.0.5.0 (`NFS11.exe`). The mod disables itself on any other exe.

## Controls

| Key | Action |
|---|---|
| F5 | Settings menu (speeds, mouse, hotkeys; saved to `walkaround.ini`) |
| F7 | Walk on/off (you step out next to the car) |
| F6 | Noclip fly on/off |
| Mouse, WASD | Look, move (Shift: run / fly fast) |
| Space / Ctrl | Jump (walk), up / down (fly) |
| F8 | Write debug info to `walkaround.log` |
| F9 | Cycle HUD hiding: never / on foot or flying / always |

## Build

Requires `i686-w64-mingw32-gcc`. Symlink the game folder into the repo root as `Need for Speed Hot Pursuit`, then:

```sh
make -C mod install     # loader (dinput8.dll) + logic DLL
make -C mod logic       # rebuild logic only: hot-reloads in the running game
make -C mod uninstall
```

## Install

Drop the two dlls next to the game's executables.

For Linux: Steam launch options (Proton): `WINEDLLOVERRIDES="dinput8=n,b" %command%`

## Layout

- `mod/src/loader.c` is the persistent `dinput8.dll` proxy. It hooks D3D9 `Present`, owns all code hooks and hot-reloads `walkaround_logic.dll`.
- `mod/src/logic/` holds the mod logic: camera override, walk physics, collision reader and diagnostics.
- `mod/third_party/nuklear/` holds Nuklear and its D3D9 backend (public domain/MIT), with small local patches marked `walkaround patch`.
- `mod/src/logic/boot.c` steers the frontend state machine (HSM) to skip the startup screens; its header comment documents the HSM runtime structures.
- `mod/src/game.h` lists the known addresses and structures.
- `tools/` holds RE helpers:
  - `memscan.py`: memory scanner using `/proc/<pid>/mem`;
  - `colls.py`: lists loaded collision;
  - `decomp.sh`: headless Ghidra decompile. It expects a Ghidra project `ghidra/NFS11` with the exe imported from `re/`.

While the game runs, lines written to `walkaround_cmd.txt` in the game folder run as debug commands: `dump`, `ground`, `shot <name>` (screenshot BMP; `shot ui:<name>[@y]` is a 1:1 crop that includes the mod's menu), `ui open|states` (toggle the menu, log leftover D3D state), `drawtrace`, `hud on|off|stats`, `hsm trace on|off` (log frontend state machine transitions; `hsm_trace=1` under `[debug]` in `walkaround.ini` traces from game start), `watch cam|body|wheel|0xADDR [ms]`.
