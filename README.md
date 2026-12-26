# The Grid | v0.1.1-alpha-R14q candidate (HOLD)

A Killers' Heaven project: static recompilation of Midway Zeus 2 arcade games, starting with **The Grid** (© 2000 Midway Games Inc.), so they run natively on PC from your own ROM set.

Killers' Heaven is not affiliated with Midway, Warner Bros. or any rights holder. Game names are used only to identify the games this works with.

**Bring your own game files.** This repository holds only our code, tools and docs: no ROMs, no ROM-derived output.

- Release notes: `CHANGELOG.md`
- License: BSD-3-Clause (`LICENSE`), with third-party notices in `THIRD-PARTY-NOTICES.md`.

## Development preview

Port version **v0.1.1-alpha-R14q** supports the original **The Grid arcade v1.2 ROM revision**. Some textures and visual effects remain imperfect; this is an early alpha, with broader compatibility and other improvements planned. Current source includes the front menu, touch layout editor and earned Killers' Heaven title credit; original rights-holder credits are preserved.

### Required files

| Type | Files | Size per file |
|---|---|---|
| Main program | `thegrid-12.u10`, `thegrid-12.u11`, `thegrid-12.u12`, `thegrid-12.u13` | 1 MiB |
| Banked data | `the_grid.u18`, `the_grid.u19`, `the_grid.u20`, `the_grid.u21`, `the_grid.u22`, `the_grid.u23` | 4 MiB |
| Sound | `the_grid.u2`, `the_grid.u3`, `the_grid.u4` | 4 MiB |

The builder validates all 13 files by size and CRC. Supply your own v1.2 folder or ZIP. The native builder does not require a separate system BIOS or PIC dump; `pic16c57.u76` is part of the complete MAME reference set, not a required input to this build script. The build requires the [pinned MAME source](https://github.com/mamedev/mame/tree/a73f65ad9f576c5cf33709c2ce78edafa25f0491) for reference video and sound components, but does not launch the MAME emulator. No original game files or generated code are shipped.

## Known issues

R14k recorded full speed at 2x on a NOVA in one nine-minute test; R14l adds an optional arcade ROM check and new-install volume 150. On the NOVA, R14l's sound and skipped ROM check are good, 2x is clean and 3x slows down on explosions. R14n adds Reset game; R14o draws beside the game to help 3x and adds **Options > Run at 60 Hz** (off by default: even motion on a 60 Hz screen, but the game, timers and music run 5% fast). Neither has been played on a device yet; use 1x if busy fights slow down. Sound and lighting remain device/test-specific. The game's own volume leaves the factory at 40 of 100, meant for a cabinet's amplifier, so the first start sets it to 90 once; after that it is yours to change under **Options > DIP Switches > Arcade Test Menu > Volume Adjustment**. Use **Options > Sound** to mute or restore playback without changing **Volume**. Sound defaults to on. The switch remembers your choice across sessions. Some textures and effects also render incorrectly. Please include the device, operating system, build revision and relevant log lines in reports. Leave out game files and saves.

## Building it from your own ROMs

`python -I tools/build_grid.py <your v1.2 ROM folder or .zip>` checks the files, lifts the game's code and builds the program, (build time varies by machine). It ends with the file that starts the game. `--android` builds the app too.

It needs Python 3, g++ (Windows: MinGW-w64; Linux: also `libsdl2-dev` and `pkg-config`) and a few source files from MAME; if those aren't there, it prints the commands to get them. What it makes comes from your ROMs, so keep it to your own devices.

## Playing (development build)

The windowed build requests live sound after fast-forward. Our own Zeus 2 code runs the video chip, drawing and timing both (`--video mame` for MAME's, `--zeus-shadow` to check ours against it); MAME's ADSP-2100 core (BSD-3) runs the sound board's own program. The Windows waveOut backend targets a 70 ms queue. On exit the log lists stalls, sound gaps (the queue ran dry) and the least, average and most delay.

`build/zeus2host_lifted.exe <image dir> --window --sound <rom dir> --nvram <folder> --out <folder> --snap 0`

**Linux:** the same build script makes `build-linux/zeus2host_lifted`, with a window, sound and gamepad through SDL2 (needs `libsdl2-dev` and `pkg-config`). Tested with SDL's stand-in video, sound and gamepad; not yet played by hand.

**Android private legacy developer build only** (do not distribute this APK): the old PC-built app contains lifted code from your ROMs. The separate one-click R14q candidate instead verifies and prepares the player-owned ZIP on the device; never distribute the old derived-code APK.

1. Build: `python -I tools/build_grid.py <roms> --android`, or only the app: `python -I tools/android/build_apk.py <mame_src> <generated_dir> --roms <rom_dir>` makes `build-android/thegrid.apk`. `--roms` (your unzipped v1.2 files, with the PC build made first) gives the app the game's logo as its icon; the pictures stay in `build-android/`. It needs CMake, Ninja, a JDK 17 and the Android SDK with an NDK; SDL2 is in `third_party/`. The app holds code made from your ROMs: keep it to your own devices.
2. Install and start it once, so Android makes its folder: `adb install -r build-android/thegrid.apk`. It says which files are missing.
3. Copy the unzipped v1.2 ROM files (`thegrid-12.u10` to `.u13`, `the_grid.u2` to `.u4`, `the_grid.u18` to `.u23`) straight into `Android/data/com.killersheaven.thegrid/files/`, over USB or with `adb push`. Start it again.

The same folder holds `log.txt`, `save/` (settings, scores, PINs; saved when you leave the app) and, if you want them, `controls.txt` (`--controls` format) and `options.txt` (options from below, for example `--scale 2`). Removing the app deletes the folder. In-between pictures are on only for screens of 90 Hz or more. L2/R2 also work with a handheld's analog triggers turned off.

**Front menu:** after the splash the program opens on Start Game, Options, Controls, Credits and Quit. Keyboard, mouse, gamepad and touch (Android) all work. Esc, F1 or Start + Back opens the options over the game. `--no-menu` goes straight to the game, and so does any run with `--frames`.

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

- On a touch screen, Options > Touch layout moves and resizes the on-screen buttons (0.6 to 2 times) and sets how clear they are. Drag a button to move it, tap it to resize it. The move stick can go on the right side; the left side aims then.
- **The match clock is fast on purpose.** In single-player, 2:00 on the clock lasts about 73 real seconds, as on the arcade machine. For more time, set Options > Solo clock to Slower (about 97 seconds) or Real seconds (about 120). It is off to start with, and then the clock is exactly the arcade's. The operator menu's "Multi Player Game Timer Speed" doesn't change solo matches: it is only for linked cabinets.
- **Game difficulty** (Options, 1 to 5, 3 to start with) is the arcade game's own setting. It changes how many knockouts win a level.
- **Codes** (Options > Codes) types the game's own keypad codes for you at the fighter select. Pick your fighter once they are in, about three seconds for five codes. Codes that changed nothing in our solo test (arenas, weapons, handicaps) aren't on the list; you can still type them yourself.
- Up and down aim does nothing until free look is on, as on the cabinet: enter `373#` at the character select.
- `--controls <file>` changes keys, buttons, sensitivity, dead zone and `invert_y`; the format is described in `host/controls.cpp`.
- `--volume <0-200>`, `--fast <frames>` (skip through the boot), `--script <file>` (scripted input for tests).
- `--scale <1-8>`: finer 3D (text stays on the 512x400 grid). The window opens at the largest whole multiple of 512x400 that fits the screen (3x on a 2560x1600 laptop), in real pixels: pick that `--scale` to see it 1:1. Other sizes are smoothed, whole multiples are not. `--no-tween`: turn off the in-between pictures the window shows between the game's 57.1 frames a second (about 114 pictures a second with them).

## Tools

- `tools/bench/run_match.sh` and `compare.sh`: a scripted match run to check a change. `equal` mode saves pictures every 100 frames and the sound; `compare.sh` must find them byte for byte the same as before the change. `time` mode prints the game step and picture times per frame (`--time-from`). Paths come from `GRID_IMAGES`, `GRID_SOUND`, `GRID_NVRAM` and `GRID_SCRIPT`.
- `tools/build_images.py <set_dir> <out_dir> <prog_prefix>`: builds the 32-bit program and banked-data images the way MAME loads them. Write the output next to your ROMs, never in this repo.
- `tools/wide_strings.py <image> <2|4> [minlen]`: finds text stored one character per 16- or 32-bit word (The Grid's test menu uses 32-bit).
- `tools/mame/zeus2_capture.lua`: MAME autoboot script that logs every main-CPU write to the Zeus 2 registers (binary, 9 bytes a write), per-frame FIFO counts, a RAM dump and snapshots. Settings by environment variable (`ZCAP_OUT`, `ZCAP_DUMP_AT`, `ZCAP_SNAP`, `ZCAP_LOG`). Example: `mame thegrid -rompath <your roms> -video none -sound none -nothrottle -seconds_to_run 240 -autoboot_script tools/mame/zeus2_capture.lua`. Output is game-derived: keep it next to your ROMs.
- `tools/c3xdasm/`: MAME's TMS320C3x disassembler built standalone. Build: `g++ -O2 -std=c++17 -o c3xdasm.exe main.cpp tms320c3x_dasm.cpp`. Run: `c3xdasm.exe <image> <base_hex> <start_hex> <count>`.

## Credits

- `tools/c3xdasm/tms320c3x_dasm.cpp` and `.h` are from MAME (https://github.com/mamedev/mame), BSD-3-Clause, by Aaron Giles; see `tools/c3xdasm/LICENSE-MAME.txt`. Hardware research builds on MAME's Zeus, Zeus 2 and DCS drivers.
- The menu's letters are DejaVu Sans; see `tools/menu/LICENSE-DejaVu.txt`.
- Original project code: Killers' Heaven and contributors.
