#!/usr/bin/env python3
"""Generate and render the 'Amanhecer no Pampa' artistic validation sample under var/tests/pampa/."""
from __future__ import annotations

import json
import math
import os
import random
import resource
import struct
import subprocess
import sys
import time
import wave
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "packages/media/python"))
import sister_media  # noqa: E402

ANIM_BIN = Path(os.environ.get("SISTER_ANIMATION_BIN", str(ROOT / "apps/audio/build/sister_animation")))
OUT_DIR = ROOT / "var/tests/pampa"


def encode_rgba_png(width: int, height: int, rgba: bytes | bytearray) -> bytes:
    def chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    stride = width * 4
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        raw.extend(rgba[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b"")


def lerp(a: float, b: float, t: float) -> float:
    return a + (b - a) * t


def make_sky_rgba(w: int, h: int) -> bytearray:
    buf = bytearray(w * h * 4)
    sun_x, sun_y = w * 0.62, h * 0.56
    for y in range(h):
        ny = y / max(1, h - 1)
        if ny < 0.45:
            t = ny / 0.45
            br = lerp(22, 165, t)
            bg = lerp(38, 96, t)
            bb = lerp(84, 98, t)
        else:
            t = (ny - 0.45) / 0.55
            br = lerp(165, 246, t)
            bg = lerp(96, 198, t)
            bb = lerp(98, 114, t)
        for x in range(w):
            dx = (x - sun_x) / w
            dy = (y - sun_y) / h
            dist = math.hypot(dx * (w / h), dy)
            glow = math.exp(-dist * 7.5) * 90.0 + math.exp(-dist * 26.0) * 140.0
            r = min(255, max(0, int(br + glow)))
            g = min(255, max(0, int(bg + glow * 0.85)))
            b = min(255, max(0, int(bb + glow * 0.55)))
            idx = (y * w + x) * 4
            buf[idx : idx + 4] = bytes((r, g, b, 255))
    return buf


def make_clouds_rgba(w: int, h: int) -> bytearray:
    buf = bytearray(w * h * 4)
    puffs = [
        (0.22, 0.24, 0.19, 0.045, 165),
        (0.32, 0.22, 0.15, 0.040, 145),
        (0.56, 0.30, 0.24, 0.050, 175),
        (0.68, 0.28, 0.18, 0.040, 155),
        (0.84, 0.20, 0.16, 0.036, 130),
        (0.14, 0.38, 0.15, 0.032, 120),
    ]
    for y in range(int(h * 0.55)):
        ny = y / h
        for x in range(w):
            nx = x / w
            a_acc = 0.0
            for cx, cy, rx, ry, max_a in puffs:
                d2 = ((nx - cx) / rx) ** 2 + ((ny - cy) / ry) ** 2
                if d2 < 2.5:
                    wiggle = 0.85 + 0.15 * math.sin(nx * 28.0 + ny * 17.0)
                    a_acc += max_a * math.exp(-d2 * 1.45) * wiggle
            alpha = min(210, int(a_acc))
            if alpha > 0:
                warmth = max(0.0, 1.0 - ny * 1.6)
                r = int(lerp(252, 244, warmth))
                g = int(lerp(222, 198, warmth))
                b = int(lerp(186, 172, warmth))
                idx = (y * w + x) * 4
                buf[idx : idx + 4] = bytes((r, g, b, alpha))
    return buf


def make_field_rgba(w: int, h: int) -> bytearray:
    buf = bytearray(w * h * 4)
    for x in range(w):
        nx = x / w
        far_ridge_y = int(h * (0.56 + 0.035 * math.sin(nx * 4.7 + 0.6) + 0.015 * math.cos(nx * 11.0)))
        mid_ridge_y = int(h * (0.64 + 0.03 * math.sin(nx * 5.8 + 2.1) + 0.012 * math.sin(nx * 15.0)))
        for y in range(far_ridge_y, h):
            idx = (y * w + x) * 4
            if y < mid_ridge_y:
                t = (y - far_ridge_y) / max(1, mid_ridge_y - far_ridge_y)
                r = int(lerp(72, 62, t))
                g = int(lerp(94, 102, t))
                b = int(lerp(88, 66, t))
                buf[idx : idx + 4] = bytes((r, g, b, 235))
            else:
                t = (y - mid_ridge_y) / max(1, h - mid_ridge_y)
                sheen = 12.0 * math.sin(nx * 42.0 + t * 18.0)
                r = min(255, max(0, int(lerp(84, 54, t) + sheen)))
                g = min(255, max(0, int(lerp(122, 92, t) + sheen * 0.8)))
                b = min(255, max(0, int(lerp(52, 34, t))))
                buf[idx : idx + 4] = bytes((r, g, b, 255))
    return buf


def make_foreground_rgba(w: int, h: int) -> bytearray:
    buf = bytearray(w * h * 4)
    rng = random.Random(20261217)
    # Dense bottom silhouette edge + individual swaying Pampa grass tufts
    for x in range(w):
        base_y = int(h * (0.88 + 0.025 * math.sin(x * 0.018)))
        for y in range(base_y, h):
            idx = (y * w + x) * 4
            buf[idx : idx + 4] = bytes((24, 38, 18, 255))

    for _ in range(260):
        bx = rng.uniform(0, w - 1)
        by = h * rng.uniform(0.89, 0.99)
        blade_h = rng.uniform(h * 0.14, h * 0.28)
        lean = rng.uniform(-34.0, 38.0)
        thickness = rng.uniform(2.2, 4.8)
        steps = int(blade_h)
        for s in range(steps):
            t = s / max(1, steps - 1)
            px = bx + lean * (t * t)
            py = by - s
            if py < 0 or py >= h:
                continue
            rad = thickness * (1.0 - 0.78 * t)
            r = int(lerp(26, 78, t))
            g = int(lerp(42, 96, t))
            b = int(lerp(18, 36, t))
            for ox in range(-int(math.ceil(rad)), int(math.ceil(rad)) + 1):
                ix = int(round(px + ox))
                iy = int(round(py))
                if 0 <= ix < w and 0 <= iy < h:
                    dist = abs(ox) / max(0.5, rad)
                    if dist <= 1.0:
                        alpha = int(255 * (1.0 - dist * 0.45))
                        idx = (iy * w + ix) * 4
                        if alpha > buf[idx + 3]:
                            buf[idx : idx + 4] = bytes((r, g, b, alpha))
    return buf


def make_ambience_wav(dest: Path, duration_s: float = 12.0) -> None:
    sr = 44100
    n = int(sr * duration_s)
    rng = random.Random(42)
    low_l = 0.0
    low_r = 0.0
    frames = bytearray()
    for i in range(n):
        t = i / sr
        swell = 0.35 + 0.25 * math.sin(2.0 * math.pi * 0.16 * t)
        white_l = rng.uniform(-1.0, 1.0)
        white_r = rng.uniform(-1.0, 1.0)
        low_l = 0.96 * low_l + 0.04 * white_l
        low_r = 0.96 * low_r + 0.04 * white_r
        pad = 0.12 * math.sin(2.0 * math.pi * 196.0 * t) + 0.08 * math.sin(2.0 * math.pi * 293.66 * t)
        fade = min(1.0, t / 1.2, (duration_s - t) / 1.2)
        sl = int(max(-32767, min(32767, (low_l * swell * 0.9 + pad) * fade * 9000)))
        sr_v = int(max(-32767, min(32767, (low_r * swell * 0.9 + pad) * fade * 9000)))
        frames.extend(struct.pack("<hh", sl, sr_v))
    with wave.open(str(dest), "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        wf.writeframes(bytes(frames))


def composite_flat_reference(w: int, h: int, layers: list[bytearray]) -> bytearray:
    out = bytearray(layers[0])
    for layer in layers[1:]:
        for i in range(0, len(out), 4):
            a = layer[i + 3] / 255.0
            if a <= 0.0:
                continue
            inv = 1.0 - a
            out[i + 0] = int(layer[i + 0] * a + out[i + 0] * inv)
            out[i + 1] = int(layer[i + 1] * a + out[i + 1] * inv)
            out[i + 2] = int(layer[i + 2] * a + out[i + 2] * inv)
            out[i + 3] = 255
    return out


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    w, h = 1200, 675
    sky = make_sky_rgba(w, h)
    clouds = make_clouds_rgba(w, h)
    field = make_field_rgba(w, h)
    fg = make_foreground_rgba(w, h)
    flat_rgba = composite_flat_reference(w, h, [sky, clouds, field, fg])

    wav_path = OUT_DIR / "ambience.wav"
    make_ambience_wav(wav_path, 12.0)

    flat_png = OUT_DIR / "amanhecer-flat-ref.png"
    flat_png.write_bytes(encode_rgba_png(w, h, flat_rgba))

    pkg_path = OUT_DIR / "amanhecer-no-pampa.sisvideo"
    manifest = {
        "schema": "sister.animation/1.0",
        "title": "Amanhecer no Pampa",
        "format": {"width": 960, "height": 540, "fps": 24},
        "assets": [
            {"id": "sky", "path": "assets/sky.png", "kind": "image"},
            {"id": "clouds", "path": "assets/clouds.png", "kind": "image"},
            {"id": "field", "path": "assets/field.png", "kind": "image"},
            {"id": "grass", "path": "assets/foreground.png", "kind": "image"},
            {"id": "ambience", "path": "assets/ambience.wav", "kind": "audio"},
        ],
        "takes": [
            {
                "id": "take-001",
                "title": "Horizonte ao amanhecer",
                "frames": 96,
                "transition_out": {"type": "cut"},
                "layers": [
                    {"id": "sky-layer", "asset": "sky", "z": 0, "keyframes": [{"frame": 0, "x": 0, "y": 0, "scale": 1.04, "opacity": 1}]},
                    {"id": "cloud-layer", "asset": "clouds", "z": 1, "keyframes": [{"frame": 0, "x": -18, "y": 0, "scale": 1.08, "opacity": 0.78}, {"frame": 95, "x": 24, "y": 2, "scale": 1.08, "opacity": 0.85}]},
                    {"id": "field-layer", "asset": "field", "z": 2, "keyframes": [{"frame": 0, "x": 12, "y": 0, "scale": 1.05, "opacity": 1}, {"frame": 95, "x": -14, "y": 0, "scale": 1.11, "opacity": 1}]},
                    {"id": "grass-layer", "asset": "grass", "z": 3, "keyframes": [{"frame": 0, "x": 36, "y": 4, "scale": 1.12, "opacity": 1}, {"frame": 95, "x": -42, "y": 0, "scale": 1.18, "opacity": 1}]},
                ],
            },
            {
                "id": "take-002",
                "title": "Brisa sobre a coxilha",
                "frames": 120,
                "transition_out": {"type": "cut"},
                "layers": [
                    {"id": "sky-2", "asset": "sky", "z": 0, "keyframes": [{"frame": 0, "x": 0, "y": 0, "scale": 1.06, "opacity": 1}, {"frame": 119, "x": -8, "y": 0, "scale": 1.08, "opacity": 1}]},
                    {"id": "clouds-2", "asset": "clouds", "z": 1, "keyframes": [{"frame": 0, "x": 24, "y": 2, "scale": 1.1, "opacity": 0.85}, {"frame": 119, "x": -28, "y": -2, "scale": 1.1, "opacity": 0.82}]},
                    {"id": "field-2", "asset": "field", "z": 2, "keyframes": [{"frame": 0, "x": -14, "y": 0, "scale": 1.1, "opacity": 1}, {"frame": 119, "x": 18, "y": 2, "scale": 1.14, "opacity": 1}]},
                    {"id": "grass-2", "asset": "grass", "z": 3, "keyframes": [{"frame": 0, "x": -42, "y": 2, "scale": 1.16, "opacity": 1}, {"frame": 119, "x": 46, "y": -2, "scale": 1.22, "opacity": 1}]},
                ],
            },
            {
                "id": "take-003",
                "title": "Luz plena no pampa",
                "frames": 72,
                "transition_out": {"type": "cut"},
                "layers": [
                    {"id": "sky-3", "asset": "sky", "z": 0, "keyframes": [{"frame": 0, "x": -6, "y": 0, "scale": 1.08, "opacity": 1}, {"frame": 71, "x": 0, "y": 0, "scale": 1.05, "opacity": 1}]},
                    {"id": "clouds-3", "asset": "clouds", "z": 1, "keyframes": [{"frame": 0, "x": -20, "y": 0, "scale": 1.1, "opacity": 0.82}, {"frame": 71, "x": 10, "y": 0, "scale": 1.08, "opacity": 0.92}]},
                    {"id": "field-3", "asset": "field", "z": 2, "keyframes": [{"frame": 0, "x": 12, "y": 0, "scale": 1.13, "opacity": 1}, {"frame": 71, "x": 0, "y": 0, "scale": 1.08, "opacity": 1}]},
                    {"id": "grass-3", "asset": "grass", "z": 3, "keyframes": [{"frame": 0, "x": 30, "y": 0, "scale": 1.2, "opacity": 1}, {"frame": 71, "x": -18, "y": 4, "scale": 1.14, "opacity": 1}]},
                ],
            },
        ],
        "audio": [{"asset": "ambience", "start_frame": 0, "gain": 0.5}],
        "provenance": {
            "source": "Sister-Studio ANIMATION-EXP00-A procedural sample",
            "artist": "Procedural Pampa Layers",
            "license": "GPL-3.0-only",
            "notes": "3 takes (96+120+72 = 288 frames, 12 s @ 24 FPS) for human comparison vs flat zoompan.",
        },
    }
    with zipfile.ZipFile(pkg_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("manifest.json", json.dumps(manifest, indent=2))
        zf.writestr("assets/sky.png", encode_rgba_png(w, h, sky))
        zf.writestr("assets/clouds.png", encode_rgba_png(w, h, clouds))
        zf.writestr("assets/field.png", encode_rgba_png(w, h, field))
        zf.writestr("assets/foreground.png", encode_rgba_png(w, h, fg))
        zf.writestr("assets/ambience.wav", wav_path.read_bytes())

    layered_mp4 = OUT_DIR / "amanhecer-layered.mp4"
    layered_report = OUT_DIR / "amanhecer-layered.report.json"

    t0 = time.monotonic()
    res = subprocess.run(
        [str(ANIM_BIN), "render-package", str(pkg_path), str(layered_mp4), "--report", str(layered_report)],
        capture_output=True, text=True, check=True,
    )
    elapsed = time.monotonic() - t0
    report = json.loads(res.stdout)
    max_rss_kb = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss

    # Render flat zoompan reference MP4 (12 s, 960x540, 24 FPS)
    flat_mp4 = OUT_DIR / "amanhecer-flat-zoompan.mp4"
    sel = sister_media.select(container="mp4", codec="auto", acceleration="auto", purpose="distribution")
    cmd = sister_media.prepare(
        [
            sister_media.executable("ffmpeg"), "-nostdin", "-v", "error", "-y",
            "-loop", "1", "-i", str(flat_png), "-i", str(wav_path),
            "-vf", "scale=1920:1080,zoompan=z='1.0+0.08*on/288':x='iw/2-(iw/zoom/2)':y='ih/2-(ih/zoom/2)':d=288:s=960x540:fps=24,format=yuv420p",
            "-map", "0:v:0", "-map", "1:a:0", "-c:a", "aac", "-b:a", "192k",
            "-frames:v", "288", "-shortest", "-pix_fmt", "yuv420p", str(flat_mp4),
        ],
        sel,
    )
    subprocess.run(cmd, check=True)

    probe = subprocess.run(
        [sister_media.executable("ffprobe"), "-v", "error", "-count_frames", "-select_streams", "v:0",
         "-show_entries", "stream=width,height,r_frame_rate,nb_read_frames", "-of", "json", str(layered_mp4)],
        capture_output=True, text=True, check=True,
    )

    print(json.dumps({
        "package": str(pkg_path),
        "layered_mp4": str(layered_mp4),
        "flat_zoompan_mp4": str(flat_mp4),
        "elapsed_seconds": round(elapsed, 3),
        "children_max_rss_kb": max_rss_kb,
        "encoder": report["encoder"],
        "codec": report["codec"],
        "raw_frames_sha256": report["raw_frames_sha256"],
        "ffprobe": json.loads(probe.stdout),
    }, indent=2))


if __name__ == "__main__":
    main()
