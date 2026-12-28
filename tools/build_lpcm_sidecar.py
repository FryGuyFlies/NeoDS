#!/usr/bin/env python3
"""
tools/build_lpcm_sidecar.py
Packages WAV/FLAC/OGG/MP3 soundtrack files into an NPCM v1 (.pcm) sidecar for NeoDS.
Requires ffmpeg on macOS (brew install ffmpeg).
"""

import argparse
import json
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path
from typing import Dict, Optional, Tuple

NPCM_MAGIC = b"NPCM"
NPCM_VERSION = 1
NPCM_TRACK_COUNT = 256
NPCM_ONE_SHOT = 0xFFFFFFFF
AUDIO_EXTS = {".wav", ".flac", ".ogg", ".opus", ".mp3", ".m4a", ".aiff", ".aif"}

# Matches leading command ID like "0x21_stage1.wav", "21_stage1.wav", "0X0A-title.flac"
CMD_PREFIX_RE = re.compile(r"^(0[xX][0-9a-fA-F]{1,2}|[0-9]{1,3})(?:[_\-\s]|$)")
LOOP_SAMPLES_RE = re.compile(r"_loop(\d+)s\b", re.IGNORECASE)
LOOP_MS_RE = re.compile(r"_loop(\d+)ms\b", re.IGNORECASE)
ONESHOT_RE = re.compile(r"_oneshot\b", re.IGNORECASE)


def parse_command_id(stem: str) -> Optional[int]:
    m = CMD_PREFIX_RE.match(stem)
    if not m:
        return None
    token = m.group(1)
    cmd = int(token, 16) if token.lower().startswith("0x") else int(token, 10)
    if 0 <= cmd < NPCM_TRACK_COUNT:
        return cmd
    return None


def parse_loop_from_name(
    stem: str, sample_rate: int, bytes_per_sample: int, oneshot_default: bool
) -> int:
    if ONESHOT_RE.search(stem):
        return NPCM_ONE_SHOT
    m_samples = LOOP_SAMPLES_RE.search(stem)
    if m_samples:
        return int(m_samples.group(1)) * bytes_per_sample
    m_ms = LOOP_MS_RE.search(stem)
    if m_ms:
        samples = int((int(m_ms.group(1)) * sample_rate) // 1000)
        return samples * bytes_per_sample
    return NPCM_ONE_SHOT if oneshot_default else 0


def parse_loop_config(
    config_path: Optional[Path], sample_rate: int, bytes_per_sample: int
) -> Dict[int, int]:
    if not config_path:
        return {}
    raw = json.loads(config_path.read_text(encoding="utf-8"))
    result: Dict[int, int] = {}
    for k, v in raw.items():
        cmd = int(k, 16) if str(k).lower().startswith("0x") else int(k)
        if not (0 <= cmd < NPCM_TRACK_COUNT):
            raise ValueError(f"Invalid command ID in loop config: {k}")
        if v is None or v == -1 or str(v).lower() == "oneshot":
            result[cmd] = NPCM_ONE_SHOT
        elif isinstance(v, dict):
            if "samples" in v:
                result[cmd] = int(v["samples"]) * bytes_per_sample
            elif "seconds" in v:
                result[cmd] = int(float(v["seconds"]) * sample_rate) * bytes_per_sample
            elif "ms" in v:
                result[cmd] = int((float(v["ms"]) * sample_rate) // 1000.0) * bytes_per_sample
            elif "bytes" in v:
                result[cmd] = (int(v["bytes"]) // bytes_per_sample) * bytes_per_sample
            else:
                raise ValueError(f"Unsupported loop dict for track {k}: {v}")
        else:
            result[cmd] = int(v) * bytes_per_sample
    return result


def transcode_to_pcm(
    src: Path, sample_rate: int, bit_depth: int, gain_db: float
) -> bytes:
    fmt = "s8" if bit_depth == 8 else "s16le"
    codec = "pcm_s8" if bit_depth == 8 else "pcm_s16le"
    cmd = [
        "ffmpeg",
        "-v", "error",
        "-i", str(src),
        "-ac", "1",
        "-ar", str(sample_rate),
    ]
    if abs(gain_db) > 1e-6:
        cmd.extend(["-af", f"volume={gain_db}dB"])
    cmd.extend(["-f", fmt, "-acodec", codec, "pipe:1"])

    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    if proc.returncode != 0:
        err = proc.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"ffmpeg failed for {src.name}: {err}")
    return proc.stdout


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Build an NPCM v1 (.pcm) LPCM sidecar for NeoDS."
    )
    parser.add_argument("input_dir", type=Path, help="Folder of 0xXX_*.wav/flac/ogg tracks")
    parser.add_argument("-o", "--output", type=Path, required=True, help="Output .pcm file path")
    parser.add_argument("--rate", type=int, default=22050, help="Sample rate Hz (8000..48000, default: 22050)")
    parser.add_argument("--bits", type=int, choices=[8, 16], default=8, help="Bit depth (8 or 16)")
    parser.add_argument("--gain", type=float, default=0.0, help="Optional ffmpeg volume gain in dB")
    parser.add_argument("--loop-config", type=Path, default=None, help="Optional JSON loop table")
    parser.add_argument(
        "--oneshot-default",
        action="store_true",
        help="Default tracks without loop tags to one-shot (0xFFFFFFFF) instead of loop=0",
    )
    args = parser.parse_args()

    if not (8000 <= args.rate <= 48000):
        print("Error: --rate must be between 8000 and 48000 Hz (checked by NeoAudioStream).", file=sys.stderr)
        return 1

    if not shutil.which("ffmpeg"):
        print("Error: ffmpeg not found in PATH. Install via: brew install ffmpeg", file=sys.stderr)
        return 1

    if not args.input_dir.is_dir():
        print(f"Error: input directory does not exist: {args.input_dir}", file=sys.stderr)
        return 1

    bytes_per_sample = args.bits // 8
    loop_overrides = parse_loop_config(args.loop_config, args.rate, bytes_per_sample)

    track_files: Dict[int, Path] = {}
    for p in sorted(args.input_dir.iterdir()):
        if not p.is_file() or p.suffix.lower() not in AUDIO_EXTS:
            continue
        cmd = parse_command_id(p.stem)
        if cmd is None:
            print(f"Skipping (no 0xXX command prefix): {p.name}")
            continue
        if cmd in track_files:
            print(f"Error: duplicate command 0x{cmd:02X}: {track_files[cmd].name} and {p.name}", file=sys.stderr)
            return 1
        track_files[cmd] = p

    if not track_files:
        print("Error: no valid 0xXX_* audio files found.", file=sys.stderr)
        return 1

    header_size = 16
    table_size = NPCM_TRACK_COUNT * 12
    cur_offset = header_size + table_size  # 3088 (matches dataMin in lpcmStartTrack)

    table_entries: list[Tuple[int, int, int]] = [(0, 0, NPCM_ONE_SHOT)] * NPCM_TRACK_COUNT
    payload_chunks: list[bytes] = []

    print(f"Building {args.output} ({args.rate} Hz, {args.bits}-bit signed mono)...")
    for cmd in sorted(track_files.keys()):
        src = track_files[cmd]
        pcm = transcode_to_pcm(src, args.rate, args.bits, args.gain)
        byte_len = len(pcm)
        if byte_len == 0:
            print(f"Warning: {src.name} produced 0 PCM bytes; skipping 0x{cmd:02X}")
            continue

        if cmd in loop_overrides:
            loop_off = loop_overrides[cmd]
        else:
            loop_off = parse_loop_from_name(src.stem, args.rate, bytes_per_sample, args.oneshot_default)

        if loop_off != NPCM_ONE_SHOT:
            loop_off = (loop_off // bytes_per_sample) * bytes_per_sample
            if loop_off >= byte_len:
                print(f"Warning: loop offset ({loop_off}) >= length ({byte_len}) for 0x{cmd:02X}; clamping to 0")
                loop_off = 0

        table_entries[cmd] = (cur_offset, byte_len, loop_off)
        payload_chunks.append(pcm)

        pad = (-byte_len) & 3
        if pad:
            payload_chunks.append(b"\x00" * pad)

        cur_offset += byte_len + pad
        dur_s = byte_len / (args.rate * bytes_per_sample)
        loop_str = "one-shot" if loop_off == NPCM_ONE_SHOT else f"loop@{loop_off}B"
        print(f"  0x{cmd:02X}  {src.name:<32}  {byte_len:>9} B ({dur_s:5.1f}s)  [{loop_str}]")

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("wb") as f:
        f.write(struct.pack("<4sHHBBHI", NPCM_MAGIC, NPCM_VERSION, args.rate, args.bits, 1, NPCM_TRACK_COUNT, 0))
        for data_off, byte_len, loop_off in table_entries:
            f.write(struct.pack("<III", data_off, byte_len, loop_off))
        for chunk in payload_chunks:
            f.write(chunk)

    print(f"Done: {args.output} ({cur_offset / (1024 * 1024):.2f} MiB total)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
