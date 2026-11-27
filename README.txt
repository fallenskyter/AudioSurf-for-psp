AudioRush PSP v0.3 — source prototype
======================================

What is included
----------------
* PSP homebrew C project for PSPSDK.
* MP3 library scanner: ms0:/MUSIC/*.mp3 (up to 128 files).
* Song browser; selecting a track starts MP3 decoding/playback.
* GU-rendered neon perspective road, 3 lanes, moving grid, player craft.
* Blocks spawn over time; decoded MP3 RMS energy influences speed and spawn rate.
* Collectible blocks increase score/combo; hazards subtract points and reset combo.
* Difficulty: Easy / Normal / Hard.
* Pause with START, return to menu with O.

Build
-----
Install PSPSDK and run:

    make

This should produce EBOOT.PBP if the installed PSPSDK provides the listed
headers, libraries and MP3 sample API.

Install
-------
Copy EBOOT.PBP to:

    ms0:/PSP/GAME/AudioRush/EBOOT.PBP

Copy MP3 files to:

    ms0:/MUSIC/

Controls
--------
Menu:
  Up/Down       Navigate
  Left/Right    Change difficulty when highlighted
  X             Confirm

Gameplay:
  Left/Right or analog stick   Change lane
  Down                         Return toward center lane
  START                        Pause/resume
  O                            Return to main menu

Known prototype limitations
---------------------------
* The road is rendered as a 2D perspective effect through PSP GU, not a full
  polygonal 3D world.
* Block patterns are procedurally spawned and modulated by MP3 RMS loudness.
  Full FFT beat/onset analysis and song-structure mapping are not implemented.
* High scores are session-only; no persistent save-data file yet.
* MP3 filenames are displayed; ID3 metadata and album art are not parsed.
* Hardware/emulator compilation and playback must be tested with the target
  PSPSDK version. PSP SDK revisions can differ in MP3 API declarations.
* This project uses original code/assets and is not an Audiosurf code/resource
  copy.

Important
---------
This is a substantial playable prototype, not a finished commercial-quality
Audiosurf clone. Please compile and test on PPSSPP first, then on hardware.
