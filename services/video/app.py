#!/usr/bin/env python3
"""Interface web local para configurar e renderizar o projeto de vídeo."""

from __future__ import annotations

import json
import os
import secrets
import shutil
import subprocess
import sys
import threading
import time
import re
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "packages/media/python"))
import sister_media

from typing import Any

from flask import Flask, g, has_request_context, jsonify, render_template, request, send_file
from werkzeug.local import LocalProxy

from gerar_video import parse_srt_duration, validate_config


CODE_ROOT = Path(__file__).resolve().parent
ROOT = Path(os.getenv("SISTER_VIDEO_DATA_DIR", CODE_ROOT.parents[1] / "var" / "video")).resolve()
ROOT.mkdir(parents=True, exist_ok=True)
USERS_ROOT = ROOT / "users"
USERS_ROOT.mkdir(exist_ok=True)
USER_ID_PATTERN = re.compile(r"^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$")
SUPPORTED_AUDIO_EXTENSIONS = {".wav", ".ogg", ".oga", ".flac", ".mp3", ".m4a", ".aac"}

app = Flask(__name__)
app.config["MAX_CONTENT_LENGTH"] = 200 * 1024 * 1024

state_lock = threading.Lock()
project_lock = threading.RLock()
workspace_init_lock = threading.Lock()
render_states: dict[str, dict[str, Any]] = {}


def current_user_id() -> str:
    if not has_request_context():
        return "00000000-0000-4000-8000-000000000001" if app.testing else ""
    if not app.testing:
        local_user = os.getenv("SISTER_STUDIO_LOCAL_USER_ID", "").lower()
        return local_user if USER_ID_PATTERN.fullmatch(local_user) else ""
    value = request.headers.get("X-Sister-User-Id", "").lower()
    if app.testing and not value:
        return "00000000-0000-4000-8000-000000000001"
    if not USER_ID_PATTERN.fullmatch(value):
        return ""
    return value


def base_user_root() -> Path:
    path = USERS_ROOT / current_user_id()
    with workspace_init_lock:
        path.mkdir(parents=True, exist_ok=True)
        (path / "assets").mkdir(exist_ok=True)
        (path / "output").mkdir(exist_ok=True)
        project = path / "project.json"
        if not project.exists():
            legacy_project = ROOT / "project.json"
            legacy_owner = ROOT / ".legacy-workspace-owner"
            if legacy_project.is_file() and not legacy_owner.exists():
                shutil.copyfile(legacy_project, project)
                for directory in ("assets", "output"):
                    legacy_directory = ROOT / directory
                    if legacy_directory.is_dir():
                        shutil.copytree(legacy_directory, path / directory, dirs_exist_ok=True)
                legacy_owner.write_text(current_user_id() + "\n", encoding="utf-8")
            else:
                shutil.copyfile(CODE_ROOT / "project.example.json", project)
    return path


VIDEO_RECORDS = CODE_ROOT.parents[1] / "apps/audio/build/sister_video_records"
ANIMATION_CLI = Path(
    os.getenv("SISTER_ANIMATION_CLI", str(CODE_ROOT.parents[1] / "apps/audio/build/sister_animation"))
)
ANIMATION_MAX_UPLOAD_BYTES = 150 * 1024 * 1024
HEX32_PATTERN = re.compile(r"^[0-9a-f]{32}$")
ASSET_ID_PATTERN = re.compile(r"^[A-Za-z0-9._-]{1,64}$")
animation_jobs_lock = threading.Lock()
active_animation_procs: dict[str, subprocess.Popen[str]] = {}
active_animation_owners: dict[str, str] = {}


class RecordError(RuntimeError):
    def __init__(self, data):
        super().__init__(data.get("error", "Catálogo indisponível."))
        self.status = data.get("status", 503)


@app.errorhandler(RecordError)
def record_error(error):
    return jsonify(error=str(error)), error.status


def video_records(action, record_id=None, payload=None):
    command = [str(VIDEO_RECORDS), str(USERS_ROOT), current_user_id(), action]
    if record_id is not None:
        command.append(record_id)
    try:
        result = subprocess.run(command, input=json.dumps(payload or {}), capture_output=True,
                                text=True, timeout=120)
        data = json.loads(result.stdout)
    except (OSError, subprocess.TimeoutExpired, ValueError):
        return {"error":"Catálogo temporariamente indisponível.","status":503}, 1
    return data, result.returncode


def user_root() -> Path:
    if has_request_context() and hasattr(g, "video_workspace"):
        return g.video_workspace
    legacy = base_user_root()
    if not VIDEO_RECORDS.is_file():
        return legacy
    selected = (request.headers.get("X-Studio-Project") or request.args.get("project")) if has_request_context() else None
    data, failed = video_records("resolve", selected)
    if failed:
        raise RecordError(data)
    if has_request_context():
        if data.get("kind", "video") != "video":
            raise RecordError({"error": "O projeto selecionado pertence ao Animation Studio.", "status": 400})
        g.video_workspace = Path(data["workspace"])
        g.video_record_id = data["id"]
    return Path(data["workspace"])


def user_render_state() -> dict[str, Any]:
    return render_states.setdefault(
        current_user_id(),
        {
            "status": "idle",
            "message": "Pronto para renderizar",
            "log": [],
            "started_at": None,
            "finished_at": None,
            "returncode": None,
        },
    )


PROJECT_FILE = LocalProxy(lambda: user_root() / "project.json")
OUTPUT_FILE = LocalProxy(lambda: user_root() / "output" / "prototipo_reconhecimento.mp4")
OUTPUT_SUBTITLE_FILE = LocalProxy(
    lambda: user_root() / "output" / "prototipo_reconhecimento.srt"
)
ASSETS_DIR = LocalProxy(lambda: user_root() / "assets")
render_state = LocalProxy(user_render_state)


def animation_jobs_dir(owner_id: str) -> Path:
    path = USERS_ROOT / owner_id / ".animation-jobs"
    path.mkdir(parents=True, exist_ok=True)
    os.chmod(path, 0o700)
    return path


def _write_private_json(path: Path, payload: dict[str, Any]) -> None:
    tmp = path.with_name(f"{path.name}.{os.getpid()}.{threading.get_ident()}.tmp")
    fd = os.open(tmp, os.O_CREAT | os.O_EXCL | os.O_WRONLY | os.O_NOFOLLOW, 0o600)
    try:
        os.write(fd, (json.dumps(payload, ensure_ascii=False, indent=2) + "\n").encode("utf-8"))
    finally:
        os.close(fd)
    os.replace(tmp, path)


def _public_animation_report(report: dict[str, Any]) -> dict[str, Any]:
    allowed = {
        "schema", "mode", "backend", "width", "height", "fps", "frames",
        "duration_seconds", "raw_frames_sha256", "output_sha256", "output_bytes",
        "encoder", "codec", "container", "device", "audio", "project_id", "revision",
        "package_sha256", "canonical_manifest_sha256",
    }
    return {key: value for key, value in report.items() if key in allowed}


def _public_animation_project(data: dict[str, Any]) -> dict[str, Any]:
    if "reports" in data:
        data["reports"] = {key: _public_animation_report(value) for key, value in data["reports"].items()}
    return data


def _sanitize_job(job: dict[str, Any]) -> dict[str, Any]:
    allowed = (
        "job_id",
        "project_id",
        "mode",
        "status",
        "phase",
        "current_frame",
        "total_frames",
        "progress",
        "revision",
        "started_at",
        "finished_at",
        "error",
        "code",
        "report",
    )
    out = {k: job[k] for k in allowed if k in job}
    if isinstance(out.get("report"), dict):
        out["report"] = _public_animation_report(out["report"])
    return out


def reconcile_animation_jobs(owner_id: str) -> list[dict[str, Any]]:
    if not ANIMATION_CLI.is_file():
        return []
    data, failed = animation_cli(["jobs", str(USERS_ROOT), owner_id])
    if failed:
        raise RecordError(data)
    return data


def owner_render_busy(owner_id: str) -> bool:
    with state_lock:
        if render_states.get(owner_id, {}).get("status") == "running":
            return True
    with animation_jobs_lock:
        if any(o == owner_id for o in active_animation_owners.values()):
            return True
    # A CLI child may survive a web-adapter restart; ask its C++ coordinator.
    if ANIMATION_CLI.is_file() and (USERS_ROOT / owner_id).is_dir():
        jobs, failed = animation_cli(["jobs", str(USERS_ROOT), owner_id])
        if failed:
            raise RecordError(jobs)
        return any(job.get("status") == "running" for job in jobs)
    return False


def animation_cli(args: list[str], payload: dict[str, Any] | None = None, timeout: int = 180) -> tuple[dict[str, Any], int]:
    if not ANIMATION_CLI.is_file():
        return {"error": "Motor de animação indisponível. Compile sister_animation.", "status": 503}, 1
    command = [str(ANIMATION_CLI), *args]
    try:
        result = subprocess.run(
            command,
            input=json.dumps(payload) if payload is not None else None,
            capture_output=True,
            text=True,
            timeout=timeout,
        )
        data = json.loads(result.stdout) if result.stdout.strip() else {"error": "Resposta vazia do motor.", "status": 503}
    except (OSError, subprocess.TimeoutExpired, ValueError):
        return {"error": "Falha ao executar o motor de animação.", "status": 503}, 1
    return data, result.returncode


@app.before_request
def require_local_workspace():
    if request.path == "/api/health":
        return None
    owner_id = current_user_id()
    if not owner_id:
        return jsonify(error="Workspace local do Sister-Studio não configurado."), 503
    # Adapter synchronization: do not copy/delete a catalog while uploads or saves
    # are writing its files. RLock permits the existing load/save helpers.
    if request.method not in ("GET", "HEAD", "OPTIONS"):
        project_lock.acquire()
        g.project_mutation_lock = True
        is_cancel = request.path.startswith("/api/animation/jobs/") and request.path.endswith("/cancel")
        if not is_cancel and owner_render_busy(owner_id):
            return jsonify(error="Aguarde a renderização terminar antes de alterar arquivos ou projetos."), 409
    return None


@app.teardown_request
def release_project_mutation_lock(_error):
    if getattr(g, "project_mutation_lock", False):
        g.project_mutation_lock = False
        project_lock.release()


def load_project() -> dict[str, Any]:
    with project_lock:
        return json.loads(PROJECT_FILE.read_text(encoding="utf-8"))


def save_project(config: dict[str, Any]) -> None:
    with project_lock:
        if VIDEO_RECORDS.is_file():
            workspace = user_root()
            record_id = g.video_record_id if has_request_context() else ("legacy" if workspace == base_user_root() else workspace.name)
            data, failed = video_records("save", record_id, config)
            if failed:
                raise RecordError(data)
            return
        PROJECT_FILE.write_text(
            json.dumps(config, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
        )


def snapshot() -> dict[str, Any]:
    with state_lock:
        data = dict(render_state)
        data["log"] = render_state["log"][-100:]
    data["video_ready"] = OUTPUT_FILE.is_file() and data["status"] in {"idle", "done"}
    data["video_mtime"] = OUTPUT_FILE.stat().st_mtime if OUTPUT_FILE.is_file() else None
    data["output_subtitle_ready"] = (
        data["video_ready"] and OUTPUT_SUBTITLE_FILE.is_file()
    )
    config = load_project()
    workspace = user_root()
    project_query = "project=" + getattr(g, "video_record_id", "legacy") if has_request_context() else "project=legacy"
    audio_config = config.get("audio", {})
    data["audio"] = {}
    for kind in ("narration", "music"):
        path = (workspace / str(audio_config.get(kind, ""))).resolve()
        selected = workspace in path.parents and path.is_file()
        data["audio"][kind] = {
            "selected": selected,
            "name": audio_config.get(f"{kind}_name") or (path.name if selected else None),
            "url": f"/api/audio/{kind}?v={path.stat().st_mtime_ns}&{project_query}" if selected else None,
        }
    subtitle_config = config.get("subtitles", {})
    subtitle_path = (workspace / str(subtitle_config.get("file", ""))).resolve()
    subtitle_selected = workspace in subtitle_path.parents and subtitle_path.is_file()
    data["subtitle"] = {
        "selected": subtitle_selected,
        "name": subtitle_config.get("original_name") or (subtitle_path.name if subtitle_selected else None),
        "url": f"/api/subtitles?{project_query}" if subtitle_selected else None,
        "source": "external" if subtitle_selected else "cards",
    }
    return data


def render_worker(user_id: str, preview: bool, subtitles: bool, enhanced: bool, project_id=None) -> None:
    headers = {"X-Sister-User-Id": user_id}
    if project_id:
        headers["X-Studio-Project"] = project_id
    with app.test_request_context(headers=headers):
        _render_worker(preview, subtitles, enhanced)


def _render_worker(preview: bool, subtitles: bool, enhanced: bool) -> None:
    command = [
        sys.executable,
        "-u",
        str(CODE_ROOT / "gerar_video.py"),
        "--project",
        str(PROJECT_FILE),
        "--output",
        str(OUTPUT_FILE),
    ]
    if preview:
        command.append("--preview")
    if not subtitles:
        command.append("--no-subtitles")
    if enhanced:
        command.append("--enhanced")

    with state_lock:
        render_state.update(
            status="running",
            message="Preparando as cenas…",
            log=[],
            started_at=time.time(),
            finished_at=None,
            returncode=None,
        )

    try:
        process = subprocess.Popen(
            command,
            cwd=CODE_ROOT,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            bufsize=1,
        )
        assert process.stdout is not None
        for raw_line in process.stdout:
            line = raw_line.strip()
            if not line:
                continue
            with state_lock:
                render_state["log"].append(line)
                if len(render_state["log"]) > 300:
                    del render_state["log"][:100]
                if line.startswith("Codificador de vídeo:"):
                    render_state["message"] = line
                elif line.startswith("Cena "):
                    render_state["message"] = line
                elif line.startswith("Legendas externas:"):
                    render_state["message"] = "Aplicando legendas e áudio…"
                elif line.startswith("Vídeo criado:"):
                    render_state["message"] = "Finalizando o arquivo…"
        returncode = process.wait()
        with state_lock:
            render_state["returncode"] = returncode
            render_state["finished_at"] = time.time()
            if returncode == 0:
                render_state["status"] = "done"
                render_state["message"] = "Vídeo pronto!"
            else:
                render_state["status"] = "error"
                render_state["message"] = "O render falhou. Consulte o log."
    except Exception as exc:  # pragma: no cover - proteção do processo web
        with state_lock:
            render_state.update(
                status="error",
                message=f"Falha ao iniciar o render: {exc}",
                finished_at=time.time(),
                returncode=-1,
            )


@app.get("/")
def index():
    return render_template("index.html")


@app.get("/api/health")
def health():
    return jsonify(
        status="ok",
        service="sister-video",
        version="0.3.0-alpha.10",
        public_path="/",
        audio_imports=sorted(extension.lstrip(".") for extension in SUPPORTED_AUDIO_EXTENSIONS),
        audio_internal="wav-pcm-s16le-44100-stereo",
        subtitle_exports=["mp4-mov_text", "srt"],
        subtitle_language="por",
        video_profiles=[
            {"id": "standard", "available": True},
            {
                "id": "enhanced",
                "available": True,
                "experimental": True,
                "pipeline": ["denoise", "sharpen", "motion_interpolation"],
            },
        ],
        animation={
            "available": ANIMATION_CLI.is_file(),
            "public_path": "/animation",
            "schema": "sister.animation/1.0",
            "package_extension": ".sisvideo",
        },
    )


@app.get("/api/project")
def get_project():
    config = load_project()
    config["_studio_project_id"] = getattr(g, "video_record_id", "legacy")
    return jsonify(config)


@app.route("/api/projects", methods=["GET", "POST"])
@app.route("/api/projects/<record_id>", methods=["PATCH", "DELETE"])
@app.post("/api/projects/<record_id>/<action>")
def manage_video_records(record_id=None, action=None):
    base_user_root()
    if not VIDEO_RECORDS.is_file():
        return jsonify(error="Catálogo indisponível. Compile sister_video_records."), 503
    if request.method != "GET" and request.headers.get("Origin") not in (None, request.host_url.rstrip("/")):
        return jsonify(error="Origem não permitida."), 403
    if request.method == "GET":
        data, failed = video_records("list")
        if not failed and isinstance(data, dict):
            data["records"] = [r for r in data.get("records", []) if r.get("kind", "video") != "animation"]
        return jsonify(data), data.get("status", 503) if failed else 200
    operation = {"PATCH":"rename", "DELETE":"delete"}.get(request.method, action or "create")
    if operation not in ("create", "open", "rename", "duplicate", "delete"):
        return jsonify(error="Ação inválida."), 400
    if owner_render_busy(current_user_id()):
        return jsonify(error="Aguarde o render terminar antes de trocar ou alterar projetos."), 409
    with state_lock:
        if render_state["status"] == "running":
            return jsonify(error="Aguarde o render terminar antes de trocar ou alterar projetos."), 409
        data, failed = video_records(operation, record_id, request.get_json(silent=True))
        if not failed and operation in ("create", "open", "duplicate", "delete"):
            render_state.update(status="idle", message="Projeto pronto para edição", log=[])
    return jsonify(data), data.get("status", 503) if failed else 200


@app.put("/api/project")
def update_project():
    config = request.get_json(silent=True)
    if not isinstance(config, dict):
        return jsonify(error="Configuração inválida."), 400
    try:
        if config.get("scenes") != []:
            validate_config(config, user_root())
    except (ValueError, FileNotFoundError, TypeError, KeyError) as exc:
        return jsonify(error=str(exc)), 400
    save_project(config)
    return jsonify(ok=True)


@app.get("/api/status")
def get_status():
    return jsonify(snapshot())


@app.post("/api/render")
def start_render():
    options = request.get_json(silent=True) or {}
    try:
        validate_config(load_project(), user_root())
    except (ValueError, FileNotFoundError, TypeError, KeyError) as exc:
        return jsonify(error=str(exc)), 400

    if owner_render_busy(current_user_id()):
        return jsonify(error="Já existe um render em andamento."), 409
    with state_lock:
        if render_state["status"] == "running":
            return jsonify(error="Já existe um render em andamento."), 409
        render_state["status"] = "running"
        render_state["message"] = "Iniciando o render…"

    thread = threading.Thread(
        target=render_worker,
        args=(
            current_user_id(),
            bool(options.get("preview")),
            bool(options.get("subtitles", True)),
            bool(options.get("enhanced")),
            getattr(g, "video_record_id", "legacy"),
        ),
        daemon=True,
    )
    thread.start()
    return jsonify(ok=True), 202


@app.post("/api/audio/<kind>")
def upload_audio(kind: str):
    names = {"narration": "narracao.wav", "music": "trilha.wav"}
    if kind not in names:
        return jsonify(error="Tipo de áudio inválido."), 404
    uploaded = request.files.get("file")
    if uploaded is None or not uploaded.filename:
        return jsonify(error="Selecione um arquivo de áudio."), 400
    source_extension = Path(uploaded.filename).suffix.lower()
    if source_extension not in SUPPORTED_AUDIO_EXTENSIONS:
        return jsonify(error="Use WAV, OGG, FLAC, MP3, M4A ou AAC."), 400
    ASSETS_DIR.mkdir(exist_ok=True)
    temporary_source = ASSETS_DIR / f".{kind}.{time.time_ns()}{source_extension}"
    temporary_wav = ASSETS_DIR / f".{kind}.{time.time_ns()}.wav"
    destination = ASSETS_DIR / names[kind]
    uploaded.save(temporary_source)
    try:
        probe = subprocess.run(
            [
                sister_media.executable("ffprobe"), "-v", "error", "-select_streams", "a:0",
                "-show_entries", "stream=codec_name,sample_rate,channels",
                "-of", "json", str(temporary_source),
            ],
            check=True,
            capture_output=True,
            text=True,
        )
        streams = json.loads(probe.stdout).get("streams", [])
        if not streams:
            raise ValueError("O arquivo não contém uma faixa de áudio válida.")
        subprocess.run(
            [
                sister_media.executable("ffmpeg"), "-hide_banner", "-loglevel", "error", "-y",
                "-i", str(temporary_source), "-map", "0:a:0", "-vn",
                "-ar", "44100", "-ac", "2", "-c:a", "pcm_s16le", str(temporary_wav),
            ],
            check=True,
            capture_output=True,
            text=True,
        )
        temporary_wav.replace(destination)
    except (subprocess.CalledProcessError, json.JSONDecodeError, ValueError) as exc:
        if isinstance(exc, ValueError):
            message = str(exc)
        else:
            message = "O arquivo não pôde ser validado ou convertido pelo FFmpeg."
        return jsonify(error=message), 400
    finally:
        temporary_source.unlink(missing_ok=True)
        temporary_wav.unlink(missing_ok=True)
    config = load_project()
    config.setdefault("audio", {})[kind] = f"assets/{names[kind]}"
    config["audio"][f"{kind}_name"] = Path(uploaded.filename).name
    config["audio"][f"{kind}_source_format"] = source_extension.lstrip(".")
    save_project(config)
    return jsonify(
        ok=True,
        name=Path(uploaded.filename).name,
        source_format=source_extension.lstrip("."),
        internal_format="wav",
        path=f"assets/{names[kind]}",
    )


@app.get("/api/audio/<kind>")
def get_audio(kind: str):
    if kind not in {"narration", "music"}:
        return jsonify(error="Tipo de áudio inválido."), 404
    config = load_project()
    workspace = user_root()
    path = (workspace / str(config.get("audio", {}).get(kind, ""))).resolve()
    if workspace not in path.parents or not path.is_file():
        return jsonify(error="Áudio não encontrado."), 404
    return send_file(path, conditional=True)


@app.delete("/api/audio/<kind>")
def delete_audio(kind: str):
    if kind not in {"narration", "music"}:
        return jsonify(error="Tipo de áudio inválido."), 404
    config = load_project()
    audio_config = config.setdefault("audio", {})
    path = (user_root() / str(audio_config.get(kind, ""))).resolve()
    if (ASSETS_DIR.resolve() == path.parent or ASSETS_DIR.resolve() in path.parents) and path.is_file():
        path.unlink()
    audio_config[kind] = ""
    audio_config.pop(f"{kind}_name", None)
    audio_config.pop(f"{kind}_source_format", None)
    save_project(config)
    return jsonify(ok=True)


@app.post("/api/subtitles")
def upload_subtitles():
    uploaded = request.files.get("file")
    if uploaded is None or not uploaded.filename:
        return jsonify(error="Selecione um arquivo SRT."), 400
    if Path(uploaded.filename).suffix.lower() != ".srt":
        return jsonify(error="Use um arquivo com extensão .srt."), 400
    raw = uploaded.stream.read(5 * 1024 * 1024 + 1)
    if len(raw) > 5 * 1024 * 1024:
        return jsonify(error="O SRT deve ter no máximo 5 MB."), 400
    try:
        content = raw.decode("utf-8-sig")
    except UnicodeDecodeError:
        return jsonify(error="O SRT precisa estar codificado em UTF-8."), 400
    try:
        duration = parse_srt_duration(content)
    except ValueError as exc:
        return jsonify(error=str(exc)), 400

    destination = ASSETS_DIR / "legendas.srt"
    destination.write_text(content, encoding="utf-8")
    config = load_project()
    subtitle_config = config.setdefault("subtitles", {})
    subtitle_config["file"] = destination.relative_to(user_root()).as_posix()
    subtitle_config["original_name"] = Path(uploaded.filename).name
    subtitle_config["enabled"] = True
    save_project(config)
    return jsonify(
        ok=True,
        name=Path(uploaded.filename).name,
        path=destination.relative_to(user_root()).as_posix(),
        duration=duration,
    )


@app.get("/api/subtitles")
def get_subtitles():
    config = load_project()
    workspace = user_root()
    path = (workspace / str(config.get("subtitles", {}).get("file", ""))).resolve()
    if workspace not in path.parents or not path.is_file():
        return jsonify(error="SRT não encontrado."), 404
    return send_file(path, mimetype="application/x-subrip", conditional=True)


@app.delete("/api/subtitles")
def delete_subtitles():
    config = load_project()
    subtitle_config = config.setdefault("subtitles", {})
    path = (user_root() / str(subtitle_config.get("file", ""))).resolve()
    if (ASSETS_DIR.resolve() == path.parent or ASSETS_DIR.resolve() in path.parents) and path.is_file():
        path.unlink()
    subtitle_config.pop("file", None)
    subtitle_config.pop("original_name", None)
    save_project(config)
    return jsonify(ok=True, source="cards")


def scene_image(index: int) -> tuple[dict[str, Any], dict[str, Any], Path]:
    config = load_project()
    scenes = config.get("scenes", [])
    if index < 0 or index >= len(scenes):
        raise IndexError("Cena não encontrada.")
    scene = scenes[index]
    workspace = user_root()
    path = (workspace / str(scene.get("image", ""))).resolve()
    if workspace not in path.parents or not path.is_file():
        raise FileNotFoundError("Imagem da cena não encontrada.")
    return config, scene, path


def store_scene_image(uploaded: Any, stem: str) -> tuple[Path, int, int]:
    """Valida a imagem pelo conteúdo e a move para a pasta de uploads."""
    if uploaded is None or not uploaded.filename:
        raise ValueError("Selecione uma imagem.")
    if Path(uploaded.filename).suffix.lower() not in {".png", ".jpg", ".jpeg", ".webp"}:
        raise ValueError("Use uma imagem PNG, JPG ou WebP.")

    upload_dir = ASSETS_DIR / "uploads"
    upload_dir.mkdir(parents=True, exist_ok=True)
    temporary = upload_dir / f".{stem}.{time.time_ns()}.upload"
    uploaded.save(temporary)
    try:
        probe = subprocess.run(
            [
                sister_media.executable("ffprobe"), "-v", "error", "-select_streams", "v:0",
                "-show_entries", "stream=codec_name,width,height", "-of", "json",
                str(temporary),
            ],
            check=True,
            capture_output=True,
            text=True,
        )
        streams = json.loads(probe.stdout).get("streams", [])
        if not streams:
            raise ValueError("O arquivo não contém uma imagem válida.")
        metadata = streams[0]
        extensions = {"png": ".png", "mjpeg": ".jpg", "webp": ".webp"}
        suffix = extensions.get(metadata.get("codec_name"))
        width = int(metadata.get("width", 0))
        height = int(metadata.get("height", 0))
        if suffix is None or width <= 0 or height <= 0:
            raise ValueError("Formato de imagem não suportado.")
    except (subprocess.CalledProcessError, json.JSONDecodeError, ValueError, TypeError) as exc:
        temporary.unlink(missing_ok=True)
        if isinstance(exc, ValueError):
            raise
        raise ValueError("O arquivo não é uma imagem válida.") from exc

    destination = upload_dir / f"{stem}{suffix}"
    temporary.replace(destination)
    for old_image in upload_dir.glob(f"{stem}.*"):
        if old_image != destination:
            old_image.unlink(missing_ok=True)
    return destination, width, height


@app.get("/api/image/<int:index>")
def get_scene_image(index: int):
    try:
        _, _, path = scene_image(index)
    except (IndexError, FileNotFoundError) as exc:
        return jsonify(error=str(exc)), 404
    return send_file(path, conditional=True)


@app.post("/api/image/<int:index>")
def upload_scene_image(index: int):
    uploaded = request.files.get("file")
    try:
        config, scene, _ = scene_image(index)
    except IndexError as exc:
        return jsonify(error=str(exc)), 404
    except FileNotFoundError:
        config = load_project()
        scenes = config.get("scenes", [])
        if index < 0 or index >= len(scenes):
            return jsonify(error="Cena não encontrada."), 404
        scene = scenes[index]

    try:
        scene_id = int(scene.get("id", index + 1))
        destination, width, height = store_scene_image(uploaded, f"cena_{scene_id:04d}")
    except (ValueError, TypeError) as exc:
        return jsonify(error=str(exc)), 400

    scene["image"] = destination.relative_to(user_root()).as_posix()
    save_project(config)
    return jsonify(
        ok=True,
        image=scene["image"],
        width=width,
        height=height,
        url=f"/api/image/{index}?v={time.time_ns()}",
    )


@app.post("/api/scenes")
def create_scene():
    uploaded = request.files.get("file")
    config = load_project()
    scenes = config.get("scenes", [])
    numeric_ids = [int(scene.get("id", 0)) for scene in scenes if str(scene.get("id", "")).isdigit()]
    scene_id = max(numeric_ids, default=0) + 1
    try:
        destination, width, height = store_scene_image(uploaded, f"cena_{scene_id:04d}")
    except ValueError as exc:
        return jsonify(error=str(exc)), 400

    scene = {
        "id": scene_id,
        "duration": max(7.0, float(config.get("transition", {}).get("duration", 0.8)) + 1.0),
        "image": destination.relative_to(user_root()).as_posix(),
        "motion": "zoom_in",
        "zoom_start": 1.0,
        "zoom_end": 1.08,
        "narration": "",
    }
    scenes.append(scene)
    config["scenes"] = scenes
    try:
        validate_config(config, user_root())
    except (ValueError, FileNotFoundError, TypeError, KeyError) as exc:
        destination.unlink(missing_ok=True)
        return jsonify(error=str(exc)), 400
    save_project(config)
    return jsonify(ok=True, index=len(scenes) - 1, scene=scene, width=width, height=height)


@app.delete("/api/scenes/<int:index>")
def delete_scene(index: int):
    config = load_project()
    scenes = config.get("scenes", [])
    if index < 0 or index >= len(scenes):
        return jsonify(error="Cena não encontrada."), 404
    if len(scenes) == 1:
        return jsonify(error="O projeto precisa manter ao menos uma cena."), 400

    removed = scenes.pop(index)
    config["scenes"] = scenes
    save_project(config)
    image_path = (user_root() / str(removed.get("image", ""))).resolve()
    upload_dir = (ASSETS_DIR / "uploads").resolve()
    still_used = any(scene.get("image") == removed.get("image") for scene in scenes)
    if upload_dir in image_path.parents and not still_used:
        image_path.unlink(missing_ok=True)
    return jsonify(ok=True)


@app.get("/video")
def video():
    if not OUTPUT_FILE.is_file():
        return jsonify(error="O vídeo ainda não foi gerado."), 404
    download = request.args.get("download", "").lower() in {"1", "true", "yes"}
    return send_file(
        str(OUTPUT_FILE),
        mimetype="video/mp4",
        conditional=True,
        as_attachment=download,
        download_name="sister-studio-video.mp4",
    )


@app.get("/subtitles")
def rendered_subtitles():
    if not OUTPUT_FILE.is_file() or not OUTPUT_SUBTITLE_FILE.is_file():
        return jsonify(error="O SRT final ainda não foi gerado."), 404
    return send_file(
        str(OUTPUT_SUBTITLE_FILE),
        mimetype="application/x-subrip",
        conditional=True,
        as_attachment=True,
        download_name="sister-studio-video.srt",
    )


@app.delete("/video")
def delete_video():
    with state_lock:
        if render_state["status"] == "running":
            return jsonify(error="Aguarde o término da renderização antes de limpar o vídeo."), 409
        OUTPUT_FILE.unlink(missing_ok=True)
        Path(str(OUTPUT_FILE) + ".media.json").unlink(missing_ok=True)
        OUTPUT_SUBTITLE_FILE.unlink(missing_ok=True)
        render_state.update(
            status="idle",
            message="Pronto para renderizar",
            log=[],
            started_at=None,
            finished_at=None,
            returncode=None,
        )
    return jsonify(ok=True)


def _check_same_origin():
    origin = request.headers.get("Origin")
    if origin is not None and origin != request.host_url.rstrip("/"):
        return jsonify(error="Origem não permitida."), 403
    return None


def _animation_worker(
    users_root: Path,
    owner_id: str,
    project_id: str,
    job_id: str,
    mode: str,
    revision: int,
    options: dict[str, Any],
) -> None:
    jobs_dir = users_root / owner_id / ".animation-jobs"
    job_file = jobs_dir / f"{job_id}.json"
    cancel_file = jobs_dir / f"{job_id}.cancel"
    cmd = [
        str(ANIMATION_CLI),
        "render",
        str(users_root),
        owner_id,
        project_id,
        "--mode",
        mode,
        "--job-file",
        str(job_file),
        "--cancel-file",
        str(cancel_file),
    ]
    if isinstance(options.get("codec"), str) and options["codec"]:
        cmd.extend(["--codec", options["codec"]])
    if isinstance(options.get("acceleration"), str) and options["acceleration"]:
        cmd.extend(["--acceleration", options["acceleration"]])

    try:
        # Lifecycle, snapshots, progress, cancellation and recovery belong to C++.
        process = subprocess.Popen(
            cmd, cwd=CODE_ROOT, stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            start_new_session=True,
        )
        with animation_jobs_lock:
            active_animation_procs[job_id] = process
        process.wait()
    except OSError:
        # Transport failure before the engine could start.
        _write_private_json(job_file, {
            "job_id": job_id, "project_id": project_id, "mode": mode,
            "status": "error", "error": "Falha ao iniciar motor de animação.",
            "code": "launch_failed", "revision": revision,
        })
    finally:
        with animation_jobs_lock:
            active_animation_procs.pop(job_id, None)
            active_animation_owners.pop(job_id, None)


@app.get("/animation")
@app.get("/animation.html")
def animation_page():
    return render_template("animation.html")


@app.get("/api/animation/projects")
def list_animation_projects():
    base_user_root()
    owner_id = current_user_id()
    jobs = reconcile_animation_jobs(owner_id)
    active_job = next((_sanitize_job(j) for j in jobs if j.get("status") == "running"), None)
    if not VIDEO_RECORDS.is_file():
        return jsonify(error="Catálogo indisponível. Compile sister_video_records."), 503
    data, failed = video_records("list")
    if failed:
        return jsonify(data), data.get("status", 503)
    records = [r for r in data.get("records", []) if r.get("kind") == "animation"]
    return jsonify(records=records, active_job=active_job)


@app.post("/api/animation/import")
def import_animation_package():
    origin_err = _check_same_origin()
    if origin_err is not None:
        return origin_err
    base_user_root()
    owner_id = current_user_id()
    if not ANIMATION_CLI.is_file():
        return jsonify(error="Motor de animação indisponível."), 503

    uploaded = request.files.get("file")
    if uploaded is None or not uploaded.filename:
        return jsonify(error="Selecione um pacote .sisvideo."), 400
    if not uploaded.filename.lower().endswith(".sisvideo"):
        return jsonify(error="Use um pacote com extensão .sisvideo."), 400

    staging_dir = USERS_ROOT / owner_id / ".animation-staging"
    staging_dir.mkdir(parents=True, exist_ok=True)
    os.chmod(staging_dir, 0o700)
    tmp_pkg = staging_dir / f"upload-{secrets.token_hex(12)}.sisvideo"

    total = 0
    try:
        fd = os.open(tmp_pkg, os.O_CREAT | os.O_EXCL | os.O_WRONLY | os.O_NOFOLLOW, 0o600)
        try:
            while True:
                chunk = uploaded.stream.read(65536)
                if not chunk:
                    break
                total += len(chunk)
                if total > ANIMATION_MAX_UPLOAD_BYTES:
                    return jsonify(error="O pacote .sisvideo excede o limite de 150 MiB."), 413
                os.write(fd, chunk)
        finally:
            os.close(fd)

        args = ["import", str(USERS_ROOT), owner_id, str(tmp_pkg)]
        title_override = (request.form.get("title") or "").strip()
        if title_override:
            args.extend(["--title", title_override])
        allow_dup = (request.form.get("allow_duplicate") or "").lower() in {"1", "true", "yes"}
        if allow_dup:
            args.append("--allow-duplicate")

        data, failed = animation_cli(args, timeout=120)
        if failed:
            return jsonify(_public_animation_project(data)), data.get("status", 400)
        return jsonify(_public_animation_project(data)), 201
    finally:
        tmp_pkg.unlink(missing_ok=True)


@app.get("/api/animation/projects/<project_id>")
def get_animation_project(project_id: str):
    if not HEX32_PATTERN.fullmatch(project_id):
        return jsonify(error="Projeto de animação não encontrado."), 404
    base_user_root()
    owner_id = current_user_id()
    reconcile_animation_jobs(owner_id)
    data, failed = animation_cli(["inspect", str(USERS_ROOT), owner_id, project_id])
    if failed:
        return jsonify(_public_animation_project(data)), data.get("status", 404)
    return jsonify(_public_animation_project(data))


@app.patch("/api/animation/projects/<project_id>")
def patch_animation_project(project_id: str):
    origin_err = _check_same_origin()
    if origin_err is not None:
        return origin_err
    if not HEX32_PATTERN.fullmatch(project_id):
        return jsonify(error="Projeto de animação não encontrado."), 404
    payload = request.get_json(silent=True)
    if not isinstance(payload, dict):
        return jsonify(error="Corpo JSON inválido."), 400
    base_user_root()
    owner_id = current_user_id()
    data, failed = animation_cli(["update", str(USERS_ROOT), owner_id, project_id], payload=payload)
    if failed:
        return jsonify(_public_animation_project(data)), data.get("status", 400)
    return jsonify(_public_animation_project(data))


@app.post("/api/animation/projects/<project_id>/duplicate")
def duplicate_animation_project(project_id: str):
    origin_err = _check_same_origin()
    if origin_err is not None:
        return origin_err
    if not HEX32_PATTERN.fullmatch(project_id):
        return jsonify(error="Projeto de animação não encontrado."), 404
    base_user_root()
    resolved, r_failed = video_records("resolve", project_id)
    if r_failed:
        return jsonify(resolved), resolved.get("status", 404)
    if resolved.get("kind") != "animation":
        return jsonify(error="O registro selecionado não é uma animação."), 400
    data, failed = video_records("duplicate", project_id, request.get_json(silent=True))
    return jsonify(data), data.get("status", 400) if failed else 200


@app.delete("/api/animation/projects/<project_id>")
def delete_animation_project(project_id: str):
    origin_err = _check_same_origin()
    if origin_err is not None:
        return origin_err
    if not HEX32_PATTERN.fullmatch(project_id):
        return jsonify(error="Projeto de animação não encontrado."), 404
    base_user_root()
    resolved, r_failed = video_records("resolve", project_id)
    if r_failed:
        return jsonify(resolved), resolved.get("status", 404)
    if resolved.get("kind") != "animation":
        return jsonify(error="O registro selecionado não é uma animação."), 400
    data, failed = video_records("delete", project_id, request.get_json(silent=True))
    return jsonify(data), data.get("status", 400) if failed else 200


def _start_animation_render(project_id: str, mode: str):
    origin_err = _check_same_origin()
    if origin_err is not None:
        return origin_err
    if not HEX32_PATTERN.fullmatch(project_id):
        return jsonify(error="Projeto de animação não encontrado."), 404
    if not ANIMATION_CLI.is_file():
        return jsonify(error="Motor de animação indisponível."), 503
    base_user_root()
    owner_id = current_user_id()
    if owner_render_busy(owner_id):
        return jsonify(error="Já existe uma renderização em andamento."), 409

    options = request.get_json(silent=True) or {}
    if not isinstance(options, dict):
        return jsonify(error="Opções inválidas."), 400
    initial_job, failed = animation_cli(["job-create", str(USERS_ROOT), owner_id, project_id, mode])
    if failed:
        return jsonify(initial_job), initial_job.get("status", 503)
    job_id = initial_job["job_id"]
    revision = initial_job["revision"]
    with animation_jobs_lock:
        active_animation_owners[job_id] = owner_id

    thread = threading.Thread(
        target=_animation_worker,
        args=(USERS_ROOT, owner_id, project_id, job_id, mode, revision, options),
        daemon=True,
    )
    thread.start()
    return jsonify(_sanitize_job(initial_job)), 202


@app.post("/api/animation/projects/<project_id>/preview")
def start_animation_preview(project_id: str):
    return _start_animation_render(project_id, "preview")


@app.post("/api/animation/projects/<project_id>/render")
def start_animation_render(project_id: str):
    return _start_animation_render(project_id, "final")


@app.get("/api/animation/jobs/<job_id>")
def get_animation_job(job_id: str):
    if not HEX32_PATTERN.fullmatch(job_id):
        return jsonify(error="Trabalho de animação não encontrado."), 404
    base_user_root()
    owner_id = current_user_id()
    reconcile_animation_jobs(owner_id)
    job_file = animation_jobs_dir(owner_id) / f"{job_id}.json"
    if not job_file.is_file() or job_file.is_symlink():
        return jsonify(error="Trabalho de animação não encontrado."), 404
    try:
        data = json.loads(job_file.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return jsonify(error="Estado do trabalho indisponível."), 503
    return jsonify(_sanitize_job(data))


@app.post("/api/animation/jobs/<job_id>/cancel")
def cancel_animation_job(job_id: str):
    origin_err = _check_same_origin()
    if origin_err is not None:
        return origin_err
    if not HEX32_PATTERN.fullmatch(job_id):
        return jsonify(error="Trabalho de animação não encontrado."), 404
    base_user_root()
    owner_id = current_user_id()
    result, failed = animation_cli(["job-cancel", str(USERS_ROOT), owner_id, job_id])
    return jsonify(result), result.get("status", 503) if failed else 200


@app.get("/api/animation/projects/<project_id>/output")
def get_animation_output(project_id: str):
    if not HEX32_PATTERN.fullmatch(project_id):
        return jsonify(error="Projeto de animação não encontrado."), 404
    kind = (request.args.get("kind") or "final").lower()
    if kind not in {"preview", "final"}:
        return jsonify(error="Tipo de saída inválido."), 400
    base_user_root()
    owner_id = current_user_id()
    resolved, r_failed = video_records("resolve", project_id)
    if r_failed:
        return jsonify(resolved), resolved.get("status", 404)
    if resolved.get("kind") != "animation":
        return jsonify(error="O registro selecionado não é uma animação."), 400

    outputs_dir = Path(resolved["workspace"]) / "animation" / "outputs"
    if request.args.get("format") == "report":
        report_file = outputs_dir / f"{kind}.report.json"
        if not report_file.is_file() or report_file.is_symlink():
            return jsonify(error="Relatório ainda não disponível."), 404
        data = json.loads(report_file.read_text(encoding="utf-8"))
        resp = jsonify(_public_animation_report(data))
        resp.headers["Cache-Control"] = "private, no-store"
        return resp

    mp4_file = outputs_dir / f"{kind}.mp4"
    if not mp4_file.is_file() or mp4_file.is_symlink():
        return jsonify(error="Vídeo de animação ainda não disponível."), 404
    download = request.args.get("download", "").lower() in {"1", "true", "yes"}
    resp = send_file(
        str(mp4_file),
        mimetype="video/mp4",
        conditional=True,
        as_attachment=download,
        download_name=f"sister-studio-animation-{kind}.mp4",
    )
    resp.headers["Cache-Control"] = "private, no-store"
    return resp


@app.get("/api/animation/projects/<project_id>/assets/<asset_id>")
def get_animation_asset(project_id: str, asset_id: str):
    if not HEX32_PATTERN.fullmatch(project_id) or not ASSET_ID_PATTERN.fullmatch(asset_id):
        return jsonify(error="Ativo não encontrado."), 404
    base_user_root()
    owner_id = current_user_id()
    data, failed = animation_cli(["asset-path", str(USERS_ROOT), owner_id, project_id, asset_id])
    if failed:
        return jsonify(data), data.get("status", 404)
    asset_path = Path(data["path"])
    if not asset_path.is_file():
        return jsonify(error="Ativo não encontrado."), 404
    resp = send_file(str(asset_path), mimetype=data.get("mime", "application/octet-stream"), conditional=True)
    resp.headers["Cache-Control"] = "private, no-store"
    return resp


if __name__ == "__main__":
    app.run(
        host=os.environ.get("SISTER_VIDEO_HOST", "0.0.0.0"),
        port=int(os.environ.get("SISTER_VIDEO_PORT", "8014")),
        debug=False,
        threaded=True,
    )
