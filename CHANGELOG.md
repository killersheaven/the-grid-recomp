# Changelog

## v0.1.1-alpha-R14p (private release candidate)
- With in-between frames on, a scene that leaves no time for them now gets the same faster drawing as with them off. Before, it fell back to the slow way, which slowed the game at 3x. They are also tried again less often when they keep not fitting.
- Fixed garbled pictures, such as the title screen in the attract mode now and then. The in-between frames were drawn over video memory where the game keeps pictures and textures for later. They have memory of their own now.
- Android: an update keeps the finished setup from R14l to R14o, so it doesn't ask for the ZIP again.

## v0.1.1-alpha-R14o (private test build)
- With original frame pacing, a frame is drawn while the game works on its next one, instead of the game waiting for the picture. A frame now takes about as long as the slower of the two. Pictures are the same, pixel for pixel; they reach the screen up to a frame later when drawing is the slow part.
- Options has **Run at 60 Hz**, off to start with. On: one game frame for each refresh of a 60 Hz screen, so motion is even, but the game, its timers and its music run 5% fast (music is also slightly higher). Off: the cabinet's own 57.1 frames a second.

## v0.1.1-alpha-R14n (private test build)
- Options has **Reset game**: after a second question it clears the arcade game's save (high scores, saved players, the arcade test menu's settings) and starts the game over as new. Options, controls, Free Play and Blood stay.
- The version is on the front menu, at the top right of every options page and in the credits. "Reset everything" is now called "Reset all options", which is what it does.

## v0.1.1-alpha-R14m (private release candidate)
- Preserve R14l runtime, label the title/menu R14m; desktop packages prepare from a player-owned ZIP, Android release review uses a separate ROM-free one-click setup. Candidate only; no publication or device validation implied.

## Alpha 0.1 (v0.1.0-alpha)

- Source-based preview for the original arcade ROM revision v1.2; the build script validates the player's 13 ROM files and builds locally without running MAME.
- Native Zeus 2 renderer, DCS2 sound, controller/keyboard/mouse and touch layout support, front menu and options.
- The title screen credits Killers' Heaven for the recompilation and preserves the original creator and rights-holder credits.
- Known remaining texture/rendering issues; wider gameplay, compatibility and other features remain subject to verification. No claims beyond verified tests.
- Release source does not contain original game data or compiled game output.
