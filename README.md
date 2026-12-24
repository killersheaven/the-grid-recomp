# The Grid | Alpha 0.1

A Killers' Heaven project: static recompilation of Midway Zeus 2 arcade games, starting with **The Grid** (© 2000 Midway Games Inc.), so they run natively on PC from your own ROM set.

Killers' Heaven is not affiliated with Midway, Warner Bros. or any rights holder. Game names are used only to identify the games this works with.

**Bring your own game files.** This repository holds only our code, tools and docs: no ROMs, no ROM-derived output.

- Release notes: `CHANGELOG.md`
- License for original project code: BSD-3-Clause (`LICENSE`); third-party credits and terms: `THIRD-PARTY-NOTICES.md`.

## Development preview

This repository is being staged from the verified private source baseline e0202c3. Final launcher integration (including fixed earned title attribution), clean-build verification and independent review are pending.

Port version **v0.1.0-alpha** targets the original **The Grid v1.2 arcade ROM revision**. This is an early alpha: some textures are not rendered correctly and some scenes may have visual issues. Older arcade revisions v1.1 and v1.01 are planned but not supported by this build workflow. Windows is the primary test platform. Linux has SDL2 window, audio and controller support. Android builds a debug-signed APK for sideloading on a device with a controller. Cabinet linking and later arenas still need release verification.

### Required ROMs / security PIC

Use your own legally obtained complete v1.2 set (MAME short name `thegrid`); extract these into one directory. The native host uses the first 13 files and MAME expects the complete set for reference capture.

| Purpose | Files | Size each |
|---|---|---|
| Main program | `thegrid-12.u10`, `thegrid-12.u11`, `thegrid-12.u12`, `thegrid-12.u13` | 1 MiB |
| Banked game data | `the_grid.u18`, `the_grid.u19`, `the_grid.u20`, `the_grid.u21`, `the_grid.u22`, `the_grid.u23` | 4 MiB |
| DCS2 sound | `the_grid.u2`, `the_grid.u3`, `the_grid.u4` | 4 MiB |
| Security PIC (MAME capture) | `pic16c57.u76` | 8,191 bytes |

No separate BIOS archive is listed by the [pinned MAME driver](https://github.com/mamedev/mame/blob/a73f65ad9f576c5cf33709c2ce78edafa25f0491/src/mame/williams/midzeus.cpp). Keep the full set available for MAME. No ROMs, BIOS dumps, lifted game code, generated game assets or prebuilt executables are distributed. The builder checks program and data hashes before compiling.

### Desktop build and smoke test

Use Python 3.12 or newer, GCC with C++20 support (MinGW-w64 on Windows), and a MAME source checkout at `a73f65ad9f576c5cf33709c2ce78edafa25f0491`. For Linux windowed play, install SDL2 development headers and `pkg-config` before building.

Extract or check out this release source and run the following from its root. Replace the angle-bracketed paths with your own paths. You also need a MAME **0.289 executable** and your complete, unzipped The Grid v1.2 set. Keep that set in a folder named `thegrid` so MAME can find it. If your MAME set lives elsewhere, pass `--mame-rompath "<directory containing thegrid.zip or thegrid/>"`.

```text
python -I tools/build_grid_v12.py "<rom_dir>" "<mame_executable>" "<mame_src>" build/grid-v12
```

The command verifies the program and banked-data images, makes an isolated MAME capture, regenerates the function map and lifted code, and builds the desktop host. Give each run a new work directory. The example puts the images in `build/grid-v12/images` and the lifted C files in `build/grid-v12/generated`. Use the latter for the Android build below.

Run a short headless check against the freshly built host before starting windowed play. The run should exit with status 0 and print a `ran 600 frames` summary.

```text
build/zeus2host_lifted.exe build/grid-v12/images --sound "<rom_dir>" --frames 600 --snap 0
```

On Linux use `./build-linux/zeus2host_lifted`. Keep generated source, game images, built programs, APKs and captures local.

### Playing

The lifted build plays The Grid v1.2 in a window with live sound. Our own Zeus 2 code runs the video chip, drawing and timing both (`--video mame` for MAME's, `--zeus-shadow` to check ours against it); MAME's ADSP-2100 core (BSD-3) runs the sound board's own program. Sound plays about 70 ms behind the game, through Windows' waveOut. On exit the log lists stalls, sound gaps (the queue ran dry) and the least, average and most delay.

`build/zeus2host_lifted.exe <image dir> --window --sound <rom dir> --nvram <folder> --out <folder> --snap 0`

**Linux:** the same build script makes `build-linux/zeus2host_lifted`, with a window, sound and gamepad through SDL2 (needs `libsdl2-dev` and `pkg-config`). Tested with SDL's stand-in video, sound and gamepad; not yet played by hand.

**Android** (phones and handhelds with a gamepad; no touch controls yet): the app is built on a PC from your own lifted code and reads your own ROM files on the device.

1. Build with `python -I tools/android/build_apk.py "<mame_src>" "<generated_dir>"`. The output is `build-android/thegrid.apk` for arm64. Install CMake, Ninja, JDK 17 or newer, and the Android SDK with an NDK, Build Tools and an Android platform. The repo supplies SDL2. The optional `--roms "<rom_dir>"` uses a completed desktop build to derive the app icon locally. Keep the APK on your own devices.
2. Install and start it once, so Android makes its folder: `adb install -r build-android/thegrid.apk`. It says which files are missing.
3. Copy the unzipped v1.2 ROM files (`thegrid-12.u10` to `.u13`, `the_grid.u2` to `.u4`, `the_grid.u18` to `.u23`) straight into `Android/data/com.killersheaven.thegrid/files/`, over USB or with `adb push`. Start it again.

The same folder holds `log.txt`, `save/` (settings, scores, PINs; saved when you leave the app) and, if you want them, `controls.txt` (`--controls` format) and `options.txt` (options from below, for example `--scale 2`). Removing the app deletes the folder. In-between pictures are on only for screens of 90 Hz or more. L2/R2 also work with a handheld's analog triggers turned off.

For a 60 Hz pacing experiment, pass `--test-60hz --no-tween` on desktop or put the two flags in `options.txt` on Android after rebuilding the APK. The host plays the original frames and live audio about 5% faster, so the game runs faster and audio pitch rises. Remove the flags to return to the default pacing.

On Android and Linux with SDL 2.0.18 or later, the **VSync** option syncs frame presentation to the display. **Frame pacing** separately chooses Original (about 57 frames per second) or Smooth (up to about 114 with in-between frames). VSync defaults to off and does not change game speed.

Use the same folder for `--nvram` and `--out` to keep settings, scores and PINs. The first start shows the self-test, then a link search that Start skips.

| Cabinet | Gamepad (XInput) | Keyboard and mouse |
|---|---|---|
| 49-way stick (move) | Left stick | W A S D, Shift for half speed |
| Trackball (aim) | Right stick | Mouse (click the window to capture it, Esc lets go) |
| Trigger | RT | Left button |
| Thumb (jump) | A, LB | Space, right button |
| Supermove | B, RB | E, middle button |
| Start | Start | Enter |
| Coin | tap Back | C |
| Keypad | hold Back: d-pad and A, X = `*`, Y = `#`, B closes | number keys, `-` = `*`, `=` = `#` |
| Test, service, volume | - | F2, F3, F4 / F5 |

- Up and down aim does nothing until free look is on, as on the cabinet: enter `373#` at the character select.
- `--controls <file>` changes keys, buttons, sensitivity, dead zone and `invert_y`; the format is described in `host/controls.cpp`.
- `--volume <0-100>`, `--fast <frames>` (skip through the boot), `--script <file>` (scripted input for tests).
- `--scale <1-8>`: finer 3D (text stays on the 512x400 grid). The window opens at the largest whole multiple of 512x400 that fits the screen (3x on a 2560x1600 laptop), in real pixels: pick that `--scale` to see it 1:1. Other sizes are smoothed, whole multiples are not. `--no-tween`: turn off the in-between pictures the window shows between the game's 57.1 frames a second (about 114 pictures a second with them).

## Tools

- `tools/bench/run_match.sh` and `compare.sh`: a scripted match run to check a change. `equal` mode saves pictures every 100 frames and the sound; `compare.sh` must find them byte for byte the same as before the change. `time` mode prints the game step and picture times per frame (`--time-from`). Paths come from `GRID_IMAGES`, `GRID_SOUND`, `GRID_NVRAM` and `GRID_SCRIPT`.
- `tools/build_images.py <set_dir> <out_dir> <prog_prefix>`: builds the 32-bit program and banked-data images the way MAME loads them. Write the output next to your ROMs, never in this repo.
- `tools/wide_strings.py <image> <2|4> [minlen]`: finds text stored one character per 16- or 32-bit word (The Grid's test menu uses 32-bit).
- `tools/mame/zeus2_capture.lua`: MAME autoboot script that logs every main-CPU write to the Zeus 2 registers (binary, 9 bytes a write), per-frame FIFO counts, a RAM dump and snapshots. Settings by environment variable (`ZCAP_OUT`, `ZCAP_DUMP_AT`, `ZCAP_SNAP`, `ZCAP_LOG`). Example: `mame thegrid -rompath <your roms> -video none -sound none -nothrottle -seconds_to_run 240 -autoboot_script tools/mame/zeus2_capture.lua`. Output is game-derived: keep it next to your ROMs.
- `tools/c3xdasm/`: MAME's TMS320C3x disassembler built standalone. Build: `g++ -O2 -std=c++17 -o c3xdasm.exe main.cpp tms320c3x_dasm.cpp`. Run: `c3xdasm.exe <image> <base_hex> <start_hex> <count>`.

## Credits

- `tools/c3xdasm/tms320c3x_dasm.cpp` and `.h` are from MAME (https://github.com/mamedev/mame), BSD-3-Clause, by Aaron Giles; see `tools/c3xdasm/LICENSE-MAME.txt`. Hardware research builds on MAME's Zeus, Zeus 2 and DCS drivers. See `THIRD-PARTY-NOTICES.md`.
- Our own code: killersheaven, with AI-assisted development by Claude (credited in the original private development history).

## Alpha 0.2 roadmap (planned, not included)

- Verified multi-ROM support for the known v1.2, v1.1 and v1.01 arcade revisions.
- Investigate localization or multilingual presentation without changing original game behavior or distributing original assets.
- Wireless/LAN multiplayer and real-device link testing; investigate the rumored eight-player mode and distinguish eight linked instances from eight simultaneous arena participants. No eight-player gameplay claim until tested.
