#!/usr/bin/env python3
"""Interface web local para configurar e renderizar o projeto de vídeo."""

from __future__ import annotations

import json
import os
import subprocess
import sys
import threading
import time
import re
import shutil
from pathlib import Path
import sys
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
                                text=True, timeout=900 if action == "production-inspect" else 120)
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


@app.before_request
def require_local_workspace():
    if request.path == "/api/health":
        return None
    if not current_user_id():
        return jsonify(error="Workspace local do Sister-Studio não configurado."), 503
    # Voice owns its inference job lifecycle. Transport must not hold the video
    # mutation lock for the entire synthesis request.
    if request.path.startswith("/api/production/voice/"):
        return None
    # Adapter synchronization: do not copy/delete a catalog while uploads or saves
    # are writing its files. RLock permits the existing load/save helpers.
    if request.method not in ("GET", "HEAD", "OPTIONS"):
        project_lock.acquire()
        g.project_mutation_lock = True
        with state_lock:
            if render_state["status"] == "running":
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
        return jsonify(data), data.get("status", 503) if failed else 200
    operation = {"PATCH":"rename", "DELETE":"delete"}.get(request.method, action or "create")
    if operation not in ("create", "open", "rename", "duplicate", "delete"):
        return jsonify(error="Ação inválida."), 400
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


from production import register_production
register_production(app, sys.modules[__name__])


if __name__ == "__main__":
    app.run(
        host=os.environ.get("SISTER_VIDEO_HOST", "0.0.0.0"),
        port=int(os.environ.get("SISTER_VIDEO_PORT", "8014")),
        debug=False,
        threaded=True,
    )
