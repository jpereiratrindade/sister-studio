#!/usr/bin/env python3
"""Integration, security, determinism and render tests for sister_animation."""
from __future__ import annotations

import json
import math
import os
import stat
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import wave
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
ANIM_BIN = Path(os.environ.get("SISTER_ANIMATION_BIN", str(ROOT / "apps/audio/build/sister_animation")))
RECORDS_BIN = Path(os.environ.get("SISTER_VIDEO_RECORDS_BIN", str(ROOT / "apps/audio/build/sister_video_records")))
OWNER = "00000000-0000-4000-8000-000000000001"


def encode_png(width: int, height: int, pixels: bytes, channels: int = 4) -> bytes:
    assert channels in (3, 4)
    assert len(pixels) == width * height * channels
    def chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    stride = width * channels
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        raw.extend(pixels[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6 if channels == 4 else 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b"")


def make_solid_rgba(width: int, height: int, r: int, g: int, b: int, a: int) -> bytes:
    return bytes([r, g, b, a]) * (width * height)


def make_marker_rgba(width: int, height: int, cx: int, cy: int, half: int, color: tuple[int, int, int, int]) -> bytes:
    buf = bytearray(width * height * 4)
    r, g, b, a = color
    for y in range(max(0, cy - half), min(height, cy + half)):
        for x in range(max(0, cx - half), min(width, cx + half)):
            idx = (y * width + x) * 4
            buf[idx : idx + 4] = bytes([r, g, b, a])
    return bytes(buf)


def make_wav_bytes(duration_s: float = 2.0, freq: float = 440.0) -> bytes:
    sr = 44100
    nframes = int(sr * duration_s)
    buf = bytearray()
    for i in range(nframes):
        val = int(8000 * math.sin(2.0 * math.pi * freq * i / sr))
        buf.extend(struct.pack("<hh", val, val))
    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
        tmp_path = Path(tf.name)
    try:
        with wave.open(str(tmp_path), "wb") as wf:
            wf.setnchannels(2)
            wf.setsampwidth(2)
            wf.setframerate(sr)
            wf.writeframes(bytes(buf))
        return tmp_path.read_bytes()
    finally:
        tmp_path.unlink(missing_ok=True)


def build_synthetic_sisvideo(dest: Path, with_audio: bool = True) -> None:
    w, h = 960, 540
    # Real imports can mix opaque RGB PNGs and RGBA transparency layers.
    # Regression: the image decoder must explicitly convert RGB24 to RGBA.
    bg_png = encode_png(w, h, bytes([12, 30, 90]) * (w * h), channels=3)
    mid_png = encode_png(w, h, make_marker_rgba(w, h, w // 2, h // 2, 24, (20, 230, 40, 255)))
    fg_png = encode_png(w, h, make_marker_rgba(w, h, w // 2, h // 2, 10, (240, 30, 30, 255)))

    assets = [
        {"id": "bg", "path": "assets/bg.png", "kind": "image"},
        {"id": "mid", "path": "assets/mid.png", "kind": "image"},
        {"id": "fg", "path": "assets/fg.png", "kind": "image"},
    ]
    audio_tracks = []
    files: dict[str, bytes] = {
        "assets/bg.png": bg_png,
        "assets/mid.png": mid_png,
        "assets/fg.png": fg_png,
    }
    if with_audio:
        assets.append({"id": "ambience", "path": "assets/ambience.wav", "kind": "audio"})
        files["assets/ambience.wav"] = make_wav_bytes(12.0, 330.0)
        audio_tracks.append({"asset": "ambience", "start_frame": 0, "gain": 0.4})

    manifest = {
        "schema": "sister.animation/1.0",
        "title": "Fixture Sintética 3 Takes",
        "format": {"width": 960, "height": 540, "fps": 24},
        "assets": assets,
        "takes": [
            {
                "id": "take-001",
                "title": "Take 1",
                "frames": 96,
                "transition_out": {"type": "cut"},
                "layers": [
                    {"id": "l-bg", "asset": "bg", "z": 0, "keyframes": [{"frame": 0, "x": 0, "y": 0, "scale": 1, "opacity": 1}]},
                    {
                        "id": "l-mid",
                        "asset": "mid",
                        "z": 1,
                        "keyframes": [
                            {"frame": 0, "x": 0, "y": 0, "scale": 1, "opacity": 1},
                            {"frame": 95, "x": 190, "y": 0, "scale": 1, "opacity": 1},
                        ],
                    },
                    {
                        "id": "l-fg",
                        "asset": "fg",
                        "z": 2,
                        "keyframes": [
                            {"frame": 0, "x": 0, "y": 0, "scale": 1, "opacity": 1},
                            {"frame": 95, "x": -95, "y": 0, "scale": 1, "opacity": 1},
                        ],
                    },
                ],
            },
            {
                "id": "take-002",
                "title": "Take 2",
                "frames": 120,
                "transition_out": {"type": "cut"},
                "layers": [
                    {"id": "l-bg-2", "asset": "bg", "z": 0, "keyframes": [{"frame": 0, "x": 0, "y": 0, "scale": 1, "opacity": 1}]},
                    {
                        "id": "l-mid-2",
                        "asset": "mid",
                        "z": 1,
                        "keyframes": [
                            {"frame": 0, "x": -80, "y": 0, "scale": 1, "opacity": 1},
                            {"frame": 119, "x": 80, "y": 0, "scale": 1.05, "opacity": 1},
                        ],
                    },
                ],
            },
            {
                "id": "take-003",
                "title": "Take 3",
                "frames": 72,
                "transition_out": {"type": "cut"},
                "layers": [
                    {"id": "l-bg-3", "asset": "bg", "z": 0, "keyframes": [{"frame": 0, "x": 0, "y": 0, "scale": 1, "opacity": 1}]},
                    {
                        "id": "l-fg-3",
                        "asset": "fg",
                        "z": 1,
                        "keyframes": [
                            {"frame": 0, "x": 0, "y": -30, "scale": 1, "opacity": 0.4},
                            {"frame": 71, "x": 0, "y": 30, "scale": 1.1, "opacity": 1.0},
                        ],
                    },
                ],
            },
        ],
        "audio": audio_tracks,
        "provenance": {"source": "synthetic-test", "artist": "ci", "license": "GPL-3.0-only"},
    }
    with zipfile.ZipFile(dest, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("manifest.json", json.dumps(manifest, indent=2))
        for rel, data in files.items():
            zf.writestr(rel, data)


class AnimationPipelineTests(unittest.TestCase):
    def setUp(self) -> None:
        (ROOT / "var/tests").mkdir(parents=True, exist_ok=True)
        self.tmp = tempfile.TemporaryDirectory(dir=ROOT / "var/tests")
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.users_root = self.root / "users"
        self.owner_dir = self.users_root / OWNER
        (self.owner_dir / "assets").mkdir(parents=True)
        (self.owner_dir / "output").mkdir()
        (self.owner_dir / "project.json").write_text(
            json.dumps({"format": {"width": 1920, "height": 1080, "fps": 30}, "scenes": []}),
            encoding="utf-8",
        )
        self.env = dict(os.environ)
        self.env["SISTER_MEDIA_DATA_DIR"] = str(self.root / "media-tmp")

    def run_anim(self, *args: str, stdin_obj: dict | None = None, expect_ok: bool = True) -> tuple[dict, int]:
        res = subprocess.run(
            [str(ANIM_BIN), *args],
            input=json.dumps(stdin_obj) if stdin_obj is not None else None,
            capture_output=True,
            text=True,
            env=self.env,
            check=False,
        )
        data = json.loads(res.stdout) if res.stdout.strip() else {}
        if expect_ok:
            self.assertEqual(res.returncode, 0, f"Unexpected failure: {res.stdout} {res.stderr}")
        else:
            self.assertNotEqual(res.returncode, 0, f"Expected failure, got success: {res.stdout}")
        return data, res.returncode


    def test_cinema_v2_package_render_and_audio(self) -> None:
        base = self.root / "base.sisvideo"
        build_synthetic_sisvideo(base)
        pkg = self.root / "cinema.sisvideo"
        with zipfile.ZipFile(base) as source, zipfile.ZipFile(pkg, "w", zipfile.ZIP_DEFLATED) as out:
            manifest = json.loads(source.read("manifest.json"))
            manifest["schema"] = "sister.animation/2.0"
            take = manifest["takes"][0]
            manifest["takes"] = [take]
            take["frames"] = 24
            take["layers"] = take["layers"][:2]
            actor = take["layers"][1]
            actor["keyframes"] = actor["keyframes"][:1]
            actor["keyframes"][0]["rotation"] = 0
            actor["motion"] = {"cycle": {"assets": ["mid", "fg"], "hold_frames": 3}, "depth": 1}
            take["camera"] = [{"frame": 0, "x": 0, "y": 0, "zoom": 1}]
            manifest["audio"][0].update(duration_frames=12, source_frame=2, pan=-1,
                                        fade_in_frames=2, fade_out_frames=2, loop=True)
            out.writestr("manifest.json", json.dumps(manifest))
            for a in manifest["assets"]:
                data = make_wav_bytes(0.2, 330.0) if a["kind"] == "audio" else source.read(a["path"])
                out.writestr(a["path"], data)
        validated, _ = self.run_anim("validate", str(pkg))
        self.assertEqual(validated["schema"], "sister.animation/2.0")
        imported, _ = self.run_anim("import", str(self.users_root), OWNER, str(pkg))
        self.assertEqual(imported["manifest"]["takes"][0]["layers"][1]["motion"]["cycle"]["hold_frames"], 3)
        first = self.root / "cinema1.mp4"
        second = self.root / "cinema2.mp4"
        r1, _ = self.run_anim("render-package", str(pkg), str(first), "--mode", "preview", "--codec", "h264", "--acceleration", "cpu")
        r2, _ = self.run_anim("render-package", str(pkg), str(second), "--mode", "preview", "--codec", "h264", "--acceleration", "cpu")
        self.assertEqual(r1["raw_frames_sha256"], r2["raw_frames_sha256"])
        self.assertEqual(r1["animation_schema"], "sister.animation/2.0")
        self.assertEqual(r1["frames"], 24)
        self.assertTrue(r1["audio"]["present"])
        rgb = subprocess.check_output(["ffmpeg", "-nostdin", "-v", "error", "-i", str(first),
                                       "-an", "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1"])
        frame_bytes = 480 * 270 * 3
        center = (135 * 480 + 240) * 3
        self.assertGreater(rgb[center+1], 170)    # green pose 0
        self.assertGreater(rgb[3*frame_bytes+center], 170)  # red pose 1
        pcm = subprocess.check_output(["ffmpeg", "-nostdin", "-v", "error", "-i", str(first),
                                       "-vn", "-ar", "48000", "-ac", "2", "-f", "s16le", "pipe:1"])
        samples = list(struct.iter_unpack("<hh", pcm))
        middle = samples[6000:18000]
        tail = samples[28000:40000]
        self.assertGreater(sum(abs(l) for l, _ in middle), 100 * len(middle))
        self.assertLess(sum(abs(r) for _, r in middle), sum(abs(l) for l, _ in middle) // 20)
        self.assertLess(sum(abs(l) for l, _ in tail), 20 * len(tail))

    def test_security_rejections_leave_no_partial_project(self) -> None:
        good_pkg = self.root / "good.sisvideo"
        build_synthetic_sisvideo(good_pkg, with_audio=False)
        with zipfile.ZipFile(good_pkg, "r") as zf:
            manifest_bytes = zf.read("manifest.json")
            bg_bytes = zf.read("assets/bg.png")
            mid_bytes = zf.read("assets/mid.png")
            fg_bytes = zf.read("assets/fg.png")

        # 1. Zip slip
        slip = self.root / "slip.sisvideo"
        with zipfile.ZipFile(slip, "w") as zf:
            zf.writestr("manifest.json", manifest_bytes)
            zf.writestr("../evil.png", bg_bytes)
        self.run_anim("import", str(self.users_root), OWNER, str(slip), expect_ok=False)

        # 2. Absolute path
        abs_pkg = self.root / "abs.sisvideo"
        with zipfile.ZipFile(abs_pkg, "w") as zf:
            zf.writestr("manifest.json", manifest_bytes)
            zf.writestr("/tmp/evil.png", bg_bytes)
        self.run_anim("validate", str(abs_pkg), expect_ok=False)

        # 3. Symlink entry
        sym_pkg = self.root / "symlink.sisvideo"
        with zipfile.ZipFile(sym_pkg, "w") as zf:
            zf.writestr("manifest.json", manifest_bytes)
            info = zipfile.ZipInfo("assets/bg.png")
            info.external_attr = (stat.S_IFLNK | 0o777) << 16
            zf.writestr(info, "/etc/passwd")
        self.run_anim("import", str(self.users_root), OWNER, str(sym_pkg), expect_ok=False)

        # 4. Undeclared extra file
        extra_pkg = self.root / "extra.sisvideo"
        with zipfile.ZipFile(extra_pkg, "w") as zf:
            zf.writestr("manifest.json", manifest_bytes)
            zf.writestr("assets/bg.png", bg_bytes)
            zf.writestr("assets/mid.png", mid_bytes)
            zf.writestr("assets/fg.png", fg_bytes)
            zf.writestr("assets/undeclared.txt", b"surprise")
        self.run_anim("validate", str(extra_pkg), expect_ok=False)

        # 5. Fake PNG payload
        fake_pkg = self.root / "fake.sisvideo"
        with zipfile.ZipFile(fake_pkg, "w") as zf:
            zf.writestr("manifest.json", manifest_bytes)
            zf.writestr("assets/bg.png", b"NOT_A_PNG_AT_ALL")
            zf.writestr("assets/mid.png", mid_bytes)
            zf.writestr("assets/fg.png", fg_bytes)
        self.run_anim("import", str(self.users_root), OWNER, str(fake_pkg), expect_ok=False)

        projects_dir = self.owner_dir / "projects"
        if projects_dir.exists():
            self.assertEqual(list(projects_dir.iterdir()), [])

    def test_import_update_duplicate_render_determinism_preview_and_cancel(self) -> None:
        pkg_audio = self.root / "pampa_synth.sisvideo"
        build_synthetic_sisvideo(pkg_audio, with_audio=True)

        val, _ = self.run_anim("validate", str(pkg_audio))
        self.assertEqual(val["total_frames"], 288)
        self.assertEqual(val["takes"], 3)

        imported, _ = self.run_anim("import", str(self.users_root), OWNER, str(pkg_audio))
        proj_id = imported["record"]["id"]
        self.assertEqual(imported["record"]["revision"], 1)

        # Duplicate package rejected with 409 unless --allow-duplicate
        dup_err, _ = self.run_anim("import", str(self.users_root), OWNER, str(pkg_audio), expect_ok=False)
        self.assertEqual(dup_err["status"], 409)
        self.assertEqual(dup_err["code"], "duplicate_package")

        dup_ok, _ = self.run_anim("import", str(self.users_root), OWNER, str(pkg_audio), "--allow-duplicate")
        dup_id = dup_ok["record"]["id"]
        self.assertNotEqual(dup_id, proj_id)

        # Update revision + 409 on stale version
        manifest = imported["manifest"]
        manifest["title"] = "Fixture Revisada"
        updated, _ = self.run_anim(
            "update", str(self.users_root), OWNER, proj_id,
            stdin_obj={"version": imported["record"]["version"], "manifest": manifest},
        )
        self.assertEqual(updated["record"]["revision"], 2)
        stale, _ = self.run_anim(
            "update", str(self.users_root), OWNER, proj_id,
            stdin_obj={"version": imported["record"]["version"], "manifest": manifest},
            expect_ok=False,
        )
        self.assertEqual(stale["status"], 409)

        # A revision cannot change the validated media inventory or smuggle an integer overflow.
        invalid = json.loads(json.dumps(updated["manifest"]))
        invalid["assets"][0]["kind"] = "audio"
        rejected, _ = self.run_anim(
            "update", str(self.users_root), OWNER, proj_id,
            stdin_obj={"version": updated["record"]["version"], "manifest": invalid}, expect_ok=False,
        )
        self.assertEqual(rejected["status"], 400)
        invalid = json.loads(json.dumps(updated["manifest"]))
        invalid["takes"][0]["frames"] = 2**32 + 96
        rejected, _ = self.run_anim(
            "update", str(self.users_root), OWNER, proj_id,
            stdin_obj={"version": updated["record"]["version"], "manifest": invalid}, expect_ok=False,
        )
        self.assertEqual(rejected["status"], 400)

        # Final render 1 (with audio)
        r1, _ = self.run_anim("render", str(self.users_root), OWNER, proj_id, "--mode", "final")
        self.assertEqual(r1["frames"], 288)
        self.assertEqual(r1["width"], 960)
        self.assertEqual(r1["height"], 540)
        self.assertEqual(r1["fps"], 24)
        self.assertTrue(r1["audio"]["present"])
        self.assertLessEqual(abs(r1["audio"]["duration_seconds"] - 12.0), 1.0 / 24.0 + 0.01)

        final_mp4 = self.owner_dir / "projects" / proj_id / "animation/outputs/final.mp4"
        self.assertTrue(final_mp4.is_file())
        final_sha_before = r1["output_sha256"]

        # Verify pixel parallax in rendered video:
        # At frame 48, mid moved +96px X (to 480+96=576), fg moved -48px X (to 480-48=432)
        frame48 = self.root / "frame48.rgb"
        subprocess.run(
            ["ffmpeg", "-nostdin", "-v", "error", "-y", "-i", str(final_mp4),
             "-vf", "select=eq(n\\,48)", "-vframes", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", str(frame48)],
            check=True,
        )
        rgb = frame48.read_bytes()
        self.assertEqual(len(rgb), 960 * 540 * 3)
        def px(x: int, y: int) -> tuple[int, int, int]:
            i = (y * 960 + x) * 3
            return rgb[i], rgb[i + 1], rgb[i + 2]

        green_pt = px(576, 270)
        red_pt = px(432, 270)
        self.assertGreater(green_pt[1], 180, f"Expected green mid marker at x=576, got {green_pt}")
        self.assertGreater(red_pt[0], 180, f"Expected red fg marker at x=432, got {red_pt}")

        # Reserve revision 2, then edit the project before the engine starts.
        # The job must still render the immutable selected revision.
        job, _ = self.run_anim("job-create", str(self.users_root), OWNER, proj_id, "final")
        job_manifest = json.loads(json.dumps(updated["manifest"]))
        job_manifest["title"] = "Edição posterior ao snapshot"
        self.run_anim("update", str(self.users_root), OWNER, proj_id,
                      stdin_obj={"version": updated["record"]["version"], "manifest": job_manifest})
        reserved_file = self.owner_dir / ".animation-jobs" / (job["job_id"] + ".json")
        r2, _ = self.run_anim("render", str(self.users_root), OWNER, proj_id, "--mode", "final",
                              "--job-file", str(reserved_file))
        self.assertEqual(r2["revision"], 2)
        self.assertEqual(r2["canonical_manifest_sha256"], r1["canonical_manifest_sha256"])
        self.assertEqual(json.loads(reserved_file.read_text())["status"], "done")
        self.assertNotIn("snapshot", json.loads(reserved_file.read_text()))
        self.assertEqual(r1["raw_frames_sha256"], r2["raw_frames_sha256"])

        # Preview render -> 480x270, 24 FPS, 288 frames, leaves final.mp4 untouched
        prev, _ = self.run_anim("render", str(self.users_root), OWNER, proj_id, "--mode", "preview")
        self.assertEqual(prev["width"], 480)
        self.assertEqual(prev["height"], 270)
        self.assertEqual(prev["fps"], 24)
        self.assertEqual(prev["frames"], 288)
        self.assertEqual(
            self.run_anim("inspect", str(self.users_root), OWNER, proj_id)[0]["reports"]["final"]["output_sha256"],
            r2["output_sha256"],
        )

        # Render without audio via render-package
        pkg_no_audio = self.root / "no_audio.sisvideo"
        build_synthetic_sisvideo(pkg_no_audio, with_audio=False)
        no_audio_mp4 = self.root / "no_audio.mp4"
        r_na, _ = self.run_anim("render-package", str(pkg_no_audio), str(no_audio_mp4))
        self.assertFalse(r_na["audio"]["present"])
        self.assertEqual(r_na["frames"], 288)

        # Cancellation test: pre-existing valid final.mp4 is preserved intact
        cancel_file = self.root / "cancel.flag"
        job_file = self.root / "job.json"
        cancel_file.write_text("1", encoding="utf-8")
        c_res, _ = self.run_anim(
            "render", str(self.users_root), OWNER, proj_id, "--mode", "final",
            "--job-file", str(job_file), "--cancel-file", str(cancel_file),
            expect_ok=False,
        )
        self.assertTrue(c_res.get("cancelled"), c_res)
        self.assertTrue(final_mp4.is_file())
        work_dir = self.owner_dir / "projects" / proj_id / "animation/work"
        self.assertEqual(list(work_dir.iterdir()), [])
        self.assertEqual(
            self.run_anim("inspect", str(self.users_root), OWNER, proj_id)[0]["reports"]["final"]["output_sha256"],
            r2["output_sha256"],
        )
        self.assertNotEqual(final_sha_before, "")

        # Delete via sister_video_records removes animation directory cleanly
        rec_insp = self.run_anim("inspect", str(self.users_root), OWNER, dup_id)[0]["record"]
        del_proc = subprocess.run(
            [str(RECORDS_BIN), str(self.users_root), OWNER, "delete", dup_id],
            input=json.dumps({"version": rec_insp["version"]}),
            capture_output=True, text=True, check=False,
        )
        self.assertEqual(del_proc.returncode, 0, del_proc.stdout)
        self.assertFalse((self.owner_dir / "projects" / dup_id).exists())


if __name__ == "__main__":
    unittest.main()
