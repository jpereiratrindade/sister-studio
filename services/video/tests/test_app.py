from __future__ import annotations

import io
import json
import subprocess

import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import app as video_app
import sister_media
from app import app
from gerar_video import (
    adjusted_durations,
    join_with_crossfades,
    transition_settings,
    encoder_works,
    finish_video,
    parse_srt_duration,
    select_video_encoder,
    subtitle_source,
    timeline_target,
    validate_config,
    write_subtitles,
)


class AppTests(unittest.TestCase):
    def setUp(self) -> None:
        app.config.update(TESTING=True)
        self.client = app.test_client()

    def test_health_exposes_integration_contract(self) -> None:
        response = self.client.get("/api/health")
        self.assertEqual(response.status_code, 200)
        payload = response.get_json()
        self.assertEqual(payload["service"], "sister-video")
        self.assertEqual(payload["public_path"], "/")
        self.assertIn("ogg", payload["audio_imports"])
        self.assertEqual(payload["audio_internal"], "wav-pcm-s16le-44100-stereo")
        self.assertEqual(payload["subtitle_exports"], ["mp4-mov_text", "srt"])
        self.assertTrue(any(profile["id"] == "enhanced" for profile in payload["video_profiles"]))

    def test_scene_list_has_distinct_section_and_grid_targets(self) -> None:
        response = self.client.get("/")
        self.assertEqual(response.status_code, 200)
        markup = response.get_data(as_text=True)
        self.assertEqual(markup.count('id="scenes"'), 1)
        self.assertEqual(markup.count('id="sceneGrid"'), 1)
        self.assertIn('id="newSceneFile"', markup)
        self.assertIn("scene-add-card", markup)
        self.assertIn('id="subtitleFontSize"', markup)
        self.assertIn('id="subtitlePosition"', markup)
        self.assertIn('id="clearVideo"', markup)
        self.assertIn('id="downloadSrt"', markup)
        self.assertIn('id="enhanced"', markup)

    def test_no_transition_uses_entire_scene_duration(self) -> None:
        self.assertEqual(transition_settings({"transition": {"type": "none", "duration": 0.8}}), ("none", 0.0))
        self.assertEqual(transition_settings({"transition": {"type": "fade", "duration": 0}}), ("none", 0.0))
        scenes = [{"duration": 7}, {"duration": 7}, {"duration": 7}]
        self.assertEqual(sum(adjusted_durations(scenes, 0, None)), 21)
        self.assertAlmostEqual(sum(adjusted_durations(scenes, 0, 12.5)), 12.5)
        for duration in (float("nan"), float("inf"), -0.1):
            with self.assertRaises(ValueError):
                transition_settings({"transition": {"duration": duration}})

    def test_hard_cuts_render_without_overlap_or_blended_frames(self) -> None:
        ffmpeg, ffprobe = sister_media.executable("ffmpeg"), sister_media.executable("ffprobe")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            clips = [root / "red.mp4", root / "blue.mp4"]
            for color, clip in zip(("red", "blue"), clips):
                subprocess.run([ffmpeg, "-v", "error", "-f", "lavfi", "-i",
                                f"color=c={color}:s=64x64:r=10:d=0.5", "-an", "-c:v", "mpeg4",
                                "-bf", "0", str(clip)], check=True, capture_output=True, timeout=30)
            for kind, duration in (("none", 0.8), ("fade", 0)):
                output = root / f"cut-{kind}.mp4"
                join_with_crossfades(clips, [0.5, 0.5], kind, duration, output, [])
                probe = subprocess.run([ffprobe, "-v", "error", "-show_entries", "format=duration:stream=nb_frames",
                                        "-of", "json", str(output)], check=True, capture_output=True, timeout=30)
                data = json.loads(probe.stdout)
                self.assertAlmostEqual(float(data["format"]["duration"]), 1, places=2)
                self.assertEqual(int(data["streams"][0]["nb_frames"]), 10)
                for timestamp, channel in (("0.4", 0), ("0.5", 2)):
                    frame = subprocess.run([ffmpeg, "-v", "error", "-ss", timestamp, "-i", str(output),
                                            "-frames:v", "1", "-vf", "scale=1:1", "-f", "rawvideo",
                                            "-pix_fmt", "rgb24", "-"], check=True, capture_output=True, timeout=30).stdout
                    self.assertEqual(len(frame), 3)
                    self.assertGreater(frame[channel], 200)
                    self.assertLess(frame[2-channel], 30)
                self.assertFalse(output.with_suffix(".concat.txt").exists())

    def test_invalid_audio_extension_is_rejected(self) -> None:
        response = self.client.post(
            "/api/audio/music",
            data={"file": (io.BytesIO(b"not audio"), "track.txt")},
        )
        self.assertEqual(response.status_code, 400)

    def test_workspace_paths_are_isolated_by_user(self) -> None:
        first = {"X-Sister-User-Id": "00000000-0000-4000-8000-000000000011"}
        second = {"X-Sister-User-Id": "00000000-0000-4000-8000-000000000012"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            with patch.object(video_app, "ROOT", root), patch.object(video_app, "USERS_ROOT", root / "users"):
                with app.test_request_context(headers=first):
                    first_project = Path(video_app.PROJECT_FILE)
                with app.test_request_context(headers=second):
                    second_project = Path(video_app.PROJECT_FILE)
                self.assertNotEqual(first_project, second_project)
                self.assertEqual(first_project.parent.name, first["X-Sister-User-Id"])
                self.assertEqual(second_project.parent.name, second["X-Sister-User-Id"])

    def test_subtitle_size_and_position_are_validated(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "scene.png").write_bytes(b"image")
            config = {
                "format": {"width": 1920, "height": 1080, "fps": 30},
                "transition": {"duration": 0.8},
                "scenes": [{"duration": 3, "image": "scene.png"}],
                "subtitles": {"font_size": 32, "alignment": 8, "margin_v": 64},
            }
            validate_config(config, root)
            config["subtitles"]["font_size"] = 120
            with self.assertRaisesRegex(ValueError, "tamanho da legenda"):
                validate_config(config, root)
            config["subtitles"]["font_size"] = 32
            config["subtitles"]["alignment"] = 10
            with self.assertRaisesRegex(ValueError, "posição da legenda"):
                validate_config(config, root)

    def test_subtitle_style_reaches_ffmpeg_filter(self) -> None:
        with patch("gerar_video.run") as run:
            finish_video(
                Path("input.mp4"),
                Path("output.mp4"),
                narration=None,
                music=None,
                music_volume=0.1,
                subtitles=Path("captions.srt"),
                subtitle_options={"font_size": 28, "alignment": 8, "margin_v": 40},
                target_duration=1,
                video_encoder=["-c:v", "libx264"],
            )
        command = run.call_args.args[0]
        filter_graph = command[command.index("-filter_complex") + 1]
        self.assertIn("FontSize=28", filter_graph)
        self.assertIn("Alignment=8", filter_graph)
        self.assertIn("MarginV=40", filter_graph)
        self.assertIn("mov_text", command)
        self.assertIn("language=por", command)

    def test_external_srt_sets_timeline_and_is_validated(self) -> None:
        content = (
            "1\n00:00:00,000 --> 00:00:04,000\nOlá.\n\n"
            "2\n00:00:04,500 --> 00:01:42,049\nFim.\n"
        )
        self.assertEqual(parse_srt_duration(content), 102.049)
        self.assertEqual(timeline_target(None, 102.049), 102.049)
        with self.assertRaisesRegex(ValueError, "mesma versão"):
            timeline_target(38.8, 102.049)

    def test_empty_scene_captions_do_not_create_subtitle_entries(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            subtitle = Path(directory) / "captions.srt"
            count = write_subtitles(
                subtitle,
                [{"narration": ""}, {"narration": "   "}],
                [3, 4],
                0.8,
            )
            self.assertEqual(count, 0)
            self.assertEqual(subtitle.read_text(encoding="utf-8"), "")

    def test_enhanced_profile_reaches_ffmpeg_filter(self) -> None:
        with patch("gerar_video.run") as run:
            finish_video(
                Path("input.mp4"),
                Path("output.mp4"),
                narration=None,
                music=None,
                music_volume=0.1,
                subtitles=None,
                subtitle_options={},
                target_duration=1,
                video_encoder=["-c:v", "libx264"],
                enhanced=True,
                output_fps=30,
            )
        command = run.call_args.args[0]
        filter_graph = command[command.index("-filter_complex") + 1]
        self.assertIn("hqdn3d=", filter_graph)
        self.assertIn("unsharp=", filter_graph)
        self.assertIn("minterpolate=fps=60", filter_graph)

    def test_empty_subtitle_source_is_skipped(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            temporary = root / "temporary"
            temporary.mkdir()
            source = subtitle_source(
                root,
                temporary,
                {},
                [{"narration": ""}],
                [3],
                0.8,
            )
            self.assertIsNone(source)

    def test_generated_video_can_be_cleared_when_idle(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "generated.mp4"
            output_subtitle = output.with_suffix(".srt")
            output.write_bytes(b"generated video")
            output_subtitle.write_text("legenda", encoding="utf-8")
            with patch.object(video_app, "OUTPUT_FILE", output), patch.object(
                video_app, "OUTPUT_SUBTITLE_FILE", output_subtitle
            ):
                video_app.render_state["status"] = "done"
                response = self.client.delete("/video")
                self.assertEqual(response.status_code, 200)
                self.assertFalse(output.exists())
                self.assertFalse(output_subtitle.exists())
                self.assertEqual(video_app.render_state["status"], "idle")

                output.write_bytes(b"render in progress")
                video_app.render_state["status"] = "running"
                response = self.client.delete("/video")
                self.assertEqual(response.status_code, 409)
                self.assertTrue(output.exists())
        video_app.render_state["status"] = "idle"

    def test_generated_video_streams_and_downloads_as_mp4(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            with patch.object(video_app, "ROOT", root), patch.object(
                video_app, "USERS_ROOT", root / "users"
            ):
                output = video_app.user_root() / "output" / "prototipo_reconhecimento.mp4"
                output.write_bytes(b"test-mp4")
                subtitle = output.with_suffix(".srt")
                subtitle.write_text(
                    "1\n00:00:00,000 --> 00:00:01,000\nTeste.\n",
                    encoding="utf-8",
                )

                stream = self.client.get("/video")
                download = self.client.get("/video?download=true")
                subtitle_download = self.client.get("/subtitles")
                try:
                    self.assertEqual(stream.status_code, 200)
                    self.assertEqual(stream.mimetype, "video/mp4")
                    self.assertNotIn("attachment", stream.headers.get("Content-Disposition", ""))
                    self.assertEqual(download.status_code, 200)
                    self.assertEqual(download.data, b"test-mp4")
                    self.assertIn("attachment", download.headers["Content-Disposition"])
                    self.assertIn("sister-studio-video.mp4", download.headers["Content-Disposition"])
                    self.assertEqual(subtitle_download.status_code, 200)
                    self.assertIn(
                        "sister-studio-video.srt",
                        subtitle_download.headers["Content-Disposition"],
                    )
                finally:
                    stream.close()
                    download.close()
                    subtitle_download.close()

    def test_selected_video_encoder_is_really_usable(self) -> None:
        label, options = select_video_encoder()
        self.assertTrue(label)
        self.assertTrue(encoder_works(options))


if __name__ == "__main__":
    unittest.main()


class VideoCatalogTests(unittest.TestCase):
    def setUp(self):
        app.config.update(TESTING=True)
        self.client = app.test_client()
        tests_root = Path(__file__).resolve().parents[3] / 'var/tests'
        tests_root.mkdir(parents=True, exist_ok=True)
        self.temporary = tempfile.TemporaryDirectory(dir=tests_root)
        self.addCleanup(self.temporary.cleanup)
        root = Path(self.temporary.name)
        (root / 'users').mkdir()
        self.patches = [patch.object(video_app, 'ROOT', root),
                        patch.object(video_app, 'USERS_ROOT', root / 'users'),
                        patch.object(video_app, 'render_states', {})]
        for change in self.patches:
            change.start()
            self.addCleanup(change.stop)

    def test_independent_tabs_save_to_their_own_project(self):
        first = self.client.post('/api/projects', json={'title':'Primeiro'}).get_json()
        second = self.client.post('/api/projects', json={'title':'Segundo'}).get_json()
        headers = {'X-Studio-Project':first['id']}
        loaded = self.client.get('/api/project', headers=headers).get_json()
        self.assertEqual(loaded['_studio_project_id'], first['id'])
        loaded['format']['width'] = 1280
        saved = self.client.put('/api/project', headers=headers, json=loaded)
        self.assertEqual(saved.status_code, 200)
        self.assertEqual(self.client.get('/api/project', headers=headers).get_json()['format']['width'],1280)
        self.assertEqual(self.client.get('/api/project',headers={'X-Studio-Project':second['id']}).get_json()['format']['width'],1920)
        records = self.client.get('/api/projects').get_json()['records']
        record = next(value for value in records if value['id']==first['id'])
        renamed = self.client.patch('/api/projects/'+first['id'],json={'title':'Editado','version':record['version']})
        self.assertEqual(renamed.status_code,200)
        conflict = self.client.patch('/api/projects/'+first['id'],json={'title':'Obsoleto','version':record['version']})
        self.assertEqual(conflict.status_code,409)
        self.assertEqual(self.client.post('/api/projects',json={'title':'Externo'},headers={'Origin':'https://example.invalid'}).status_code,403)

    def test_catalog_refuses_switch_while_rendering_and_pins_render_project(self):
        first = self.client.post('/api/projects',json={'title':'Primeiro'}).get_json()
        self.client.post('/api/projects',json={'title':'Segundo'})
        headers = {'X-Studio-Project':first['id']}
        with patch.object(video_app, 'validate_config'), patch.object(video_app.threading, 'Thread') as thread:
            response = self.client.post('/api/render', headers=headers, json={})
            self.assertEqual(response.status_code,202)
            self.assertEqual(thread.call_args.kwargs['args'][-1],first['id'])
        self.assertEqual(self.client.post('/api/projects',json={'title':'Não iniciar'}).status_code,409)
