# The Grid | v0.1.1-alpha

A Killers' Heaven project: static recompilation of Midway Zeus 2 arcade games, starting with **The Grid** (© 2000 Midway Games Inc.), so they run natively on Windows, Linux and Android from your own ROM set.

RECOMPILED BY KILLERS' HEAVEN, 2026

Killers' Heaven is not affiliated with Midway, Warner Bros. or any rights holder. Game names are used only to identify the games this works with.

**Bring your own game files.** This repository holds only our code, tools and docs: no ROMs, no ROM-derived output.

- Release notes: `CHANGELOG.md`
- License: BSD-3-Clause (`LICENSE`), with third-party notices in `THIRD-PARTY-NOTICES.md`.

## Which download

An early alpha for the original **The Grid arcade v1.2 ROM revision**. None of the downloads holds the game: you supply your own ZIP.

- **Android (ARM64, Android 8 or newer):** install the APK, open it and choose your ZIP. The app makes the game on the device once; keep it open until it is done. Leave at least 1 GB free.
- **Windows and Linux (x64):** unpack the setup kit and run `Setup-Grid.bat` or `sh setup-grid.sh`. It builds the game from your ZIP with your own compiler; the kit's `README.md` says what to install.
- **This source:** see "Building it from your own ROMs".

### Required files

| Type | Files | Size per file |
|---|---|---|
| Main program | `thegrid-12.u10`, `thegrid-12.u11`, `thegrid-12.u12`, `thegrid-12.u13` | 1 MiB |
| Banked data | `the_grid.u18`, `the_grid.u19`, `the_grid.u20`, `the_grid.u21`, `the_grid.u22`, `the_grid.u23` | 4 MiB |
| Sound | `the_grid.u2`, `the_grid.u3`, `the_grid.u4` | 4 MiB |

The builder validates all 13 files by size and CRC. Supply your own v1.2 folder or ZIP. The native builder does not require a separate system BIOS or PIC dump; `pic16c57.u76` is part of the complete MAME reference set, not a required input to this build script. The build requires the [pinned MAME source](https://github.com/mamedev/mame/tree/a73f65ad9f576c5cf33709c2ce78edafa25f0491) for reference video and sound components, but does not launch the MAME emulator. No original game files or generated code are shipped.

## Known issues

- On a phone or handheld, big explosions at 3x can still slow the game down and make the sound uneven. 2x was clean on a Retroid Pocket Nova; use 2x or 1x if fights slow down. How this version's changes to sound and 3x do on a real device is not known yet.
- On Android, the title picture of the attract show had been seen garbled on one device. This version fixes a bug that could cause it; whether that was the cause is not confirmed.
- Some textures and effects are drawn incorrectly. **Lighting (Test)** is unfinished and off to start with.
- **Run at 60 Hz** (off to start with) gives even motion on a 60 Hz screen, but the game, its timers and its music run 5% fast.
- Linked cabinets, other ROM revisions and most later arenas are untested. The Linux version is tested with stand-in video, sound and gamepad, not yet played by hand.
- The game's own volume leaves the factory at 40 of 100, meant for a cabinet's amplifier, so the first start sets it to 90 once. After that it is yours to change under **Options > DIP Switches > Arcade Test Menu > Volume Adjustment**. **Options > Sound** mutes without changing **Volume**.

Please include the device, operating system, version and relevant `log.txt` lines in reports. Leave out game files and saves.

## Building it from your own ROMs

`python -I tools/build_grid.py <your v1.2 ROM folder or .zip>` checks the files, lifts the game's code and builds the program, (build time varies by machine). It ends with the file that starts the game.

It needs Python 3, g++ (Windows: MinGW-w64; Linux: also `libsdl2-dev` and `pkg-config`) and a few source files from MAME; if those aren't there, it prints the commands to get them. What it makes comes from your ROMs, so keep it to your own devices.

## Playing

The windowed build requests live sound after fast-forward. Our own Zeus 2 code runs the video chip, drawing and timing both (`--video mame` for MAME's, `--zeus-shadow` to check ours against it); MAME's ADSP-2100 core (BSD-3) runs the sound board's own program. The Windows waveOut backend targets a 70 ms queue. On exit the log lists stalls, sound gaps (the queue ran dry) and the least, average and most delay.

`build/zeus2host_lifted.exe <image dir> --window --sound <rom dir> --nvram <folder> --out <folder> --snap 0`

**Linux:** the same build script makes `build-linux/zeus2host_lifted`, with a window, sound and gamepad through SDL2 (needs `libsdl2-dev` and `pkg-config`). Tested with SDL's stand-in video, sound and gamepad; not yet played by hand.

**Android:** the release app keeps its `log.txt` and saves in its own storage; removing the app deletes them. `tools/android/build_apk.py` and `tools/build_grid.py --android` are an older way to build an app on a PC. That app has code made from your ROMs inside, so never share it. It has the same app id as the release app and can't be installed next to it.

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
- **Reset game** (Options) clears the arcade game's own save (scores, saved players, test menu settings) after a second question. **Reset all options** is separate.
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
