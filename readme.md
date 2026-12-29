⚠️ Experimental Fork (exp/audio-sidecar): This branch explores an untested NPCM v1 LPCM audio sidecar architecture for NeoDS. It diverges from upstream, is actively in flux, and may be reverted or deleted entirely. For the upstream version, see DS-Homebrew/NeoDS on GitHub.

NeoDS (NPCM LPCM Audio Sidecar Experiment)

A NeoGeo AES/MVS emulator for the Nintendo DS, originally created by Ben Ingram (v0.2.0) with subsequent updates by NightScript and wide NeoDSConvert compatibility across macOS, Linux, and MinGW.

What Changed in This Branch

• NPCM v1 LPCM Music Sidecar: Intercepts Z80 sound commands on ARM7 and streams pre-rendered mono PCM tracks (8-bit or 16-bit, 8,000–48,000 Hz) from a <romname>.pcm sidecar file over ARM7 hardware channel 6 (SCHANNEL(6)) using a 16 KB uncached double-buffered ring buffer (LPCM_RING_SIZE).
• ADPCM-B Suppression & 320 KB Sprite Cache2 Reclaim: When an .pcm sidecar is active, ADPCM-B streaming is bypassed (leaving all 6 ADPCM-A SFX channels active) and the ADPCM cache shrinks from 96 entries (384 KB) to 16 entries (64 KB), reclaiming 320 KB of main RAM for Sprite Cache2 on 4 MB systems.
• Runtime Hardware Profile Gating: Automatically restricts sidecar activation to standard 4 MB DS/DS Lite hardware (NEO_HW_DSLITE_4MB—no DSi mode and no Slot-2 RAM expansion), preserving native ADPCM-B behavior on DSi and Slot-2 setups until tested.
• Sidecar Packaging Tool (tools/build_lpcm_sidecar.py): Added a Python CLI utility (using ffmpeg) to pack 0xXX_*.wav/flac/ogg/mp3/m4a/aiff tracks into NPCM v1 .pcm containers with per-track loop points or one-shot flags.
• Status: Untested prototype—expect potential audio timing drift, SD streaming stalls, or crashes while evaluated on hardware.

Emulation Status

Supported:
• Motorola 68000 CPU (Cyclone core) and Z80 CPU (DrZ80 core)
• NeoGeo encryption and protection schemes
• Sprite and tile graphics
• ADPCM-A SFX, PSG audio, and experimental .pcm LPCM BGM sidecar playback
Unsupported / Experimental:
• FM audio (historically omitted due to ARM7 memory and speed limits; replaceable via .pcm soundtrack sidecars)
• Per-scanline raster effects
• Wi-Fi multiplayer

Setup & Usage

1. Prepare Hardware: You need a Nintendo DS or DS Lite and a DLDI-compatible flashcard. (Note: On this branch, the LPCM sidecar only activates when running on standard 4 MB DS/DS Lite hardware without Slot-2 RAM expansion.)
2. Convert ROMs: Place MAME-compatible game ZIPs alongside neogeo.zip (optionally including uni-bios.rom) and run NeoDSConvert to generate .neo files.
3. Build an LPCM Sidecar (Optional):
Name your soundtrack files with their hex or decimal Z80 command prefix (e.g., 0x21_stage1.wav, 0x22_boss_loop1500ms.flac, 0x25_jingle_oneshot.ogg) and run tools/build_lpcm_sidecar.py (requires ffmpeg):bash
python3 tools/build_lpcm_sidecar.py ./tracks_dir -o blazstar.pcm --rate 22050 --bits 8
Use code with caution.
Optional flags include --bits 16, --gain <dB>, --loop-config <loops.json>, and --oneshot-default.
4. Copy Files: Place DLDI-patched NeoDS.nds on your SD card, and put <gamename>.pcm in /roms/ (or in the same folder as <gamename>.neo, or on the SD root /).
5. Launch: Boot NeoDS.nds, select a game with the D-pad, and press Start.

Default Controls

• D-Pad: Directional movement
• A / B / X / Y: NeoGeo A / B / C / D
• L: Pause
• R / Select: Coin / Select
• Start: Start

Touchscreen Menu

Use the stylus on the bottom screen to toggle Normal/Scaled video, underclock the CPU, turn the Screen Off, Load a new ROM, Save SRAM/settings, or remap Inputs.

Technical Notes

• NPCM v1 Container Format: 16-byte header ("NPCM", version 1, sample rate, bit depth, mono channel count, 256-entry table count) followed by 256 × 12-byte track entries (dataOffset, byteLength, loopOffset where 0xFFFFFFFF denotes one-shot) and 4-byte-aligned PCM payloads.
• SD Contention Guard: ARM9 refills inactive 8 KB ring halves during frames with zero SD cache misses (sdMissCount == 0), forcing a refill after 12 consecutive busy frames (LPCM_MAX_REFILL_STALL_FRAMES) so heavy sprite/tile streaming does not stall BGM into a stale loop.
• Core Rendering: Sprites render as 3D textured quads while fixed/tile layers use DS 2D hardware.

License & Credits

• License: GUI, tools/build_lpcm_sidecar.py, and NeoDSConvert source files are public domain (subject to MAME/zlib terms where applicable); the core emulator is free for non-commercial use.
• Credits: Ben Ingram, NightScript, FinalDave & notaz (Cyclone), Reesy (DrZ80), Wintermute (devkitPro), chishm (libfat), FluBBa, SombrAbsol (icon), and the MAME/NeoGeo dev communities.
