# Changelog

## v0.1.1-alpha (build R14r)

- Android: one app for ARM64 devices that makes the game on the device from your own v1.2 ZIP. No PC needed, and no game data in the app. Windows and Linux: setup kits that do the same on your PC.
- Much faster, most of all at 2x resolution and up. A frame can also be drawn while the game works on its next one.
- In-between pictures no longer overwrite video memory the game reads back later, which could garble pictures and explosions.
- When a busy scene makes the program drop its in-between pictures, frames are drawn beside the game too, and the in-betweens wait longer before they come back.
- Sound: slows down with the game when a device can't keep up, instead of running out; Volume goes up to 200, and new Android installs start at 150. The arcade game's own volume is raised once on the first start.
- Options: Game difficulty (1 to 5, the arcade game's own setting), Blood, Free Play, Solo clock, Codes (the game's own keypad codes, typed for you), Run at 60 Hz, the arcade board's start-up test, Reset game, and a DIP Switches page with the arcade test menu. What changes the game starts out as on the arcade machine, except that the board's start-up test is skipped.
- Lighting (Test), off to start with: the scene brightness and distance fade of the arcade video chip. Work in progress.
- The version is on the front menu, in Options, in the credits and in `log.txt`.

## Alpha 0.1 (v0.1.0-alpha)

- Source-based preview for the original arcade ROM revision v1.2; the build script validates the player's 13 ROM files and builds locally without running MAME.
- Native Zeus 2 renderer, DCS2 sound, controller/keyboard/mouse and touch layout support, front menu and options.
- The title screen credits Killers' Heaven for the recompilation and preserves the original creator and rights-holder credits.
- Known remaining texture/rendering issues; wider gameplay, compatibility and other features remain subject to verification. No claims beyond verified tests.
- Release source does not contain original game data or compiled game output.
