import json
import contextvars
import functools
import fcntl
import logging
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import uuid
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "packages/media/python"))
import sister_media


import numpy as np
import soundfile as sf
from fastapi import Depends, FastAPI, File, Form, HTTPException, Request, Response, UploadFile
from fastapi.responses import FileResponse, RedirectResponse
from fastapi.staticfiles import StaticFiles
from pydantic import BaseModel, Field

import authdb


for proxy_name in (
    "http_proxy", "https_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "all_proxy"
):
    os.environ.pop(proxy_name, None)

BASE = Path(__file__).resolve().parent
DATA = Path(os.getenv("POCKET_TTS_DATA_DIR", BASE / "var")).resolve()
VOICES = DATA / "voices"
OUTPUTS = DATA / "outputs"
STATIC = BASE / "static"
WORKSPACE = BASE.parents[1]
VOICE_JOBS = WORKSPACE / "var/run/voice_jobs"
VOICE_JOBS_TOOL = WORKSPACE / "apps/audio/build/sister_voice_jobs"
VOICE_EXECUTION_TOOL = WORKSPACE / "apps/audio/build/sister_voice_execution"
VOICE_REFERENCE_TOOL = WORKSPACE / "apps/audio/build/sister_voice_reference"
VOICE_FIDELITY_TOOL = WORKSPACE / "apps/audio/build/sister_voice_fidelity"
VOICE_SPEAKERS_TOOL = WORKSPACE / "apps/audio/build/sister_voice_speakers"
TRANSCRIPTION_JOBS = WORKSPACE / "var/run/transcription_jobs"
_TRANSCRIBE_CANCEL = contextvars.ContextVar("transcription_cancel", default="")
_CANCEL_FILE = contextvars.ContextVar("voice_cancel_file", default="")
ROCM_RUNNER = WORKSPACE / "scripts/run_voice_rocm.sh"
QWEN_ADAPTER = BASE / "engines/qwen3_tts.py"
VOICES.mkdir(parents=True, exist_ok=True)
OUTPUTS.mkdir(parents=True, exist_ok=True)

LANGUAGES = {
    "portuguese": {"label": "Português", "voice": "rafael"},
    "english": {"label": "Inglês", "voice": "alba"},
    "spanish": {"label": "Espanhol", "voice": "lola"},
    "french": {"label": "Francês", "voice": "estelle"},
    "german": {"label": "Alemão", "voice": "juergen"},
    "italian": {"label": "Italiano", "voice": "giovanni"},
}
def get_qwen_engines() -> set[str]:
    engines = {"qwen3-tts-1.7b-base", "qwen3-tts-0.6b-base"}
    config_file = WORKSPACE / "config/voice_models.json"
    if config_file.is_file():
        try:
            cfg = json.loads(config_file.read_text(encoding="utf-8"))
            for entry in cfg.get("models", []):
                mid = entry.get("id")
                langs = [str(lang).lower() for lang in entry.get("languages", ["portuguese"])]
                if (
                    mid
                    and entry.get("engine_family") == "qwen3-tts"
                    and entry.get("custom_voice_required", True)
                    and "portuguese" in langs
                ):
                    engines.add(mid)
        except Exception:
            pass
    env_models = os.environ.get("SISTER_VOICE_MODELS", "").strip()
    if env_models:
        try:
            parsed = json.loads(env_models)
            if isinstance(parsed, dict):
                engines.update(parsed.keys())
        except Exception:
            for item in env_models.split(","):
                if "=" in item:
                    engines.add(item.split("=", 1)[0].strip())
    return engines


class DynamicQwenEngines(set):
    def __init__(self):
        super().__init__(get_qwen_engines())

    def __contains__(self, item: object) -> bool:
        if isinstance(item, str):
            return item.startswith("qwen3-tts-") or super().__contains__(item)
        return False

    def __iter__(self):
        self.clear()
        self.update(get_qwen_engines())
        return super().__iter__()

    def __len__(self) -> int:
        return len(get_qwen_engines())


QWEN_ENGINES = DynamicQwenEngines()
MAX_TEXT_LENGTH = 10_000
MAX_VOICE_SIZE = 50 * 1024 * 1024
MAX_TRANSCRIPTION_SIZE = 100 * 1024 * 1024
MAX_TRANSCRIPTION_DURATION = 3 * 60 * 60
MAX_VOICE_DURATION = 60.0
MIN_VOICE_DURATION = 2.0
RECOMMENDED_VOICE_DURATION_MIN = 5.0
RECOMMENDED_VOICE_DURATION_MAX = 30.0
VOICE_SAMPLE_RATE = 24_000
SUPPORTED_VOICE_EXTENSIONS = {".wav", ".mp3", ".webm", ".ogg", ".oga", ".flac", ".m4a"}
SUPPORTED_VIDEO_TRANSCRIPTION_EXTENSIONS = {".mp4", ".mkv", ".mov", ".avi", ".webm"}
SUPPORTED_TRANSCRIPTION_EXTENSIONS = SUPPORTED_VOICE_EXTENSIONS | SUPPORTED_VIDEO_TRANSCRIPTION_EXTENSIONS
PAUSE_MARKER = re.compile(r"\[\[pausa:(\d{1,4})\]\]", re.IGNORECASE)

app = FastAPI(title="Sister-Studio · Voz", version="0.1.0")
app.mount("/static", StaticFiles(directory=STATIC), name="static")
SESSION_COOKIE = "sister_studio_session"
LEGACY_SESSION_COOKIE = "pocket_tts_session"
COOKIE_SECURE = os.getenv("COOKIE_SECURE", "true").lower() == "true"


class LoginPayload(BaseModel):
    email: str = Field(min_length=3, max_length=320)
    password: str = Field(min_length=1, max_length=256)


class UserPayload(BaseModel):
    name: str = Field(min_length=2, max_length=160)
    email: str = Field(min_length=3, max_length=320)
    password: str = Field(min_length=12, max_length=256)
    role: str = "user"


class FidelityReview(BaseModel):
    segment_index: int = Field(ge=0)
    status: str = Field(pattern="^(pending|speech_error|asr_error|no_issue_heard|uncertain)$")
    notes: str = Field("", max_length=2000)


class VoiceMetadata(BaseModel):
    name: str = Field(min_length=1, max_length=160)
    speaker_name: str = Field("", max_length=160)
    notes: str = Field("", max_length=1000)


def validar_metadados_voz(values: dict) -> dict:
    try:
        result = subprocess.run([str(VOICE_REFERENCE_TOOL), "metadata"], input=json.dumps(values),
                                capture_output=True, text=True, timeout=5)
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise HTTPException(status_code=503, detail="Edição de perfis indisponível. Compile o módulo de áudio.") from exc
    if result.returncode != 0:
        raise HTTPException(status_code=400, detail="Informe nome do perfil (até 160 caracteres), falante (até 160) e observações (até 1.000).")
    return json.loads(result.stdout)


def inspecionar_referencia(owner: str, audio: Path, transcript: str, confirmed: bool | None = None, audio_sha256: str = "") -> dict:
    try:
        response = subprocess.run(
            [str(VOICE_REFERENCE_TOOL), str(VOICES), str(owner), str(audio),
             "inspect" if confirmed is None else "validate", str(BASE / "var/voices")],
            input=json.dumps({"transcript": transcript, "confirmed": confirmed, "audio_sha256": audio_sha256}),
            capture_output=True, text=True, timeout=15,
        )
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise HTTPException(status_code=503, detail="Conferência da referência indisponível. Compile o módulo de áudio.") from exc
    if response.returncode == 65:
        code = json.loads(response.stdout)["error"]
        if code == "reference_changed":
            raise HTTPException(status_code=409, detail="A referência mudou. Confira novamente áudio e transcrição.")
        raise HTTPException(status_code=400, detail="Confira o áudio e sua transcrição (até 2.000 caracteres) e confirme a correspondência antes de gerar.")
    if response.returncode != 0:
        raise HTTPException(status_code=502, detail="Não foi possível conferir a referência original.")
    return json.loads(response.stdout)


def analisar_fidelidade(generation_id: str, owner: str, review: dict | None = None, approve: bool = False) -> dict:
    """Bridge to C++ output analysis; neither ASR orchestration nor scoring lives here."""
    command = [str(VOICE_FIDELITY_TOOL), str(OUTPUTS), owner, generation_id,
               "approve" if approve else "review" if review is not None else "analyze", str(WORKSPACE / "var/run/voice_worker.sock")]
    if review is None:
        command.append(_CANCEL_FILE.get())
    try:
        result = subprocess.run(command, input=json.dumps(review) if review is not None else None,
                                capture_output=True, text=True)
    except OSError as exc:
        raise HTTPException(status_code=503, detail="Análise do áudio indisponível. Compile o módulo de áudio.") from exc
    if result.returncode == 73:
        raise HTTPException(status_code=409, detail="A análise desta locução está em andamento.")
    if result.returncode == 65:
        raise HTTPException(status_code=400, detail="Revise todos os trechos por escuta antes de aprovar a fala.")
    if result.returncode != 0:
        raise HTTPException(status_code=502, detail="Não foi possível analisar o áudio. O WAV original foi preservado.")
    return json.loads(result.stdout)


def session_token(request: Request) -> str | None:
    return request.cookies.get(SESSION_COOKIE) or request.cookies.get(LEGACY_SESSION_COOKIE)


def current_user(request: Request) -> dict:
    local_user_id = os.getenv("SISTER_STUDIO_LOCAL_USER_ID", "").lower()
    if re.fullmatch(
        r"[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}",
        local_user_id,
    ):
        return authdb.ensure_local_user(local_user_id)
    actor = authdb.session_user(session_token(request))
    if not actor:
        raise HTTPException(status_code=401, detail="Sessão inválida ou expirada.")
    return actor


def admin_user(actor: dict = Depends(current_user)) -> dict:
    if actor["role"] != "admin":
        raise HTTPException(status_code=403, detail="Acesso restrito a administradores.")
    return actor


def importar_vozes_legadas(user_id) -> None:
    """Vincula ao primeiro administrador os perfis criados antes do multiusuário."""
    for path in VOICES.glob("*.safetensors"):
        try:
            profile_id = uuid.UUID(path.name.split("_", 1)[0])
            authdb.add_voice(profile_id, user_id, "Minha voz (legado)", "portuguese", path, path.name)
        except Exception:
            # Um perfil já importado ou com nome antigo não interrompe o cadastro.
            continue


def formatar_tempo(segundos: float) -> str:
    horas = int(segundos // 3600)
    minutos = int((segundos % 3600) // 60)
    restante = segundos % 60
    return f"{horas:02}:{minutos:02}:{int(restante):02},{int((restante % 1) * 1000):03}"


def quebrar_texto_para_legenda(texto: str, max_chars: int = 45) -> list[str]:
    palavras = re.sub(r"\s+", " ", texto.strip()).split()
    blocos: list[str] = []
    atual = ""
    for palavra in palavras:
        candidato = f"{atual} {palavra}".strip()
        if len(candidato) <= max_chars or not atual:
            atual = candidato
        else:
            blocos.append(atual)
            atual = palavra
    if atual:
        blocos.append(atual)
    return blocos


def preparar_segmentos(texto: str, pausa_paragrafo_ms: int) -> list[tuple[str, float]]:
    """Converte parágrafos e marcadores [[pausa:650]] em segmentos narráveis."""
    if pausa_paragrafo_ms:
        texto = re.sub(
            r"\n\s*\n+", f" [[pausa:{pausa_paragrafo_ms}]] ", texto.strip()
        )
    partes = PAUSE_MARKER.split(texto)
    segmentos: list[tuple[str, float]] = []
    for indice in range(0, len(partes), 2):
        trecho = partes[indice].strip()
        pausa_ms = int(partes[indice + 1]) if indice + 1 < len(partes) else 0
        if pausa_ms > 2500:
            raise HTTPException(status_code=400, detail="Cada pausa deve ter no máximo 2.500 ms.")
        if trecho:
            segmentos.append((trecho, pausa_ms / 1000))
        elif pausa_ms and segmentos:
            anterior, pausa_anterior = segmentos[-1]
            segmentos[-1] = (anterior, pausa_anterior + pausa_ms / 1000)
    if not segmentos:
        raise HTTPException(status_code=400, detail="O roteiro precisa conter texto além das pausas.")
    return segmentos


def gerar_srt_segmentado(
    segmentos: list[tuple[str, float, float]], srt_path: Path
) -> None:
    """Cria legendas sem fazer o texto avançar durante as pausas inseridas."""
    tempo_atual = 0.0
    indice = 1
    with srt_path.open("w", encoding="utf-8") as arquivo:
        for texto, duracao_audio, pausa_depois in segmentos:
            blocos = quebrar_texto_para_legenda(texto)
            peso_total = sum(map(len, blocos)) or 1
            tempo_segmento = tempo_atual
            for bloco in blocos:
                duracao_bloco = duracao_audio * len(bloco) / peso_total
                arquivo.write(
                    f"{indice}\n{formatar_tempo(tempo_segmento)} --> "
                    f"{formatar_tempo(tempo_segmento + duracao_bloco)}\n{bloco}\n\n"
                )
                tempo_segmento += duracao_bloco
                indice += 1
            tempo_atual += duracao_audio + pausa_depois


def validar_id(arquivo_id: str) -> str:
    try:
        return str(uuid.UUID(arquivo_id))
    except ValueError as exc:
        raise HTTPException(status_code=404, detail="Arquivo não encontrado.") from exc


def remover_arquivo_do_usuario(path_value: str, root: Path, user_id: object) -> None:
    path = Path(path_value).resolve()
    user_root = (root / str(user_id)).resolve()
    root = root.resolve()
    if user_root in path.parents or path.parent == root:
        path.unlink(missing_ok=True)


def vozes_com_rotulo(user_id: object) -> list[dict]:
    return authdb.voices_for(user_id)


def extrair_json_saida(texto: str) -> dict:
    linhas = [linha.strip() for linha in texto.strip().splitlines() if linha.strip()]
    for linha in reversed(linhas):
        if linha.startswith("{") and linha.endswith("}"):
            return json.loads(linha)
    return json.loads(texto)


def executar_via_worker(
    engine: str,
    items: list[tuple[str, Path]],
    reference: Path,
    reference_text: str = "",
    temperature: float = 0.7,
    exaggeration: float = 0.5,
    cfg_weight: float = 0.5,
    non_streaming_mode: bool = True,
    reference_confirmed: bool = False,
) -> dict | None:
    socket_path = WORKSPACE / "var/run/voice_worker.sock"
    if not socket_path.is_socket():
        return None
    try:
        import httpx
        transport = httpx.HTTPTransport(uds=str(socket_path))
        # CPU inference can take minutes. A read timeout does not cancel the
        # worker and must never trigger a second inference in this process.
        timeout = httpx.Timeout(connect=5.0, read=None, write=30.0, pool=5.0)
        with httpx.Client(transport=transport, timeout=timeout) as client:
            payload = {
                "engine": engine,
                "reference": str(reference.resolve()),
                "reference_text": reference_text,
                "temperature": temperature,
                "exaggeration": exaggeration,
                "cfg_weight": cfg_weight,
                "items": [{"text": text, "output": str(output.resolve())} for text, output in items],
                "cancel_file": _CANCEL_FILE.get(),
            }
            if engine in QWEN_ENGINES:
                payload.update(non_streaming_mode=non_streaming_mode, reference_confirmed=reference_confirmed)
            res = client.post("http://worker/synthesize", json=payload)
            if res.status_code == 200:
                return res.json()
            logging.getLogger("uvicorn.error").warning("Worker retornou status %s", res.status_code)
            raise HTTPException(
                status_code=res.status_code if res.status_code in (409, 503) else 502,
                detail="Síntese interrompida pelo usuário." if res.status_code == 409 else "O motor de voz está ocupado ou falhou. Aguarde a conclusão antes de tentar novamente.",
            )
    except httpx.RequestError as exc:
        logging.getLogger("uvicorn.error").warning("Conexão com worker interrompida (%s)", type(exc).__name__)
        raise HTTPException(
            status_code=503,
            detail="A conexão com o motor de voz foi interrompida. A geração pode continuar em andamento; verifique os arquivos antes de tentar novamente.",
        ) from exc


def transcrever_via_worker(audio_path: Path, language: str = "portuguese") -> dict | None:
    socket_path = WORKSPACE / "var/run/voice_worker.sock"
    if not socket_path.is_socket():
        return None
    import httpx
    try:
        transport = httpx.HTTPTransport(uds=str(socket_path))
        with httpx.Client(transport=transport, timeout=httpx.Timeout(10, read=None)) as client:
            response = client.post("http://worker/transcribe", json={
                "audio_path": str(audio_path.resolve()), "language": language,
                "cancel_file": _TRANSCRIBE_CANCEL.get(),
            })
            if response.status_code == 200:
                return response.json()
    except httpx.RequestError as exc:
        logging.getLogger("uvicorn.error").warning("ASR worker indisponível (%s)", type(exc).__name__)
    return None


def rocm_disponivel() -> bool:
    if not (ROCM_RUNNER.is_file() and Path("/dev/kfd").exists()):
        return False
    try:
        res = subprocess.run(
            ["podman", "image", "exists", "localhost/sister-studio-voice-rocm:7.2.1"],
            check=False,
            capture_output=True,
        )
        return res.returncode == 0
    except FileNotFoundError:
        return False


def qwen_disponivel() -> bool:
    # Availability checks must not import model runtimes in the web server.
    return QWEN_ADAPTER.is_file() and (WORKSPACE / "var/run/voice_worker.sock").is_socket()


def executar_qwen(
    items: list[tuple[str, Path]], reference: Path, reference_text: str, manifest: Path,
    engine: str = "qwen3-tts-1.7b-base",
    temperature: float = 0.7,
    non_streaming_mode: bool = True,
    reference_confirmed: bool = False,
) -> dict:
    res = executar_via_worker(
        engine=engine,
        items=items,
        reference=reference,
        reference_text=reference_text,
        temperature=temperature, non_streaming_mode=non_streaming_mode, reference_confirmed=reference_confirmed,
    )
    if res is not None:
        return res

    raise HTTPException(status_code=503, detail="O worker Qwen3-TTS não está disponível. Inicie o motor de voz antes de gerar a locução.")


def normalizar_amostra_voz(source: Path, destination: Path, allow_long: bool = False) -> dict:
    """Valida o conteúdo e produz referência WAV neutra para motores locais."""
    try:
        probe = subprocess.run(
            [
                sister_media.executable("ffprobe"), "-v", "error", "-select_streams", "a:0",
                "-show_entries", "stream=codec_name,sample_rate,channels:format=duration",
                "-of", "json", str(source),
            ],
            check=True,
            capture_output=True,
            text=True,
        )
        metadata = json.loads(probe.stdout)
        streams = metadata.get("streams", [])
        if not streams:
            raise ValueError("O arquivo não contém uma faixa de áudio válida.")
        declared_duration = metadata.get("format", {}).get("duration")
        try:
            declared_seconds = float(declared_duration)
        except (TypeError, ValueError):
            declared_seconds = None
        if not allow_long and declared_seconds is not None and declared_seconds > MAX_VOICE_DURATION:
            raise ValueError("A amostra deve ter no máximo 60 segundos.")

        ffmpeg_cmd = [
            sister_media.executable("ffmpeg"), "-hide_banner", "-loglevel", "error", "-y",
            "-i", str(source), "-map", "0:a:0", "-vn",
        ]
        if not allow_long:
            ffmpeg_cmd.extend(["-t", str(MAX_VOICE_DURATION + 1)])
        elif source.suffix.lower() in SUPPORTED_VIDEO_TRANSCRIPTION_EXTENSIONS:
            # Retain an audio track's delayed start on the source media timeline.
            ffmpeg_cmd.extend(["-af", "aresample=async=1:first_pts=0"])
        ffmpeg_cmd.extend([
            "-ac", "1", "-ar", str(VOICE_SAMPLE_RATE),
            "-c:a", "pcm_s16le", str(destination),
        ])
        subprocess.run(ffmpeg_cmd, check=True, capture_output=True, text=True)

        info = sf.info(str(destination))
        if info.channels != 1 or info.samplerate != VOICE_SAMPLE_RATE:
            raise ValueError("A normalização da amostra não produziu o formato esperado.")
        duration = float(info.duration)
        if not allow_long and duration < MIN_VOICE_DURATION:
            raise ValueError("A amostra precisa ter pelo menos 2 segundos.")
        if not allow_long and duration > MAX_VOICE_DURATION:
            raise ValueError("A amostra deve ter no máximo 60 segundos.")
        audio, _ = sf.read(str(destination), dtype="float32", always_2d=False)
        if audio.ndim > 1:
            audio = audio[:, 0]
        absolute = np.abs(audio)
        peak = float(np.max(absolute)) if len(absolute) else 0.0
        rms = float(np.sqrt(np.mean(np.square(audio)))) if len(audio) else 0.0
        if rms < 1e-5:
            raise ValueError("A amostra não contém voz audível.")
        peak_dbfs = 20 * np.log10(max(peak, 1e-12))
        rms_dbfs = 20 * np.log10(max(rms, 1e-12))
        clipping_percent = float(np.mean(absolute >= 0.999) * 100)
        silence_percent = float(np.mean(absolute < 10 ** (-45 / 20)) * 100)
        warnings: list[str] = []
        if duration < RECOMMENDED_VOICE_DURATION_MIN:
            warnings.append("Use pelo menos 5 segundos para clonagem mais fiel.")
        elif duration > RECOMMENDED_VOICE_DURATION_MAX:
            warnings.append("Prefira 5 a 30 segundos de fala limpa e contínua.")
        if rms_dbfs < -30:
            warnings.append("Volume baixo; aproxime o microfone ou normalize a gravação.")
        if clipping_percent > 0.1:
            warnings.append("Amostra com saturação; reduza o ganho de gravação.")
        if silence_percent > 45:
            warnings.append("Amostra contém silêncio excessivo.")
        return {
            "source_codec": streams[0].get("codec_name", "unknown"),
            "duration": duration,
            "sample_rate": info.samplerate,
            "channels": info.channels,
            "peak_dbfs": round(float(peak_dbfs), 2),
            "rms_dbfs": round(float(rms_dbfs), 2),
            "clipping_percent": round(clipping_percent, 3),
            "silence_percent": round(silence_percent, 2),
            "warnings": warnings,
        }
    except FileNotFoundError as exc:
        raise HTTPException(
            status_code=503,
            detail="FFmpeg e FFprobe são necessários para preparar amostras de voz.",
        ) from exc
    except (subprocess.CalledProcessError, json.JSONDecodeError, RuntimeError, ValueError) as exc:
        destination.unlink(missing_ok=True)
        detail = str(exc) if isinstance(exc, ValueError) else (
            "Não foi possível reconhecer ou converter esta amostra de áudio."
        )
        raise HTTPException(status_code=400, detail=detail) from exc


@app.get("/")
def home(request: Request):
    try:
        current_user(request)
    except HTTPException:
        return RedirectResponse("/login", status_code=303)
    return FileResponse(STATIC / "index.html")


@app.get("/api/health")
def health():
    return {
        "status": "ok",
        "service": "pocket-tts",
        "version": "2.1.0",
        "voice_input": sorted(extension.lstrip(".") for extension in SUPPORTED_VOICE_EXTENSIONS),
        "transcription_input": sorted(extension.lstrip(".") for extension in SUPPORTED_TRANSCRIPTION_EXTENSIONS),
        "voice_internal": "wav-pcm-s16le-24000-mono",
    }


@app.get("/login")
def login_page(request: Request):
    if os.getenv("SISTER_STUDIO_LOCAL_USER_ID"):
        return RedirectResponse("/", status_code=303)
    if authdb.session_user(session_token(request)):
        return RedirectResponse("/", status_code=303)
    return FileResponse(STATIC / "login.html")


@app.get("/certificado-ca")
def certificado_ca():
    certificado = DATA / "certs" / "ca.crt"
    if not certificado.is_file():
        raise HTTPException(status_code=404, detail="Certificado ainda não foi gerado.")
    return FileResponse(certificado, media_type="application/x-x509-ca-cert", filename="pocket-tts-local-ca.crt")


@app.get("/admin/users")
def admin_page(request: Request):
    try:
        actor = current_user(request)
    except HTTPException:
        return RedirectResponse("/login", status_code=303)
    if actor["role"] != "admin":
        return RedirectResponse("/", status_code=303)
    return FileResponse(STATIC / "admin.html")


@app.get("/api/auth/bootstrap")
def bootstrap_status():
    return {"open": authdb.bootstrap_open()}


@app.post("/api/auth/register")
def register(payload: UserPayload, response: Response):
    try:
        actor = authdb.create_user(payload.name, payload.email, payload.password, "admin", bootstrap=True)
    except (ValueError, Exception) as exc:
        if exc.__class__.__module__.startswith("psycopg"):
            raise HTTPException(status_code=409, detail="Não foi possível criar esta conta.") from exc
        raise HTTPException(status_code=409, detail=str(exc)) from exc
    token = authdb.create_session(actor["user_id"])
    importar_vozes_legadas(actor["user_id"])
    response.set_cookie(SESSION_COOKIE, token, httponly=True, secure=COOKIE_SECURE, samesite="strict", max_age=authdb.SESSION_HOURS * 3600, path="/")
    return {"status": "authenticated"}


@app.post("/api/auth/login")
def login(payload: LoginPayload, response: Response):
    actor = authdb.authenticate(payload.email, payload.password)
    if not actor:
        raise HTTPException(status_code=401, detail="E-mail ou senha inválidos.")
    token = authdb.create_session(actor["user_id"])
    response.set_cookie(SESSION_COOKIE, token, httponly=True, secure=COOKIE_SECURE, samesite="strict", max_age=authdb.SESSION_HOURS * 3600, path="/")
    return {"status": "authenticated"}


@app.post("/api/auth/logout", status_code=204)
def logout(request: Request, response: Response):
    authdb.revoke_session(session_token(request))
    response.delete_cookie(SESSION_COOKIE, path="/", secure=COOKIE_SECURE, samesite="strict")
    response.delete_cookie(LEGACY_SESSION_COOKIE, path="/", secure=COOKIE_SECURE, samesite="strict")


@app.get("/api/me")
def me(actor: dict = Depends(current_user)):
    return {key: actor[key] for key in ("user_id", "name", "email", "role")}


@app.get("/api/admin/users")
def users(actor: dict = Depends(admin_user)):
    return authdb.list_users()


@app.post("/api/admin/users", status_code=201)
def create_managed_user(payload: UserPayload, actor: dict = Depends(admin_user)):
    try:
        return authdb.create_user(payload.name, payload.email, payload.password, payload.role, actor_id=actor["user_id"])
    except Exception as exc:
        raise HTTPException(status_code=409, detail="E-mail já cadastrado ou dados inválidos.") from exc


@app.get("/api/status")
def status(actor: dict = Depends(current_user)):
    counts = authdb.user_counts(actor["user_id"])
    worker_sock = WORKSPACE / "var/run/voice_worker.sock"
    return {
        "status": "online",
        "engine": "Qwen3-TTS",
        "worker_online": worker_sock.is_socket(),
        "voices": counts["voices"],
        "outputs": counts["outputs"],
    }


_UPDATE_CACHE: dict = {"timestamp": 0.0, "data": {}}


@app.get("/api/system/update")
def checar_atualizacao(force: bool = False):
    now = time.monotonic()
    if not force and _UPDATE_CACHE["data"] and (now - _UPDATE_CACHE["timestamp"] < 600.0):
        return _UPDATE_CACHE["data"]
    try:
        script = WORKSPACE / "scripts/check_updates.sh"
        if script.is_file():
            res = subprocess.run([str(script), "--json"], capture_output=True, text=True, timeout=8)
            if res.returncode == 0:
                data = json.loads(res.stdout)
                _UPDATE_CACHE["timestamp"] = now
                _UPDATE_CACHE["data"] = data
                return data
    except Exception as exc:
        logging.getLogger("uvicorn.error").warning("Falha ao checar atualizações: %s", exc)

    ver = "0.3.0"
    v_file = WORKSPACE / "VERSION"
    if v_file.is_file():
        ver = v_file.read_text(encoding="utf-8").strip()
    fallback = {
        "current_version": f"v{ver}",
        "current_commit": "unknown",
        "latest_release_tag": f"v{ver}",
        "latest_release_name": f"v{ver}",
        "latest_release_date": "",
        "latest_release_url": "https://github.com/jpereiratrindade/sister-studio/releases",
        "commits_behind": 0,
        "update_available": False,
    }
    _UPDATE_CACHE["timestamp"] = now
    _UPDATE_CACHE["data"] = fallback
    return fallback


def obter_status_hardware() -> dict:
    socket_path = WORKSPACE / "var/run/voice_worker.sock"
    if socket_path.is_socket():
        try:
            import httpx
            transport = httpx.HTTPTransport(uds=str(socket_path))
            with httpx.Client(transport=transport, timeout=1.5) as client:
                res = client.get("http://worker/hardware")
                if res.status_code == 200:
                    return res.json()
        except Exception:
            pass
    try:
        from engines.hardware import detect_hardware_profile
        return detect_hardware_profile()
    except Exception:
        return {
            "profile": "constrained",
            "label": "Modo Adaptativo Leve (CPU Fallback)",
            "gpu": {"available": False, "name": "none"},
            "system_ram_mb": 8192,
            "cpu_cores": 4,
            "recommended_tts": "qwen3-tts-0.6b-base",
        }


@app.get("/api/system/hardware")
def system_hardware(actor: dict = Depends(current_user)):
    del actor
    return obter_status_hardware()


@app.get("/api/engines")
def engines(actor: dict = Depends(current_user)):
    del actor
    hw = obter_status_hardware()
    profile = hw.get("profile", "constrained")
    recommended = hw.get("recommended_tts", "qwen3-tts-1.7b-base")

    items = []
    qwen_ok = qwen_disponivel()
    cfg_models = [
        {"id": "qwen3-tts-0.6b-base", "label": "Qwen3-TTS 0.6B Base · PT-BR / Adaptativo", "profile": "balanced"},
        {"id": "qwen3-tts-1.7b-base", "label": "Qwen3-TTS 1.7B Base · PT-BR", "profile": "high_performance"},
    ]
    config_file = WORKSPACE / "config/voice_models.json"
    if config_file.is_file():
        try:
            cfg = json.loads(config_file.read_text(encoding="utf-8"))
            for entry in cfg.get("models", []):
                mid = entry.get("id")
                langs = [str(lang).lower() for lang in entry.get("languages", ["portuguese"])]
                if (
                    mid
                    and entry.get("custom_voice_required", True)
                    and "portuguese" in langs
                    and not any(m["id"] == mid for m in cfg_models)
                ):
                    cfg_models.append({
                        "id": mid,
                        "label": entry.get("label", mid),
                        "profile": entry.get("recommended_profile", "high_performance"),
                    })
        except Exception:
            pass

    for qm in cfg_models:
        items.append({
            "id": qm["id"],
            "label": qm["label"],
            "available": qwen_ok,
            "languages": ["portuguese"],
            "custom_voice_required": True,
            "hardware_tier": "gpu_recommended" if qm["profile"] == "high_performance" else "cpu_or_gpu",
            "recommended": recommended == qm["id"],
        })

    default_choice = recommended if any(it["id"] == recommended and it["available"] for it in items) else ("qwen3-tts-1.7b-base" if qwen_ok else "qwen3-tts-0.6b-base")

    return {
        "default": default_choice,
        "items": items,
        "hardware": hw,
    }


@app.get("/api/voices")
def listar_vozes(actor: dict = Depends(current_user)):
    customizadas = [
        {
            "value": f"profile:{item['profile_id']}",
            "label": item["name"],
            "speaker_name": item.get("speaker_name") or "",
            "language": item["language"],
            "speaker_reference_available": bool(item.get("reference_path") and Path(item["reference_path"]).is_file()),
            "engines": (
                list(QWEN_ENGINES)
                if item.get("reference_path") and Path(item["reference_path"]).is_file()
                and str(item.get("reference_text") or "").strip() else []
            ),
        }
        for item in vozes_com_rotulo(actor["user_id"])
    ]
    return {"languages": LANGUAGES, "custom": customizadas}


def record_labels(kind, owner, record_id=None, payload=None):
    tool = WORKSPACE / "apps/audio/build/sister_record_labels"
    if not tool.is_file() and record_id is None:
        return {}
    root = OUTPUTS if kind == "generation" else TRANSCRIPTION_JOBS
    command = [str(tool), str(root), str(validar_id(str(owner))), kind,
               "rename" if record_id else "list"]
    if record_id:
        command.append(str(validar_id(record_id)))
    try:
        result = subprocess.run(command, input=json.dumps(payload or {}), capture_output=True, text=True, timeout=10)
        data = json.loads(result.stdout)
    except (OSError, subprocess.TimeoutExpired, ValueError) as exc:
        raise HTTPException(503, "Catálogo de títulos indisponível.") from exc
    if result.returncode:
        raise HTTPException(data.get("status", 503), data.get("error", "Não foi possível salvar o título."))
    return data


@app.patch("/api/files/generated/{arquivo_id}")
def rename_generation(arquivo_id: str, payload: dict, actor: dict = Depends(current_user)):
    arquivo_id = validar_id(arquivo_id)
    if not authdb.generation_for(actor["user_id"], arquivo_id):
        raise HTTPException(404, "Locução não encontrada.")
    return record_labels("generation", actor["user_id"], arquivo_id, payload)


@app.get("/api/files")
def listar_arquivos(actor: dict = Depends(current_user)):
    outputs = [
        {
            "id": str(item["generation_id"]),
            "kind": "generation",
            "name": f"Locução · {str(item['text_content']).strip()[:60]}",
            "duration": item["duration_seconds"],
            "engine": item["engine"],
            "created_at": item["created_at"],
            "audio_url": f"/outputs/{item['generation_id']}.wav",
            "audio_download_url": f"/outputs/{item['generation_id']}.wav?download=true",
            "subtitle_url": f"/outputs/{item['generation_id']}.srt",
            "execution_url": f"/outputs/{item['generation_id']}.json"
            if Path(item["audio_path"]).with_suffix(".execution.json").is_file() else None,
            "fidelity_available": Path(item["audio_path"]).with_suffix(".execution.json").is_file(),
            "can_compare": str(item.get("voice_reference") or "").startswith("profile:"),
        }
        for item in authdb.generations_for(actor["user_id"])
    ]
    voices = [
        {
            "id": str(item["profile_id"]),
            "kind": "voice",
            "name": item["name"],
            "speaker_name": item.get("speaker_name") or "",
            "notes": item.get("notes") or "",
            "source_name": item["source_filename"],
            "language": item["language"],
            "created_at": item["created_at"],
            "reference_audio_url": f"/api/voices/{item['profile_id']}/reference"
            if item.get("reference_path") and Path(item["reference_path"]).is_file()
            else None,
        }
        for item in vozes_com_rotulo(actor["user_id"])
    ]
    labels = record_labels("generation", actor["user_id"])
    for output in outputs:
        label = labels.get(output["id"], {})
        output["name"] = label.get("title", output["name"])
        output["label_version"] = label.get("version", 0)
    return {"generated": outputs, "uploaded": voices}


@app.get("/api/voices/{profile_id}/metadata")
def consultar_metadados_voz(profile_id: str, actor: dict = Depends(current_user)):
    profile = authdb.voice_for(actor["user_id"], validar_id(profile_id))
    if not profile:
        raise HTTPException(status_code=404, detail="Perfil não encontrado.")
    return {"profile_id": str(profile["profile_id"]), "name": profile["name"],
            "speaker_name": profile.get("speaker_name") or "", "notes": profile.get("notes") or "",
            "language": profile["language"]}


@app.patch("/api/voices/{profile_id}/metadata")
def editar_metadados_voz(profile_id: str, payload: VoiceMetadata, actor: dict = Depends(current_user)):
    profile_id = validar_id(profile_id)
    if not authdb.voice_for(actor["user_id"], profile_id):
        raise HTTPException(status_code=404, detail="Perfil não encontrado.")
    values = validar_metadados_voz(payload.model_dump())
    result = authdb.update_voice_metadata(actor["user_id"], profile_id, **values)
    if not result:
        raise HTTPException(status_code=404, detail="Perfil não encontrado.")
    return result


@app.delete("/api/files/generated/{arquivo_id}", status_code=204)
def excluir_saida(arquivo_id: str, actor: dict = Depends(current_user)):
    arquivo_id = validar_id(arquivo_id)
    lock_path = OUTPUTS / str(actor["user_id"]) / f"{arquivo_id}.fidelity.lock"
    descriptor = None
    try:
        if lock_path.parent.is_dir():
            descriptor = os.open(lock_path, os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
            try:
                fcntl.flock(descriptor, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                raise HTTPException(status_code=409, detail="Aguarde a análise do áudio antes de excluir.")
        registro = authdb.delete_generation(actor["user_id"], arquivo_id)
        if not registro:
            raise HTTPException(status_code=404, detail="Arquivo não encontrado.")
        remover_arquivo_do_usuario(registro["audio_path"], OUTPUTS, actor["user_id"])
        remover_arquivo_do_usuario(registro["subtitle_path"], OUTPUTS, actor["user_id"])
        for stale in lock_path.parent.glob(f".{arquivo_id}.fidelity-*"):
            if stale.is_dir() and not stale.is_symlink():
                shutil.rmtree(stale)
        for suffix in (".execution.json", ".fidelity.json", ".fidelity.lock", ".label.json"):
            remover_arquivo_do_usuario(str(Path(registro["audio_path"]).with_suffix(suffix)), OUTPUTS, actor["user_id"])
        for suffix in (".label.json", ".fidelity.lock"):
            remover_arquivo_do_usuario(str(lock_path.parent / f"{arquivo_id}{suffix}"), OUTPUTS, actor["user_id"])
    finally:
        if descriptor is not None:
            os.close(descriptor)


@app.delete("/api/files/uploaded/{perfil_id}", status_code=204)
def excluir_perfil(perfil_id: str, actor: dict = Depends(current_user)):
    perfil_id = validar_id(perfil_id)
    registro = authdb.delete_voice(actor["user_id"], perfil_id)
    if not registro:
        raise HTTPException(status_code=404, detail="Arquivo não encontrado.")
    remover_arquivo_do_usuario(registro["file_path"], VOICES, actor["user_id"])
    if registro.get("reference_path"):
        remover_arquivo_do_usuario(registro["reference_path"], VOICES, actor["user_id"])
    safetensors_candidato = VOICES / str(actor["user_id"]) / f"{perfil_id}.pocket-tts.safetensors"
    if safetensors_candidato.is_file():
        remover_arquivo_do_usuario(str(safetensors_candidato), VOICES, actor["user_id"])


def gerar_audio(
    text: str = Form(...),
    language: str = Form("portuguese"),
    voice: str = Form("rafael"),
    paragraph_pause_ms: int = Form(650),
    temperature: float = Form(0.7),
    engine: str = Form("qwen3-tts-1.7b-base"),
    exaggeration: float = Form(0.5),
    cfg_weight: float = Form(0.5),
    actor: dict = Depends(current_user),
    non_streaming_mode: bool = Form(True),
    reference_transcript: str | None = Form(None),
    reference_confirmed: bool = Form(False),
    reference_audio_sha256: str = Form(""),
):
    non_streaming_mode = bool(non_streaming_mode.default if hasattr(non_streaming_mode, "default") else non_streaming_mode)
    reference_confirmed = bool(reference_confirmed.default if hasattr(reference_confirmed, "default") else reference_confirmed)
    reference_transcript = reference_transcript.default if hasattr(reference_transcript, "default") else reference_transcript
    reference_audio_sha256 = reference_audio_sha256.default if hasattr(reference_audio_sha256, "default") else reference_audio_sha256
    text = text.strip()
    paragraph_pause_ms = int(paragraph_pause_ms.default if hasattr(paragraph_pause_ms, "default") else paragraph_pause_ms)
    temperature = float(temperature.default if hasattr(temperature, "default") else temperature)
    exaggeration = float(exaggeration.default if hasattr(exaggeration, "default") else exaggeration)
    cfg_weight = float(cfg_weight.default if hasattr(cfg_weight, "default") else cfg_weight)
    engine = str(engine.default if hasattr(engine, "default") else engine)
    if not text:
        raise HTTPException(status_code=400, detail="Digite um texto para gerar o áudio.")
    if len(text) > MAX_TEXT_LENGTH:
        raise HTTPException(status_code=400, detail=f"O texto deve ter até {MAX_TEXT_LENGTH} caracteres.")
    if language not in LANGUAGES:
        raise HTTPException(status_code=400, detail="Idioma não suportado.")
    if not 0 <= paragraph_pause_ms <= 2500:
        raise HTTPException(status_code=400, detail="A pausa deve ficar entre 0 e 2.500 ms.")
    if not 0.3 <= temperature <= 1.2:
        raise HTTPException(status_code=400, detail="A expressividade deve ficar entre 0,3 e 1,2.")
    if not 0.2 <= cfg_weight <= 1.0:
        raise HTTPException(status_code=400, detail="A intensidade do condicionamento (CFG) deve ficar entre 0,2 e 1,0.")
    if not 0.25 <= exaggeration <= 2.0:
        raise HTTPException(status_code=400, detail="A entonação de prosódia (exagero) deve ficar entre 0,25 e 2,0.")
    if engine not in QWEN_ENGINES:
        raise HTTPException(status_code=400, detail="Motor de voz inválido.")
    if language != "portuguese":
        raise HTTPException(status_code=400, detail="O motor Qwen3-TTS aceita somente português nesta versão.")

    voice_reference = voice
    reference_path: Path | None = None
    reference_text = ""
    if voice.startswith("profile:"):
        profile_id = validar_id(voice.removeprefix("profile:"))
        perfil = authdb.voice_for(actor["user_id"], profile_id)
        if not perfil:
            raise HTTPException(status_code=400, detail="Perfil de voz inválido.")
        if perfil.get("reference_path"):
            reference_path = Path(perfil["reference_path"])
        reference_text = str(perfil.get("reference_text") or "").strip()
        if reference_path and reference_path.is_file():
            voice = str(reference_path)
        else:
            raise HTTPException(status_code=410, detail="Referência de áudio não encontrada para clonagem.")
    else:
        raise HTTPException(status_code=400, detail="O motor Qwen3-TTS exige um perfil com amostra de voz de referência.")

    if reference_transcript is not None:
        reference_text = reference_transcript.strip()
    if reference_path is None or not reference_path.is_file() or not reference_text:
        raise HTTPException(status_code=400, detail="Qwen exige perfil novo com transcrição exata da amostra.")
    inspecionar_referencia(str(actor["user_id"]), reference_path, reference_text,
                          confirmed=reference_confirmed, audio_sha256=reference_audio_sha256)
    arquivo_id = str(uuid.uuid4())
    user_output = OUTPUTS / str(actor["user_id"])
    user_output.mkdir(exist_ok=True)
    output_file = user_output / f"{arquivo_id}.wav"
    quantidade_paragrafos = len([item for item in re.split(r"\n\s*\n+", text) if item.strip()])
    segmentos = preparar_segmentos(text, paragraph_pause_ms)

    partes: list[Path] = []
    audios: list[np.ndarray] = []
    segmentos_srt: list[tuple[str, float, float]] = []
    sample_rate: int | None = None
    inference_result = None
    try:
        partes = [
            output_file if len(segmentos) == 1 else user_output / f"{arquivo_id}.part-{indice}.wav"
            for indice in range(len(segmentos))
        ]
        inference_result = executar_qwen(
            [(trecho, partes[indice]) for indice, (trecho, _) in enumerate(segmentos)],
            reference_path, reference_text,
            user_output / f"{arquivo_id}.request.json", engine=engine, temperature=temperature,
            non_streaming_mode=non_streaming_mode, reference_confirmed=reference_confirmed,
        )
        for indice, (trecho, pausa) in enumerate(segmentos):
            parte = partes[indice]
            if not parte.is_file():
                raise HTTPException(status_code=500, detail="O mecanismo não produziu o arquivo de áudio.")

            dados, taxa = sf.read(str(parte), dtype="float32", always_2d=True)
            if sample_rate is None:
                sample_rate = taxa
            elif taxa != sample_rate:
                raise HTTPException(status_code=500, detail="As partes do áudio possuem taxas incompatíveis.")
            audios.append(dados)
            # Pausas ao final do roteiro não acrescentam silêncio desnecessário.
            if indice == len(segmentos) - 1:
                pausa = 0.0
            segmentos_srt.append((trecho, len(dados) / taxa, pausa))
            if pausa:
                audios.append(np.zeros((round(taxa * pausa), dados.shape[1]), dtype=np.float32))

        if len(segmentos) > 1:
            sf.write(str(output_file), np.concatenate(audios), sample_rate, subtype="PCM_16")
    finally:
        for parte in partes:
            if parte != output_file and parte.exists():
                parte.unlink()

    if not output_file.is_file():
        raise HTTPException(status_code=500, detail="O mecanismo não produziu o arquivo de áudio.")

    srt_file = output_file.with_suffix(".srt")
    gerar_srt_segmentado(segmentos_srt, srt_file)
    duracao = round(sf.info(str(output_file)).duration, 1)
    execution_url = None
    if engine in QWEN_ENGINES and isinstance(inference_result, dict) and inference_result.get("execution"):
        evidence = {
            "engine": engine, "worker": inference_result["execution"],
            "segments": [{"text": text, "duration_seconds": duration, "pause_after_seconds": pause}
                         for text, duration, pause in segmentos_srt],
        }
        try:
            subprocess.run(
                [str(VOICE_EXECUTION_TOOL), str(OUTPUTS), str(actor["user_id"]), arquivo_id],
                input=json.dumps(evidence), capture_output=True, text=True, check=True, timeout=10,
            )
        except (OSError, subprocess.SubprocessError) as exc:
            output_file.unlink(missing_ok=True)
            srt_file.unlink(missing_ok=True)
            raise HTTPException(status_code=503, detail="Não foi possível registrar a execução. Compile o módulo de áudio antes de gerar a voz.") from exc
        execution_url = f"/outputs/{arquivo_id}.json"
    try:
        authdb.add_generation((arquivo_id, actor["user_id"], text, language, voice_reference, paragraph_pause_ms, temperature, duracao, str(output_file), str(srt_file), engine))
    except Exception:
        output_file.unlink(missing_ok=True)
        srt_file.unlink(missing_ok=True)
        output_file.with_suffix(".execution.json").unlink(missing_ok=True)
        raise
    fidelity_status = "unavailable"
    if execution_url:
        try:
            fidelity_status = analisar_fidelidade(arquivo_id, str(actor["user_id"]))["status"]
        except HTTPException:
            logging.getLogger("uvicorn.error").warning("Análise de saída indisponível; WAV preservado.")
    return {
        "id": arquivo_id,
        "audio_url": f"/outputs/{arquivo_id}.wav",
        "audio_download_url": f"/outputs/{arquivo_id}.wav?download=true",
        "subtitle_url": f"/outputs/{arquivo_id}.srt",
        "duration": duracao,
        "paragraphs": quantidade_paragrafos,
        "paragraph_pause_ms": paragraph_pause_ms if quantidade_paragrafos > 1 else 0,
        "directed_pauses": sum(1 for _, pausa in segmentos[:-1] if pausa > 0),
        "engine": engine,
        "execution_url": execution_url,
        "fidelity_available": execution_url is not None,
        "fidelity_status": fidelity_status,
        "human_approval": "pending",
        "can_compare": voice_reference.startswith("profile:") and reference_path is not None and reference_path.is_file(),
    }


def voice_job(action: str, owner: str, job_id: str = "", result: dict | None = None):
    owner = str(validar_id(str(owner)))
    args = [str(VOICE_JOBS_TOOL), str(VOICE_JOBS), owner, action]
    if job_id:
        args.append(str(validar_id(job_id)))
    if action == "start":
        args.append(str(os.getpid()))
    try:
        response = subprocess.run(
            args, input=json.dumps(result) if result is not None else None,
            capture_output=True, text=True, timeout=5,
        )
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise HTTPException(status_code=503, detail="Controle de execução indisponível. Compile o módulo de áudio antes de gerar a voz.") from exc
    if response.returncode == 73:
        raise HTTPException(status_code=409, detail="Já existe uma locução em execução. Acompanhe ou interrompa a execução atual.")
    if response.returncode != 0:
        raise HTTPException(status_code=503, detail="Não foi possível consultar o controle de execução.")
    return json.loads(response.stdout)


@app.get("/api/voice-jobs/active")
def active_voice_job(actor: dict = Depends(current_user)):
    return voice_job("active", str(actor["user_id"]))


@app.get("/api/voice-jobs/{job_id}")
def get_voice_job(job_id: str, actor: dict = Depends(current_user)):
    return voice_job("status", str(actor["user_id"]), job_id)


@app.post("/api/voice-jobs/{job_id}/cancel")
def cancel_voice_job(job_id: str, actor: dict = Depends(current_user)):
    return voice_job("cancel", str(actor["user_id"]), job_id)


@app.post("/api/generate")
def gerar_audio_monitorado(
    text: str = Form(...), language: str = Form("portuguese"), voice: str = Form("rafael"),
    paragraph_pause_ms: int = Form(650), temperature: float = Form(0.7),
    engine: str = Form("qwen3-tts-1.7b-base"), exaggeration: float = Form(0.5), cfg_weight: float = Form(0.5),
    job_id: str = Form(""), actor: dict = Depends(current_user),
    non_streaming_mode: bool = Form(True), reference_transcript: str | None = Form(None),
    reference_confirmed: bool = Form(False), reference_audio_sha256: str = Form(""),
):
    # The C++ control owns lifecycle state; this adapter only executes inference.
    tracked = engine in QWEN_ENGINES
    owner = str(actor["user_id"])
    if tracked:
        job_id = str(validar_id(job_id)) if job_id else str(uuid.uuid4())
        voice_job("start", owner, job_id)
    token = _CANCEL_FILE.set(str(VOICE_JOBS / owner / job_id / "cancel") if tracked else "")
    try:
        result = gerar_audio(text, language, voice, paragraph_pause_ms, temperature, engine, exaggeration, cfg_weight, actor,
            non_streaming_mode=non_streaming_mode, reference_transcript=reference_transcript,
            reference_confirmed=reference_confirmed, reference_audio_sha256=reference_audio_sha256)
        if tracked:
            voice_job("complete", owner, job_id, result)
        return result
    except Exception:
        if tracked:
            voice_job("fail", owner, job_id)
        raise
    finally:
        _CANCEL_FILE.reset(token)


@app.post("/voice/export")
def exportar_voz(voice_file: UploadFile = File(...), language: str = Form("portuguese"), reference_text: str = Form(""), actor: dict = Depends(current_user),
                 profile_name: str = Form(""), speaker_name: str = Form(""), notes: str = Form("")):
    if language not in LANGUAGES:
        raise HTTPException(status_code=400, detail="Idioma não suportado.")
    extensao = Path(voice_file.filename or "voz.wav").suffix.lower()
    if extensao not in SUPPORTED_VOICE_EXTENSIONS:
        raise HTTPException(status_code=400, detail="Formato de áudio não suportado.")
    reference_text = re.sub(r"\s+", " ", reference_text.strip())
    if len(reference_text) > 2_000:
        raise HTTPException(status_code=400, detail="A transcrição deve ter até 2.000 caracteres.")
    values = {key: value.default if hasattr(value, "default") else value for key, value in
              (("name", profile_name), ("speaker_name", speaker_name), ("notes", notes))}
    if not values["name"].strip():
        values["name"] = authdb.next_voice_name(actor["user_id"])
    values = validar_metadados_voz(values)

    user_voice = VOICES / str(actor["user_id"])
    user_voice.mkdir(exist_ok=True)
    profile_id = uuid.uuid4()
    raw_path = user_voice / f"{uuid.uuid4()}_upload{extensao}"
    normalized_path = user_voice / f"{profile_id}.reference.wav"
    tamanho = 0
    metadata: dict = {}
    try:
        with raw_path.open("wb") as destino:
            while chunk := voice_file.file.read(1024 * 1024):
                tamanho += len(chunk)
                if tamanho > MAX_VOICE_SIZE:
                    raise HTTPException(status_code=413, detail="O arquivo deve ter no máximo 50 MB.")
                destino.write(chunk)
        # Normalização canônica neutra (PCM 24 kHz mono)
        metadata = normalizar_amostra_voz(raw_path, normalized_path)
    except Exception:
        normalized_path.unlink(missing_ok=True)
        raise
    finally:
        raw_path.unlink(missing_ok=True)

    transcription_data = None
    if not reference_text:
        # Auto-transcrição local via ASR Whisper caso o usuário não tenha digitado
        try:
            transcription_data = transcrever_via_worker(normalized_path, language=language)
            if transcription_data and transcription_data.get("text"):
                reference_text = transcription_data["text"]
        except Exception:
            pass
    try:
        authdb.add_voice(
            profile_id,
            actor["user_id"],
            values["name"],
            language,
            normalized_path,
            voice_file.filename,
            normalized_path,
            metadata,
            reference_text or None,
            speaker_name=values["speaker_name"], notes=values["notes"],
        )
    except Exception:
        normalized_path.unlink(missing_ok=True)
        raise

    return {
        "voice_path": f"profile:{profile_id}",
        "voice_id": str(profile_id),
        "name": values["name"], "speaker_name": values["speaker_name"], "notes": values["notes"],
        "sample": metadata,
        "reference_retained": True,
        "message": "Perfil de voz criado com sucesso.",
    }


def gerar_srt(chunks: list[dict]) -> str:
    """Converte lista de chunks do Whisper com timestamps em formato SRT."""
    if not chunks:
        return ""
    linhas = []
    for idx, c in enumerate(chunks, 1):
        ts = c.get("timestamp") or (0.0, 0.0)
        start = ts[0] if ts[0] is not None else 0.0
        end = ts[1] if ts[1] is not None else (start + 2.0)
        def fmt(s: float) -> str:
            hrs = int(s // 3600)
            mins = int((s % 3600) // 60)
            secs = int(s % 60)
            millis = int(round((s - int(s)) * 1000))
            return f"{hrs:02d}:{mins:02d}:{secs:02d},{millis:03d}"
        texto = c.get("text", "").strip()
        linhas.append(f"{idx}\n{fmt(start)} --> {fmt(end)}\n{texto}\n")
    return "\n".join(linhas)


def transcription_job(action, owner, job_id="", result=None, audio_path=None):
    args = [str(VOICE_JOBS_TOOL), str(TRANSCRIPTION_JOBS), str(validar_id(str(owner))), action]
    if job_id:
        args.append(str(validar_id(job_id)))
    if action == "start":
        args.append(str(os.getpid()))
    if action == "attach-audio":
        args.extend([str(audio_path), str(VOICES)])
    try:
        response = subprocess.run(args, input=json.dumps(result) if result is not None else None,
                                  capture_output=True, text=True, timeout=10)
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise HTTPException(503, "Controle de transcrição indisponível.") from exc
    if response.returncode == 74:
        raise HTTPException(400, "Revisão inválida. Confira nomes, trechos e referências de 2 a 30 segundos.")
    if response.returncode == 75:
        raise HTTPException(409, "Outra aba salvou uma revisão mais recente. Exporte sua revisão antes de reabrir a transcrição.")
    if response.returncode == 76:
        raise HTTPException(404, "Transcrição concluída não encontrada.")
    if response.returncode == 73:
        raise HTTPException(409, "Já existe uma transcrição em execução. Acompanhe ou cancele a atual.")
    if response.returncode:
        raise HTTPException(503, "Controle de transcrição indisponível.")
    return json.loads(response.stdout)


@app.get("/api/transcription-jobs/active")
def active_transcription_job(actor: dict = Depends(current_user)):
    return transcription_job("active", actor["user_id"])


@app.get("/api/transcription-jobs")
def list_transcription_jobs(actor: dict = Depends(current_user)):
    jobs = transcription_job("list", actor["user_id"])
    labels = record_labels("transcription", actor["user_id"])
    for job in jobs:
        label = labels.get(job["id"], {})
        job["title"] = label.get("title")
        job["label_version"] = label.get("version", 0)
    return jobs


@app.patch("/api/transcription-jobs/{job_id}/title")
def rename_transcription(job_id: str, payload: dict, actor: dict = Depends(current_user)):
    job_id = validar_id(job_id)
    if not transcription_job("status", actor["user_id"], job_id):
        raise HTTPException(404, "Transcrição não encontrada.")
    return record_labels("transcription", actor["user_id"], job_id, payload)


@app.delete("/api/transcription-jobs/{job_id}")
def delete_transcription_job(job_id: str, actor: dict = Depends(current_user)):
    return transcription_job("delete", actor["user_id"], job_id)


@app.get("/api/transcription-jobs/{job_id}")
def get_transcription_job(job_id: str, actor: dict = Depends(current_user)):
    return transcription_job("status", actor["user_id"], job_id)


@app.post("/api/transcription-jobs/{job_id}/cancel")
def cancel_transcription_job(job_id: str, actor: dict = Depends(current_user)):
    return transcription_job("cancel", actor["user_id"], job_id)


@app.get("/api/transcription-jobs/{job_id}/audio")
def transcription_job_audio(job_id: str, actor: dict = Depends(current_user)):
    state = transcription_job("status", actor["user_id"], job_id)
    if not state or not state.get("audio_available"):
        raise HTTPException(404, "Áudio desta transcrição indisponível.")
    audio = TRANSCRIPTION_JOBS / str(validar_id(str(actor["user_id"]))) / str(validar_id(job_id)) / "audio.wav"
    return FileResponse(audio, media_type="audio/wav", headers={"Cache-Control": "private, no-store"})


def tracked_transcription(function):
    @functools.wraps(function)
    def execute(*args, **kwargs):
        requested = kwargs.get("job_id", "")
        if not isinstance(requested, str) or not requested:
            return function(*args, **kwargs)  # Compatibility with existing clients.
        owner = str(kwargs["actor"]["user_id"])
        job_id = str(validar_id(requested))
        transcription_job("start", owner, job_id)
        token = _TRANSCRIBE_CANCEL.set(str(TRANSCRIPTION_JOBS / owner / job_id / "cancel"))
        try:
            result = function(*args, **kwargs)
            state = transcription_job("status", owner, job_id)
            if state["status"] == "cancelling":
                raise HTTPException(409, "Transcrição cancelada.")
            transcription_job("complete", owner, job_id, result)
            return result
        except Exception as exc:
            state = transcription_job("fail", owner, job_id)
            if state and state.get("status") == "cancelled":
                raise HTTPException(409, "Transcrição cancelada pelo usuário.") from exc
            raise
        finally:
            _TRANSCRIBE_CANCEL.reset(token)
    return execute


@app.put("/api/transcription-jobs/{job_id}/review")
def save_transcription_review(job_id: str, payload: dict, actor: dict = Depends(current_user)):
    return transcription_job("save-review", actor["user_id"], job_id, payload)


@app.post("/api/transcription-jobs/{source_job_id}/identify")
@tracked_transcription
def identify_transcription_references(source_job_id: str, job_id: str = Form(...), actor: dict = Depends(current_user)):
    owner = str(actor["user_id"])
    source_job_id = str(validar_id(source_job_id))
    source = transcription_job("status", owner, source_job_id)
    if not source or source.get("status") != "completed" or not source.get("audio_available"):
        raise HTTPException(404, "Transcrição com áudio salvo não encontrada.")
    if not source.get("result", {}).get("speaker_analysis", {}).get("confirmed_references"):
        raise HTTPException(400, "Salve amostras confirmadas antes de identificar os participantes.")
    (VOICES / owner).mkdir(exist_ok=True)
    transcription_job("attach-audio", owner, job_id, audio_path=TRANSCRIPTION_JOBS / owner / source_job_id / "audio.wav")
    result = subprocess.run([str(VOICE_SPEAKERS_TOOL), str(VOICES), owner, str(WORKSPACE / "var/run/voice_worker.sock"), str(BASE / "var/voices")],
        input=json.dumps({"source_job_id": source_job_id, "jobs_root": str(TRANSCRIPTION_JOBS), "identify_references": True,
            "diarization_models": str(Path(os.getenv("SISTER_STUDIO_MODEL_DIR", WORKSPACE / "var/models")) / "diarization"),
            "cancel_file": _TRANSCRIBE_CANCEL.get()}), capture_output=True, text=True)
    if result.returncode:
        raise HTTPException(503, "Identificação não concluída. Verifique o motor local e as referências salvas.")
    return json.loads(result.stdout)


@app.post("/api/transcription-jobs/{source_job_id}/reanalyze")
@tracked_transcription
def reanalyze_transcription(source_job_id: str, job_id: str = Form(...), expected_speakers: int = Form(0),
                           actor: dict = Depends(current_user)):
    if not isinstance(expected_speakers, int) or not 0 <= expected_speakers <= 8:
        raise HTTPException(400, "Informe de 1 a 8 pessoas esperadas ou deixe a contagem automática.")
    source_job_id = str(validar_id(source_job_id))
    owner = str(actor["user_id"])
    source = transcription_job("status", owner, source_job_id)
    if not source or source.get("status") != "completed" or not source.get("audio_available"):
        raise HTTPException(404, "Transcrição com áudio salvo não encontrada.")
    if source.get("result", {}).get("timestamp_granularity") != "word":
        raise HTTPException(400, "Esta transcrição precisa ser refeita com tempos por palavra antes de separar falantes.")
    (VOICES / owner).mkdir(exist_ok=True)
    transcription_job("attach-audio", owner, job_id, audio_path=TRANSCRIPTION_JOBS / owner / source_job_id / "audio.wav")
    result = subprocess.run([str(VOICE_SPEAKERS_TOOL), str(VOICES), owner, str(WORKSPACE / "var/run/voice_worker.sock"), str(BASE / "var/voices")],
        input=json.dumps({"source_job_id": source_job_id, "jobs_root": str(TRANSCRIPTION_JOBS), "profiles": [], "diarize": True,
            "expected_speakers": expected_speakers, "diarization_models": str(Path(os.getenv("SISTER_STUDIO_MODEL_DIR", WORKSPACE / "var/models")) / "diarization"),
            "cancel_file": _TRANSCRIBE_CANCEL.get()}), capture_output=True, text=True)
    if result.returncode:
        raise HTTPException(503, "Não foi possível concluir a separação por turnos. Verifique instalação do motor de diarização.")
    return json.loads(result.stdout)


@app.post("/api/transcribe")
@tracked_transcription
def transcrever_audio(
    audio_file: UploadFile = File(...),
    language: str = Form("portuguese"),
    actor: dict = Depends(current_user),
    job_id: str = Form(""),
):
    extensao = Path(audio_file.filename or "audio.wav").suffix.lower()
    if extensao not in SUPPORTED_TRANSCRIPTION_EXTENSIONS:
        raise HTTPException(status_code=400, detail="Formato de áudio ou vídeo não suportado.")

    user_voice = VOICES / str(actor["user_id"])
    user_voice.mkdir(exist_ok=True)
    raw_path = user_voice / f"transcribe_{uuid.uuid4()}{extensao}"
    normalized_path = user_voice / f"transcribe_{uuid.uuid4()}.wav"
    try:
        with raw_path.open("xb") as destino:
            raw_path.chmod(0o600)
            while chunk := audio_file.file.read(1024 * 1024):
                destino.write(chunk)
        normalized_path.touch(mode=0o600, exist_ok=False)
        normalizar_amostra_voz(raw_path, normalized_path, allow_long=True)
        if isinstance(job_id, str) and job_id:
            transcription_job("attach-audio", actor["user_id"], job_id, audio_path=normalized_path)
        info = transcrever_via_worker(normalized_path, language=language)
        if not info or not info.get("text"):
            raise HTTPException(
                status_code=503,
                detail="Serviço de transcrição automática ASR indisponível no momento.",
            )
        chunks = info.get("chunks", [])
        return {
            "text": info["text"],
            "chunks": chunks,
            "srt": gerar_srt(chunks),
            "audio_seconds": info.get("audio_seconds"),
            "transcription_seconds": info.get("transcription_seconds"),
            "realtime_factor": info.get("realtime_factor"),
        }
    finally:
        raw_path.unlink(missing_ok=True)
        normalized_path.unlink(missing_ok=True)


@app.post("/api/transcribe-speakers")
@tracked_transcription
def transcrever_com_vozes(
    audio_file: UploadFile = File(...),
    language: str = Form("portuguese"),
    profile_ids: str = Form(...),
    actor: dict = Depends(current_user),
    job_id: str = Form(""),
    speaker_names: str = Form("{}"),
    diarize: bool = Form(False),
    expected_speakers: int = Form(0),
):
    """Owner-scoped upload bridge. C++ orchestrates ASR and speaker matching."""
    try:
        diarize = diarize.default if hasattr(diarize, "default") else diarize
        expected_speakers = expected_speakers.default if hasattr(expected_speakers, "default") else expected_speakers
        if not isinstance(expected_speakers, int) or not 0 <= expected_speakers <= 8 or (expected_speakers and not diarize):
            raise HTTPException(400, "Informe de 1 a 8 pessoas esperadas com separação de falantes ativada.")
        selected = json.loads(profile_ids)
        if not isinstance(selected, list) or not (0 if diarize else 1) <= len(selected) <= 12 or not all(isinstance(item, str) for item in selected):
            raise ValueError()
        selected = list(dict.fromkeys(validar_id(item) for item in selected))
        speaker_names = speaker_names.default if hasattr(speaker_names, "default") else speaker_names
        names = json.loads(speaker_names)
        if not isinstance(names, dict) or len(names) > 12 or any(
            key not in selected or not isinstance(value, str) or not value.strip() or len(value) > 160
            for key, value in names.items()
        ):
            raise ValueError()
    except (ValueError, TypeError):
        raise HTTPException(status_code=400, detail="Selecione de 1 a 12 perfis vocais para esta transcrição.")
    profiles = []
    for profile_id in selected:
        profile = authdb.voice_for(actor["user_id"], profile_id)
        if not profile or not profile.get("reference_path"):
            raise HTTPException(status_code=404, detail="Referência vocal indisponível.")
        # Reuse the reference boundary's path/owner validation, including legacy media.
        inspecionar_referencia(str(actor["user_id"]), Path(profile["reference_path"]), "")
        profiles.append({"profile_id": profile_id, "label": profile["name"], "audio_path": profile["reference_path"]})
        declared_name = names.get(profile_id) or profile.get("speaker_name") or ""
        if declared_name:
            profiles[-1]["speaker_name"] = declared_name.strip()
    extension = Path(audio_file.filename or "audio.wav").suffix.lower()
    if extension not in SUPPORTED_TRANSCRIPTION_EXTENSIONS:
        raise HTTPException(status_code=400, detail="Formato de áudio ou vídeo não suportado.")
    owner = VOICES / str(actor["user_id"])
    owner.mkdir(exist_ok=True)
    raw = owner / f"transcribe_{uuid.uuid4()}{extension}"
    normalized = owner / f"transcribe_{uuid.uuid4()}.wav"
    try:
        size = 0
        with raw.open("xb") as target:
            raw.chmod(0o600)
            while chunk := audio_file.file.read(1024 * 1024):
                size += len(chunk)
                if size > MAX_TRANSCRIPTION_SIZE:
                    raise HTTPException(status_code=413, detail="O arquivo de áudio ou vídeo deve ter até 100 MB.")
                target.write(chunk)
        normalized.touch(mode=0o600, exist_ok=False)
        normalizar_amostra_voz(raw, normalized, allow_long=True)
        normalized.chmod(0o600)
        if sf.info(normalized).duration > MAX_TRANSCRIPTION_DURATION:
            raise HTTPException(status_code=400, detail="A comparação de falantes aceita até 3 horas de áudio.")
        if isinstance(job_id, str) and job_id:
            transcription_job("attach-audio", actor["user_id"], job_id, audio_path=normalized)
        try:
            result = subprocess.run(
                [str(VOICE_SPEAKERS_TOOL), str(VOICES), str(actor["user_id"]),
                 str(WORKSPACE / "var/run/voice_worker.sock"), str(BASE / "var/voices")],
                input=json.dumps({"audio_path": str(normalized), "language": language, "profiles": profiles, "diarize": diarize, "expected_speakers": expected_speakers,
                    "diarization_models": str(Path(os.getenv("SISTER_STUDIO_MODEL_DIR", WORKSPACE / "var/models")) / "diarization"), "cancel_file": _TRANSCRIBE_CANCEL.get()}),
                capture_output=True, text=True,
            )
        except OSError as exc:
            raise HTTPException(status_code=503, detail="Comparação de falantes indisponível. Compile o módulo de áudio.") from exc
        if result.returncode != 0:
            raise HTTPException(status_code=503, detail="Não foi possível concluir análise vocal. Verifique estado do trabalho e instalação do motor de diarização.")
        info = json.loads(result.stdout)
        return info
    finally:
        raw.unlink(missing_ok=True)
        normalized.unlink(missing_ok=True)


@app.get("/outputs/{arquivo_id}.{extensao}")
def baixar_saida(
    arquivo_id: str,
    extensao: str,
    download: bool = False,
    actor: dict = Depends(current_user),
):
    if extensao not in {"wav", "srt", "json"}:
        raise HTTPException(status_code=404, detail="Arquivo não encontrado.")
    arquivo_id = validar_id(arquivo_id)
    registro = authdb.generation_for(actor["user_id"], arquivo_id)
    if not registro:
        raise HTTPException(status_code=404, detail="Arquivo não encontrado.")
    arquivo = Path(registro["audio_path"] if extensao == "wav" else registro["subtitle_path"])
    if extensao == "json":
        arquivo = Path(registro["audio_path"]).with_suffix(".execution.json")
    if not arquivo.is_file():
        raise HTTPException(status_code=404, detail="Arquivo não encontrado.")
    media_type = "audio/wav" if extensao == "wav" else "application/x-subrip"
    nome = "audio-pocket-tts.wav" if extensao == "wav" else "legenda-pocket-tts.srt"
    if extensao == "json":
        media_type, nome = "application/json", f"execucao-{arquivo_id}.json"
    return FileResponse(
        arquivo,
        media_type=media_type,
        filename=nome,
        content_disposition_type="attachment" if download or extensao in {"srt", "json"} else "inline",
    )


@app.get("/api/voices/{profile_id}/reference")
def baixar_referencia_voz(
    profile_id: str,
    download: bool = False,
    actor: dict = Depends(current_user),
):
    profile_uuid = validar_id(profile_id)
    perfil = authdb.voice_for(actor["user_id"], profile_uuid)
    if not perfil or not perfil.get("reference_path"):
        raise HTTPException(status_code=404, detail="Referência de áudio não encontrada.")
    caminho = Path(perfil["reference_path"])
    if not caminho.is_file():
        raise HTTPException(status_code=404, detail="Arquivo de referência não disponível.")
    return FileResponse(
        caminho,
        media_type="audio/wav",
        filename=f"referencia-{profile_id}.wav",
        content_disposition_type="attachment" if download else "inline",
    )


@app.get("/api/voices/{profile_id}/reference-details")
def detalhes_referencia(profile_id: str, actor: dict = Depends(current_user)):
    profile_uuid = validar_id(profile_id)
    profile = authdb.voice_for(actor["user_id"], profile_uuid)
    if not profile or not profile.get("reference_path"):
        raise HTTPException(status_code=404, detail="Referência de áudio não encontrada.")
    details = inspecionar_referencia(str(actor["user_id"]), Path(profile["reference_path"]),
                                     str(profile.get("reference_text") or ""))
    return {**details, "profile_id": profile_uuid, "audio_url": f"/api/voices/{profile_uuid}/reference"}


def fidelity_paths(generation_id: str, actor: dict) -> tuple[str, Path, Path]:
    gen_uuid = validar_id(generation_id)
    record = authdb.generation_for(actor["user_id"], gen_uuid)
    if not record or not Path(record["audio_path"]).is_file():
        raise HTTPException(status_code=404, detail="Locução não encontrada.")
    audio = Path(record["audio_path"])
    return gen_uuid, audio.with_suffix(".fidelity.json"), audio.with_suffix(".execution.json")


@app.get("/api/generations/{generation_id}/fidelity")
def obter_fidelidade(generation_id: str, download: bool = False, actor: dict = Depends(current_user)):
    gen_uuid, report, _ = fidelity_paths(generation_id, actor)
    if not report.is_file():
        raise HTTPException(status_code=404, detail="O áudio ainda não possui análise de fidelidade.")
    if download:
        return FileResponse(report, media_type="application/json", filename=f"fidelidade-{gen_uuid}.json")
    return json.loads(report.read_text(encoding="utf-8"))


@app.post("/api/generations/{generation_id}/fidelity")
def avaliar_fidelidade(generation_id: str, actor: dict = Depends(current_user)):
    gen_uuid, _, execution = fidelity_paths(generation_id, actor)
    if not execution.is_file():
        raise HTTPException(status_code=409, detail="Esta locução não possui os segmentos registrados para análise.")
    analisar_fidelidade(gen_uuid, str(actor["user_id"]))
    return obter_fidelidade(gen_uuid, actor=actor)


@app.post("/api/generations/{generation_id}/fidelity/review")
def revisar_fidelidade(generation_id: str, payload: FidelityReview, actor: dict = Depends(current_user)):
    gen_uuid, report, _ = fidelity_paths(generation_id, actor)
    if not report.is_file():
        raise HTTPException(status_code=404, detail="Analise o áudio antes de registrar a revisão.")
    analisar_fidelidade(gen_uuid, str(actor["user_id"]), review=payload.model_dump())
    return obter_fidelidade(gen_uuid, actor=actor)


@app.post("/api/generations/{generation_id}/fidelity/approve")
def aprovar_fidelidade(generation_id: str, actor: dict = Depends(current_user)):
    gen_uuid, report, _ = fidelity_paths(generation_id, actor)
    if not report.is_file():
        raise HTTPException(status_code=404, detail="Confira a fala antes de aprovar.")
    analisar_fidelidade(gen_uuid, str(actor["user_id"]), approve=True)
    return obter_fidelidade(gen_uuid, actor=actor)


@app.get("/api/generations/{generation_id}/comparison")
def comparar_geracao(
    generation_id: str,
    actor: dict = Depends(current_user),
    neural: bool = False,
    transcribe: bool = False,
):
    gen_uuid = validar_id(generation_id)
    registro = authdb.generation_for(actor["user_id"], gen_uuid)
    if not registro:
        raise HTTPException(status_code=404, detail="Locução não encontrada.")

    voice_ref = str(registro.get("voice_reference") or "")
    if not voice_ref.startswith("profile:"):
        return {
            "available": False,
            "message": "A comparação de voz está disponível apenas para locuções com perfil clonado.",
        }

    profile_id = voice_ref.removeprefix("profile:")
    perfil = authdb.voice_for(actor["user_id"], validar_id(profile_id))
    if not perfil or not perfil.get("reference_path"):
        return {
            "available": False,
            "message": "O perfil associado não possui arquivo de referência WAV preservado.",
        }

    reference_path = Path(perfil["reference_path"])
    audio_path = Path(registro["audio_path"])
    if not reference_path.is_file() or not audio_path.is_file():
        raise HTTPException(status_code=404, detail="Arquivos de áudio para comparação indisponíveis.")

    binary = WORKSPACE / "apps/audio/build/sister_voice_quality"
    if not binary.is_file():
        raise HTTPException(status_code=503, detail="O módulo de métricas precisa ser compilado.")
    features = {"speaker": {"available": False}, "transcription": {"available": False}}
    if neural:
        import httpx
        try:
            transport = httpx.HTTPTransport(uds=str(WORKSPACE / "var/run/voice_worker.sock"))
            with httpx.Client(transport=transport, timeout=httpx.Timeout(10, read=None)) as client:
                response = client.post("http://worker/quality-features", json={
                    "reference": str(reference_path), "candidate": str(audio_path), "transcribe": transcribe,
                })
                if response.status_code == 503:
                    raise HTTPException(status_code=503, detail="O motor está ocupado. Aguarde a locução terminar antes de avaliar.")
                if response.status_code == 200:
                    features = response.json()
        except httpx.RequestError:
            pass
    analysis_root = WORKSPACE / "var/run/voice_analysis"
    analysis_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=analysis_root) as directory:
        temporary = Path(directory)
        command = [str(binary), "--reference", str(reference_path), "--candidate", str(audio_path)]
        speaker = features.get("speaker", {})
        transcript = features.get("transcription", {})
        if speaker.get("available"):
            for key, flag in (("reference_embedding", "--reference-embedding"), ("candidate_embedding", "--candidate-embedding")):
                target = temporary / key
                target.write_text(" ".join(str(value) for value in speaker[key]), encoding="utf-8")
                command += [flag, str(target)]
        if transcript.get("available") and str(registro.get("text_content") or "").strip():
            expected, recognized = temporary / "expected.txt", temporary / "recognized.txt"
            expected.write_text(PAUSE_MARKER.sub("", registro["text_content"]), encoding="utf-8")
            recognized.write_text(transcript["text"], encoding="utf-8")
            command += ["--expected-file", str(expected), "--recognized-file", str(recognized)]
        try:
            completed = subprocess.run(command, capture_output=True, text=True, check=True, timeout=30)
            report = json.loads(completed.stdout)
        except (subprocess.SubprocessError, ValueError, OSError) as exc:
            raise HTTPException(status_code=502, detail="Não foi possível analisar os arquivos de áudio.") from exc
    report["speaker"]["model"] = speaker.get("model")
    report["speaker"]["revision"] = speaker.get("revision")
    report["pronunciation"]["asr_model"] = transcript.get("model")
    if report["pronunciation"]["available"]:
        report["pronunciation"]["recognized_text"] = transcript["text"]
        report["pronunciation"]["expected_text"] = PAUSE_MARKER.sub("", registro["text_content"])
    return {
        "available": True, "reference_audio_url": f"/api/voices/{profile_id}/reference",
        "cloned_audio_url": f"/outputs/{generation_id}.wav", "voice_name": perfil["name"],
        "engine": registro.get("engine", "qwen3-tts-1.7b-base"), "quality": report,
    }


# Compatibilidade com clientes da primeira versão.
@app.post("/tts")
def gerar_audio_legado(
    text: str = Form(...), language: str = Form("portuguese"), voice: str = Form("rafael"), actor: dict = Depends(current_user)
):
    resultado = gerar_audio(
        text=text,
        language=language,
        voice=voice,
        paragraph_pause_ms=0,
        temperature=0.7,
        engine="qwen3-tts-1.7b-base",
        actor=actor,
    )
    arquivo = Path(authdb.generation_for(actor["user_id"], resultado["id"])["audio_path"])
    return FileResponse(arquivo, media_type="audio/wav", filename="audio.wav")
