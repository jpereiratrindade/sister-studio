from __future__ import annotations

import io
import json
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "packages/animation/tests"))
from test_animation_pipeline import build_synthetic_sisvideo  # noqa: E402

import app as video_app
from app import app


class AnimationAppTests(unittest.TestCase):
    def setUp(self) -> None:
        app.config.update(TESTING=True)
        self.client = app.test_client()
        tests_root = ROOT / "var/tests"
        tests_root.mkdir(parents=True, exist_ok=True)
        self.temporary = tempfile.TemporaryDirectory(dir=tests_root)
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        (self.root / "users").mkdir()
        self.patches = [
            patch.object(video_app, "ROOT", self.root),
            patch.object(video_app, "USERS_ROOT", self.root / "users"),
            patch.object(video_app, "render_states", {}),
            patch.object(video_app, "active_animation_procs", {}),
            patch.object(video_app, "active_animation_owners", {}),
        ]
        for change in self.patches:
            change.start()
            self.addCleanup(change.stop)

    def _poll_job(self, job_id: str, timeout: float = 90.0) -> dict:
        deadline = time.time() + timeout
        while time.time() < deadline:
            res = self.client.get(f"/api/animation/jobs/{job_id}")
            self.assertEqual(res.status_code, 200)
            data = res.get_json()
            if data["status"] != "running":
                return data
            time.sleep(0.25)
        self.fail(f"Animation job {job_id} timed out")

    def test_health_page_import_edit_preview_render_and_isolation(self) -> None:
        # 1. Health & page
        health = self.client.get("/api/health").get_json()
        self.assertIn("animation", health)
        self.assertTrue(health["animation"]["available"])
        self.assertEqual(health["animation"]["public_path"], "/animation")

        page = self.client.get("/animation")
        self.assertEqual(page.status_code, 200)
        self.assertIn("Animation Studio", page.get_data(as_text=True))

        # 2. Origin check blocks foreign POST
        pkg = self.root / "sample.sisvideo"
        build_synthetic_sisvideo(pkg, with_audio=True)
        pkg_bytes = pkg.read_bytes()
        bad_origin = self.client.post(
            "/api/animation/import",
            headers={"Origin": "https://evil.invalid"},
            data={"file": (io.BytesIO(pkg_bytes), "sample.sisvideo")},
        )
        self.assertEqual(bad_origin.status_code, 403)

        # 3. Import valid .sisvideo
        imp = self.client.post(
            "/api/animation/import",
            data={"file": (io.BytesIO(pkg_bytes), "sample.sisvideo")},
        )
        self.assertEqual(imp.status_code, 201, imp.get_data(as_text=True))
        proj = imp.get_json()
        proj_id = proj["record"]["id"]

        # 4. Duplicate import returns 409; explicit allow_duplicate succeeds
        dup_rej = self.client.post(
            "/api/animation/import",
            data={"file": (io.BytesIO(pkg_bytes), "sample.sisvideo")},
        )
        self.assertEqual(dup_rej.status_code, 409)
        self.assertEqual(dup_rej.get_json()["code"], "duplicate_package")

        dup_ok = self.client.post(
            "/api/animation/import",
            data={"file": (io.BytesIO(pkg_bytes), "sample.sisvideo"), "allow_duplicate": "true"},
        )
        self.assertEqual(dup_ok.status_code, 201)
        dup_id = dup_ok.get_json()["record"]["id"]

        # 5. Video catalog /api/projects excludes animation projects; animation list excludes video
        video_list = self.client.get("/api/projects").get_json()["records"]
        self.assertTrue(all(r.get("kind", "video") != "animation" for r in video_list))
        anim_list = self.client.get("/api/animation/projects").get_json()["records"]
        self.assertEqual({r["id"] for r in anim_list}, {proj_id, dup_id})

        # Video route targeting an animation project is rejected cleanly
        wrong_kind = self.client.get("/api/project", headers={"X-Studio-Project": proj_id})
        self.assertEqual(wrong_kind.status_code, 400)

        # 6. Asset serving
        asset_resp = self.client.get(f"/api/animation/projects/{proj_id}/assets/bg")
        self.assertEqual(asset_resp.status_code, 200)
        self.assertEqual(asset_resp.mimetype, "image/png")
        asset_resp.close()

        # 7. PATCH revision + 409 stale version conflict
        manifest = proj["manifest"]
        manifest["title"] = "Pampa Editada"
        patched = self.client.patch(
            f"/api/animation/projects/{proj_id}",
            json={"version": proj["record"]["version"], "manifest": manifest},
        )
        self.assertEqual(patched.status_code, 200)
        self.assertEqual(patched.get_json()["record"]["revision"], 2)

        stale = self.client.patch(
            f"/api/animation/projects/{proj_id}",
            json={"version": proj["record"]["version"], "manifest": manifest},
        )
        self.assertEqual(stale.status_code, 409)

        # 8. Preview render + mutual exclusion while running + output streaming
        prev_start = self.client.post(f"/api/animation/projects/{proj_id}/preview", json={})
        self.assertEqual(prev_start.status_code, 202)
        job_id = prev_start.get_json()["job_id"]

        # Mutating either section is blocked while this job owns the renderer.
        blocked = self.client.post(f"/api/animation/projects/{proj_id}/duplicate", json={"title": "Busy"})
        self.assertEqual(blocked.status_code, 409)
        blocked_render = self.client.post(f"/api/animation/projects/{proj_id}/render", json={})
        self.assertEqual(blocked_render.status_code, 409)
        blocked_legacy = self.client.post("/api/render", json={})
        self.assertEqual(blocked_legacy.status_code, 409)
        # Recreated adapter memory must still respect the live persisted CLI job.
        with patch.object(video_app, "active_animation_owners", {}):
            restarted_legacy = self.client.post("/api/render", json={})
            self.assertEqual(restarted_legacy.status_code, 409)
        prev_state = self._poll_job(job_id)
        self.assertEqual(prev_state["status"], "done", prev_state)
        self.assertEqual(prev_state["report"]["width"], 480)
        self.assertEqual(prev_state["report"]["height"], 270)

        out_prev = self.client.get(f"/api/animation/projects/{proj_id}/output?kind=preview")
        self.assertEqual(out_prev.status_code, 200)
        self.assertEqual(out_prev.mimetype, "video/mp4")
        self.assertIn("no-store", out_prev.headers.get("Cache-Control", ""))
        out_prev.close()

        rep_prev = self.client.get(f"/api/animation/projects/{proj_id}/output?kind=preview&format=report")
        self.assertEqual(rep_prev.status_code, 200)
        self.assertEqual(rep_prev.get_json()["frames"], 288)
        self.assertNotIn("media_provenance", rep_prev.get_json())
        self.assertEqual(rep_prev.get_json()["revision"], 2)
        rep_prev.close()

        # 9. Duplicate & delete via animation routes
        dup2 = self.client.post(f"/api/animation/projects/{proj_id}/duplicate", json={"title": "Cópia UI"})
        self.assertEqual(dup2.status_code, 200)
        dup2_data = dup2.get_json()
        self.assertEqual(dup2_data["kind"], "animation")

        deleted = self.client.delete(
            f"/api/animation/projects/{dup2_data['id']}",
            json={"version": dup2_data["version"]},
        )
        self.assertEqual(deleted.status_code, 200)

    def test_mutual_exclusion_cancel_and_dead_pid_recovery(self) -> None:
        pkg = self.root / "sample.sisvideo"
        build_synthetic_sisvideo(pkg, with_audio=False)
        imp = self.client.post(
            "/api/animation/import",
            data={"file": (io.BytesIO(pkg.read_bytes()), "sample.sisvideo")},
        )
        self.assertEqual(imp.status_code, 201)
        proj_id = imp.get_json()["record"]["id"]

        # Simulate active legacy video render -> animation render must return 409
        with video_app.state_lock:
            video_app.user_render_state()["status"] = "running"
        blocked = self.client.post(f"/api/animation/projects/{proj_id}/render", json={})
        self.assertEqual(blocked.status_code, 409)
        with video_app.state_lock:
            video_app.user_render_state()["status"] = "idle"

        # Start animation render and cancel immediately
        started = self.client.post(f"/api/animation/projects/{proj_id}/render", json={})
        self.assertEqual(started.status_code, 202)
        job_id = started.get_json()["job_id"]
        # Cancel must succeed even while render is running
        cancelled = self.client.post(f"/api/animation/jobs/{job_id}/cancel")
        self.assertEqual(cancelled.status_code, 200)
        final_state = self._poll_job(job_id)
        self.assertIn(final_state["status"], {"cancelled", "done"})

        # Dead-PID recovery: create stale running job with dead PID and leftover work dir
        owner_id = "00000000-0000-4000-8000-000000000001"
        dead_job_id = "a" * 32
        jobs_dir = video_app.animation_jobs_dir(owner_id)
        (jobs_dir / f"{dead_job_id}.json").write_text(
            json.dumps({
                "job_id": dead_job_id,
                "project_id": proj_id,
                "mode": "final",
                "status": "running",
                "pid": 99999999,
            }),
            encoding="utf-8",
        )
        leftover_work = self.root / "users" / owner_id / "projects" / proj_id / "animation/work/stale"
        leftover_work.mkdir(parents=True, exist_ok=True)
        (leftover_work / "junk.tmp").write_text("leftover", encoding="utf-8")

        recovered = self.client.get(f"/api/animation/jobs/{dead_job_id}")
        self.assertEqual(recovered.status_code, 200)
        self.assertEqual(recovered.get_json()["status"], "interrupted")
        self.assertFalse(leftover_work.exists())


if __name__ == "__main__":
    unittest.main()
