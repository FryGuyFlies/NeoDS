⚠️ Experimental Fork (exp/audio-sidecar): This branch explores an untested audio sidecar architecture for NeoDS. It diverges from the upstream project, is actively in flux, and may be reverted or deleted at any time. For the upstream version, check DS-Homebrew/NeoDS on GitHub.

NeoDS (Audio Sidecar Experiment)

A NeoGeo AES/MVS emulator for the Nintendo DS, originally created by Ben Ingram (v0.2.0) with subsequent updates by NightScript and wide NeoDSConvert compatibility across macOS, Linux, and MinGW. [1] (https://github.com/FryGuyFlies/NeoDS/tree/exp/audio-sidecar)

What Changed in This Branch

• Audio Sidecar Architecture: Moves or supplements audio handling using an experimental sidecar approach to reduce load on the DS ARM7/ARM9 cores.
• Cross-Platform Tooling: Includes updated build scripts (Makefile, deploy.sh) and NeoDSConvert support for modern desktop toolchains.
• Status: Untested prototype—expect audio glitches, timing drift, or crashes while this approach is evaluated. [1] (https://github.com/FryGuyFlies/NeoDS/tree/exp/audio-sidecar)

Emulation Status

Supported:
• Motorola 68000 CPU (Cyclone core) and Z80 CPU (DrZ80 core)
• NeoGeo encryption and protection schemes
• Sprite and tile graphics
• ADPCM and PSG audio (under active experimentation in this branch) [1] (https://github.com/FryGuyFlies/NeoDS/tree/exp/audio-sidecar)
Unsupported / Experimental:
• FM audio (historically omitted due to ARM7 memory and speed limits; being explored via sidecar work)
• Per-scanline raster effects
• Wi-Fi multiplayer [1] (https://github.com/FryGuyFlies/NeoDS/tree/exp/audio-sidecar)

Setup & Usage

1. Prepare Hardware: You need a Nintendo DS or DS Lite and a DLDI-compatible flashcard (an optional Slot-2 RAM expansion pack improves caching speed).
2. Convert ROMs: Place MAME-compatible game ZIPs alongside neogeo.zip (optionally including uni-bios.rom for Universe BIOS features) and run NeoDSConvert to generate .neo files.
3. Copy Files: Place DLDI-patched NeoDS.nds, your .neo ROMs, and any required audio sidecar files onto the root of your flashcard SD card.
4. Launch: Boot NeoDS.nds, pick a game with the D-pad, and press Start. [1] (https://github.com/FryGuyFlies/NeoDS/tree/exp/audio-sidecar)

Default Controls

• D-Pad: Directional movement
• A / B / X / Y: NeoGeo A / B / C / D
• L: Pause
• R / Select: Coin / Select
• Start: Start [1] (https://github.com/FryGuyFlies/NeoDS/tree/exp/audio-sidecar)

Touchscreen Menu

Use the stylus on the bottom screen to toggle Normal/Scaled video, underclock the CPU, turn the Screen Off, Load a new ROM, Save SRAM/settings, or remap Inputs. [1] (https://github.com/FryGuyFlies/NeoDS/tree/exp/audio-sidecar)

Technical Notes

Because NeoGeo games can approach 100 MB while the DS has only 4 MB of main RAM, NeoDS constantly streams graphics, code, and audio from the flashcard using a lookup-table-accelerated libfat build. Sprites render as 3D textured quads, while tile layers use DS 2D hardware. [1] (https://github.com/FryGuyFlies/NeoDS/tree/exp/audio-sidecar)

License & Credits

• License: GUI and NeoDSConvert source files are public domain (subject to MAME/zlib terms where applicable); the core emulator is free for non-commercial use.
• Credits: Ben Ingram, NightScript, FinalDave & notaz (Cyclone), Reesy (DrZ80), Wintermute (devkitPro), chishm (libfat), FluBBa, SombrAbsol (icon), and the MAME/NeoGeo dev communities. [1] (https://github.com/FryGuyFlies/NeoDS/tree/exp/audio-sidecar)
