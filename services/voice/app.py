import json
import logging
import os
import re
import shutil
import subprocess
import sys
import uuid
from pathlib import Path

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
CHATTERBOX_VENV = Path(
    os.getenv("CHATTERBOX_VENV_DIR", WORKSPACE / "var/venvs/chatterbox-pt-br")
).resolve()
CHATTERBOX_ROOT = Path(
    os.getenv("CHATTERBOX_PT_BR_ROOT", WORKSPACE / "var/models/chatterbox-pt-br-space")
).resolve()
CHATTERBOX_ADAPTER = BASE / "engines/chatterbox_pt_br.py"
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
MAX_TEXT_LENGTH = 10_000
MAX_VOICE_SIZE = 50 * 1024 * 1024
MAX_VOICE_DURATION = 60.0
MIN_VOICE_DURATION = 2.0
RECOMMENDED_VOICE_DURATION_MIN = 5.0
RECOMMENDED_VOICE_DURATION_MAX = 30.0
VOICE_SAMPLE_RATE = 24_000
SUPPORTED_VOICE_EXTENSIONS = {".wav", ".mp3", ".webm", ".ogg", ".oga", ".flac", ".m4a"}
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
    items = authdb.voices_for(user_id)
    total = len(items)
    for index, item in enumerate(items):
        if str(item["name"]).startswith("Minha voz"):
            item["name"] = f"Voz clonada {total - index}"
    return items


def executar_pocket_tts(argumentos: list[str]) -> None:
    comando = [sys.executable, "-m", "pocket_tts", *argumentos]
    try:
        resultado = subprocess.run(comando, check=True, capture_output=True, text=True)
    except subprocess.CalledProcessError as exc:
        detalhe = (exc.stderr or exc.stdout or "Falha no mecanismo de voz.").strip()
        raise HTTPException(status_code=500, detail=detalhe[-1200:]) from exc
    except FileNotFoundError as exc:
        raise HTTPException(status_code=503, detail="Pocket TTS não está instalado.") from exc


def chatterbox_disponivel() -> bool:
    return (
        (CHATTERBOX_VENV / "bin/python").is_file()
        and (CHATTERBOX_ROOT / "chatterbox/src/chatterbox/tts.py").is_file()
        and CHATTERBOX_ADAPTER.is_file()
    )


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
) -> dict | None:
    socket_path = WORKSPACE / "var/run/voice_worker.sock"
    if not socket_path.is_socket():
        return None
    try:
        import httpx
        transport = httpx.HTTPTransport(uds=str(socket_path))
        with httpx.Client(transport=transport, timeout=600.0) as client:
            payload = {
                "engine": engine,
                "reference": str(reference.resolve()),
                "reference_text": reference_text,
                "temperature": temperature,
                "exaggeration": exaggeration,
                "cfg_weight": cfg_weight,
                "items": [{"text": text, "output": str(output.resolve())} for text, output in items],
            }
            res = client.post("http://worker/synthesize", json=payload)
            if res.status_code == 200:
                return res.json()
            logging.getLogger("uvicorn.error").warning("Worker retornou status %s: %s", res.status_code, res.text)
            return None
    except Exception as exc:
        logging.getLogger("uvicorn.error").warning("Worker indisponível via UDS (%s); acionando fallback CLI.", exc)
        return None


def transcrever_via_worker(audio_path: Path, language: str = "portuguese") -> dict | None:
    socket_path = WORKSPACE / "var/run/voice_worker.sock"
    if socket_path.is_socket():
        try:
            import httpx
            transport = httpx.HTTPTransport(uds=str(socket_path))
            with httpx.Client(transport=transport, timeout=600.0) as client:
                payload = {
                    "audio_path": str(audio_path.resolve()),
                    "language": language,
                }
                res = client.post("http://worker/transcribe", json=payload)
                if res.status_code == 200:
                    return res.json()
                logging.getLogger("uvicorn.error").warning("Worker transcribe retornou status %s: %s", res.status_code, res.text)
        except Exception as exc:
            logging.getLogger("uvicorn.error").warning("Worker transcribe indisponível (%s)", exc)

    # Fallback direto via Python/Transformers no host (CPU/GPU)
    try:
        from transformers import pipeline
        import soundfile as sf
        import torch
        device = "cuda:0" if torch.cuda.is_available() else "cpu"
        torch_dtype = torch.float16 if torch.cuda.is_available() else torch.float32
        model_name = os.environ.get("WHISPER_MODEL", "openai/whisper-large-v3-turbo")
        started = time.monotonic()
        asr = pipeline(
            "automatic-speech-recognition",
            model=model_name,
            device=device,
            torch_dtype=torch_dtype,
            chunk_length_s=30,
        )
        gen_kwargs = {"task": "transcribe"}
        if language and language not in ("auto", "detect"):
            gen_kwargs["language"] = language
        res = asr(
            str(audio_path),
            generate_kwargs=gen_kwargs,
            return_timestamps=True,
            chunk_length_s=30,
            batch_size=8 if torch.cuda.is_available() else 4,
        )
        elapsed = round(time.monotonic() - started, 3)
        duration = round(sf.info(str(audio_path)).duration, 3)
        return {
            "text": res["text"].strip(),
            "chunks": res.get("chunks", []),
            "audio_seconds": duration,
            "transcription_seconds": elapsed,
            "realtime_factor": round(elapsed / max(0.001, duration), 3),
        }
    except Exception as exc:
        logging.getLogger("uvicorn.error").warning("Fallback direto ASR falhou (%s)", exc)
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
    if not QWEN_ADAPTER.is_file():
        return False
    # 1. Se imagem ROCm de fato existe no Podman local (desktop GPU)
    if rocm_disponivel():
        return True
    # 2. Checa se o worker daemon está ativo no socket UDS
    worker_sock = WORKSPACE / "var/run/voice_worker.sock"
    if worker_sock.is_socket():
        return True
    # 3. Checa se qwen_tts está disponível no ambiente Python local (laptop CPU)
    try:
        import qwen_tts
        return True
    except ImportError:
        pass
    # 4. Checa PyTorch com CUDA nativo
    try:
        import torch
        if torch.cuda.is_available():
            return True
    except Exception:
        pass
    return False


def f5_disponivel() -> bool:
    worker_sock = WORKSPACE / "var/run/voice_worker.sock"
    if worker_sock.is_socket():
        return True
    try:
        import f5_tts  # noqa: F401
        return True
    except ImportError:
        pass
    return False


def executar_f5(
    items: list[tuple[str, Path]], reference: Path, reference_text: str, manifest: Path
) -> None:
    ref_stem = reference.stem.split(".")[0]
    qwen_wav = reference.with_name(f"{ref_stem}.qwen.wav")
    qwen_txt = reference.with_name(f"{ref_stem}.qwen.txt")
    if qwen_wav.is_file() and qwen_txt.is_file():
        reference = qwen_wav
        reference_text = qwen_txt.read_text(encoding="utf-8").strip()

    res = executar_via_worker(
        engine="f5-tts-base",
        items=items,
        reference=reference,
        reference_text=reference_text,
    )
    if res is not None:
        return

    try:
        import torch
        from f5_tts.api import F5TTS

        device = "cuda" if torch.cuda.is_available() else "cpu"
        f5 = F5TTS(device=device)
        nfe = 16 if not torch.cuda.is_available() else 32
        for text, output in items:
            output.parent.mkdir(parents=True, exist_ok=True)
            f5.infer(
                ref_file=str(reference),
                ref_text=reference_text,
                gen_text=text,
                file_wave=str(output),
                nfe_step=nfe,
                seed=42,
            )
    except Exception as exc:
        raise HTTPException(status_code=500, detail=f"Falha na síntese F5-TTS: {exc}") from exc
    finally:
        manifest.unlink(missing_ok=True)


def executar_qwen(
    items: list[tuple[str, Path]], reference: Path, reference_text: str, manifest: Path
) -> None:
    ref_stem = reference.stem.split(".")[0]
    qwen_wav = reference.with_name(f"{ref_stem}.qwen.wav")
    qwen_txt = reference.with_name(f"{ref_stem}.qwen.txt")
    if qwen_wav.is_file() and qwen_txt.is_file():
        reference = qwen_wav
        reference_text = qwen_txt.read_text(encoding="utf-8").strip()

    res = executar_via_worker(
        engine="qwen3-tts-1.7b-base",
        items=items,
        reference=reference,
        reference_text=reference_text,
    )
    if res is not None:
        return

    manifest.write_text(json.dumps({
        "reference": str(reference), "reference_text": reference_text,
        "items": [{"text": text, "output": str(output)} for text, output in items],
    }, ensure_ascii=False), encoding="utf-8")
    try:
        use_rocm = rocm_disponivel()
        if use_rocm:
            command = [
                str(ROCM_RUNNER), "python", str(QWEN_ADAPTER),
                "--request-json", str(manifest), "--device", "cuda",
            ]
            env = None
        else:
            python_bin = str(WORKSPACE / "var/venvs/voice/bin/python3")
            if not Path(python_bin).is_file():
                python_bin = "python3"
            env = os.environ.copy()
            env["PATH"] = f"{WORKSPACE / 'var/venvs/voice/bin'}:{WORKSPACE / 'var/bin'}:{env.get('PATH', '')}"
            env["LD_LIBRARY_PATH"] = f"{WORKSPACE / 'var/lib64'}:{env.get('LD_LIBRARY_PATH', '')}"
            command = [
                python_bin, str(QWEN_ADAPTER),
                "--request-json", str(manifest), "--device", "cpu",
            ]
        result = subprocess.run(
            command, check=True, capture_output=True, text=True, env=env
        )
        extrair_json_saida(result.stdout)
    except subprocess.CalledProcessError as exc:
        detail = (exc.stderr or exc.stdout or "Falha no Qwen3-TTS.").strip()
        raise HTTPException(status_code=500, detail=detail[-1200:]) from exc
    except (FileNotFoundError, json.JSONDecodeError) as exc:
        raise HTTPException(status_code=503, detail="Qwen3-TTS indisponível.") from exc
    finally:
        manifest.unlink(missing_ok=True)


def executar_chatterbox(
    items: list[tuple[str, Path]],
    reference: Path,
    manifest: Path,
    temperature: float,
    exaggeration: float = 0.5,
    cfg_weight: float = 0.5,
) -> None:
    res = executar_via_worker(
        engine="chatterbox-v3-pt-br",
        items=items,
        reference=reference,
        temperature=temperature,
        exaggeration=exaggeration,
        cfg_weight=cfg_weight,
    )
    if res is not None:
        return

    if not chatterbox_disponivel():
        raise HTTPException(
            status_code=503,
            detail="Chatterbox PT-BR não está preparado neste computador.",
        )
    environment = os.environ.copy()
    environment["CHATTERBOX_PT_BR_ROOT"] = str(CHATTERBOX_ROOT)
    environment.setdefault("HF_HOME", str(WORKSPACE / "var/models/huggingface"))
    manifest.write_text(json.dumps({
        "reference": str(reference),
        "items": [{"text": text, "output": str(output)} for text, output in items],
    }, ensure_ascii=False), encoding="utf-8")
    command = [
        str(CHATTERBOX_VENV / "bin/python"),
        str(CHATTERBOX_ADAPTER),
        "--request-json", str(manifest),
        "--temperature", str(temperature),
        "--exaggeration", str(exaggeration),
        "--cfg-weight", str(cfg_weight),
    ]
    try:
        result = subprocess.run(
            command, check=True, capture_output=True, text=True, env=environment
        )
        extrair_json_saida(result.stdout)
    except subprocess.CalledProcessError as exc:
        detail = (exc.stderr or exc.stdout or "Falha no Chatterbox PT-BR.").strip()
        raise HTTPException(status_code=500, detail=detail[-1200:]) from exc
    except (FileNotFoundError, json.JSONDecodeError) as exc:
        raise HTTPException(status_code=503, detail="Chatterbox PT-BR indisponível.") from exc
    finally:
        manifest.unlink(missing_ok=True)


def normalizar_amostra_voz(source: Path, destination: Path, allow_long: bool = False) -> dict:
    """Valida o conteúdo e produz referência WAV neutra para motores locais."""
    try:
        probe = subprocess.run(
            [
                "ffprobe", "-v", "error", "-select_streams", "a:0",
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
            "ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
            "-i", str(source), "-map", "0:a:0", "-vn",
        ]
        if not allow_long:
            ffmpeg_cmd.extend(["-t", str(MAX_VOICE_DURATION + 1)])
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
        "engine": "Pocket TTS 2",
        "worker_online": worker_sock.is_socket(),
        "voices": counts["voices"],
        "outputs": counts["outputs"],
    }


@app.get("/api/engines")
def engines(actor: dict = Depends(current_user)):
    del actor
    return {
        "default": "pocket-tts",
        "items": [
            {
                "id": "pocket-tts",
                "label": "Pocket TTS 2",
                "available": True,
                "languages": list(LANGUAGES),
                "custom_voice_required": False,
            },
            {
                "id": "f5-tts-base",
                "label": "F5-TTS Base · Rápido / CPU",
                "available": f5_disponivel(),
                "languages": ["portuguese", "english"],
                "custom_voice_required": True,
            },
            {
                "id": "chatterbox-v3-pt-br",
                "label": "Chatterbox V3 · PT-BR",
                "available": chatterbox_disponivel(),
                "languages": ["portuguese"],
                "custom_voice_required": True,
            },
            {
                "id": "qwen3-tts-1.7b-base",
                "label": "Qwen3-TTS 1.7B Base · Radeon",
                "available": qwen_disponivel(),
                "languages": ["portuguese"],
                "custom_voice_required": True,
            },
        ],
    }


@app.get("/api/voices")
def listar_vozes(actor: dict = Depends(current_user)):
    customizadas = [
        {
            "value": f"profile:{item['profile_id']}",
            "label": item["name"],
            "language": item["language"],
            "engines": ["pocket-tts"] + (
                ["f5-tts-base"]
                if item.get("reference_path") and Path(item["reference_path"]).is_file()
                else []
            ) + (
                ["chatterbox-v3-pt-br"]
                if item.get("reference_path") and Path(item["reference_path"]).is_file()
                else []
            ) + (
                ["qwen3-tts-1.7b-base"]
                if item.get("reference_path") and Path(item["reference_path"]).is_file()
                and str(item.get("reference_text") or "").strip() else []
            ),
        }
        for item in vozes_com_rotulo(actor["user_id"])
    ]
    return {"languages": LANGUAGES, "custom": customizadas}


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
            "can_compare": str(item.get("voice_reference") or "").startswith("profile:"),
        }
        for item in authdb.generations_for(actor["user_id"])
    ]
    voices = [
        {
            "id": str(item["profile_id"]),
            "kind": "voice",
            "name": item["name"],
            "source_name": item["source_filename"],
            "language": item["language"],
            "created_at": item["created_at"],
            "reference_audio_url": f"/api/voices/{item['profile_id']}/reference"
            if item.get("reference_path") and Path(item["reference_path"]).is_file()
            else None,
        }
        for item in vozes_com_rotulo(actor["user_id"])
    ]
    return {"generated": outputs, "uploaded": voices}


@app.delete("/api/files/generated/{arquivo_id}", status_code=204)
def excluir_saida(arquivo_id: str, actor: dict = Depends(current_user)):
    arquivo_id = validar_id(arquivo_id)
    registro = authdb.delete_generation(actor["user_id"], arquivo_id)
    if not registro:
        raise HTTPException(status_code=404, detail="Arquivo não encontrado.")
    remover_arquivo_do_usuario(registro["audio_path"], OUTPUTS, actor["user_id"])
    remover_arquivo_do_usuario(registro["subtitle_path"], OUTPUTS, actor["user_id"])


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


@app.post("/api/generate")
def gerar_audio(
    text: str = Form(...),
    language: str = Form("portuguese"),
    voice: str = Form("rafael"),
    paragraph_pause_ms: int = Form(650),
    temperature: float = Form(0.7),
    engine: str = Form("pocket-tts"),
    exaggeration: float = Form(0.5),
    cfg_weight: float = Form(0.5),
    actor: dict = Depends(current_user),
):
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
    if engine not in {"pocket-tts", "chatterbox-v3-pt-br", "qwen3-tts-1.7b-base", "f5-tts-base"}:
        raise HTTPException(status_code=400, detail="Motor de voz inválido.")
    if engine in {"chatterbox-v3-pt-br", "qwen3-tts-1.7b-base"} and language != "portuguese":
        raise HTTPException(status_code=400, detail="Motor experimental aceita somente português nesta versão.")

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

        if engine == "pocket-tts":
            caminho_registrado = Path(perfil["file_path"])
            caminho_migrado = VOICES / caminho_registrado.name
            caminho_voz = caminho_migrado if caminho_migrado.is_file() else caminho_registrado
            if caminho_voz.is_file() and caminho_voz.suffix == ".safetensors":
                voice = str(caminho_voz)
            elif reference_path and reference_path.is_file():
                safetensors_path = reference_path.with_name(f"{profile_id}.pocket-tts.safetensors")
                if not safetensors_path.is_file():
                    executar_pocket_tts([
                        "export-voice", "--quiet", "--language", language,
                        str(reference_path), str(safetensors_path)
                    ])
                voice = str(safetensors_path)
            else:
                raise HTTPException(status_code=410, detail="Arquivo do perfil de voz não está disponível.")
        else:
            if reference_path and reference_path.is_file():
                voice = str(reference_path)
            else:
                raise HTTPException(status_code=410, detail="Referência de áudio não encontrada para clonagem.")
    elif not re.fullmatch(r"[a-zA-Z0-9_-]+", voice):
        raise HTTPException(status_code=400, detail="Voz inválida.")
    if engine == "chatterbox-v3-pt-br" and (
        reference_path is None or not reference_path.is_file()
    ):
        raise HTTPException(
            status_code=400,
            detail="Chatterbox exige um perfil novo com referência WAV preservada.",
        )
    if engine == "qwen3-tts-1.7b-base" and (
        reference_path is None or not reference_path.is_file() or not reference_text
    ):
        raise HTTPException(status_code=400, detail="Qwen exige perfil novo com transcrição exata da amostra.")
    if engine == "f5-tts-base" and (
        reference_path is None or not reference_path.is_file()
    ):
        raise HTTPException(status_code=400, detail="F5-TTS exige uma amostra de referência de voz.")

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
    try:
        partes = [
            output_file if len(segmentos) == 1 else user_output / f"{arquivo_id}.part-{indice}.wav"
            for indice in range(len(segmentos))
        ]
        if engine == "chatterbox-v3-pt-br":
            if any(len(trecho) > 300 for trecho, _ in segmentos):
                raise HTTPException(
                    status_code=400,
                    detail="No Chatterbox, cada trecho entre pausas aceita até 300 caracteres.",
                )
            executar_chatterbox(
                [(trecho, partes[indice]) for indice, (trecho, _) in enumerate(segmentos)],
                reference_path,
                user_output / f"{arquivo_id}.request.json",
                temperature,
                exaggeration=exaggeration,
                cfg_weight=cfg_weight,
            )
        elif engine == "qwen3-tts-1.7b-base":
            executar_qwen(
                [(trecho, partes[indice]) for indice, (trecho, _) in enumerate(segmentos)],
                reference_path, reference_text,
                user_output / f"{arquivo_id}.request.json",
            )
        elif engine == "f5-tts-base":
            executar_f5(
                [(trecho, partes[indice]) for indice, (trecho, _) in enumerate(segmentos)],
                reference_path, reference_text,
                user_output / f"{arquivo_id}.request.json",
            )
        for indice, (trecho, pausa) in enumerate(segmentos):
            parte = partes[indice]
            if engine not in {"chatterbox-v3-pt-br", "qwen3-tts-1.7b-base", "f5-tts-base"}:
                executar_pocket_tts([
                    "generate", "--text", trecho, "--language", language,
                    "--voice", voice, "--temperature", str(temperature),
                    "--output-path", str(parte), "--quiet",
                ])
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
    authdb.add_generation((arquivo_id, actor["user_id"], text, language, voice_reference, paragraph_pause_ms, temperature, duracao, str(output_file), str(srt_file), engine))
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
        "can_compare": voice_reference.startswith("profile:") and reference_path is not None and reference_path.is_file(),
    }


@app.post("/voice/export")
def exportar_voz(voice_file: UploadFile = File(...), language: str = Form("portuguese"), reference_text: str = Form(""), actor: dict = Depends(current_user)):
    if language not in LANGUAGES:
        raise HTTPException(status_code=400, detail="Idioma não suportado.")
    extensao = Path(voice_file.filename or "voz.wav").suffix.lower()
    if extensao not in SUPPORTED_VOICE_EXTENSIONS:
        raise HTTPException(status_code=400, detail="Formato de áudio não suportado.")
    reference_text = re.sub(r"\s+", " ", reference_text.strip())
    if len(reference_text) > 2_000:
        raise HTTPException(status_code=400, detail="A transcrição deve ter até 2.000 caracteres.")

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
    elif metadata.get("duration", 0) > 12.0:
        try:
            transcription_data = transcrever_via_worker(normalized_path, language=language)
        except Exception:
            pass

    # Snippet otimizado para Qwen (3 a 10s) se a amostra for longa
    if metadata.get("duration", 0) > 12.0 and transcription_data and transcription_data.get("chunks"):
        chunks = transcription_data["chunks"]
        if chunks:
            c0 = chunks[0]
            start_sec = c0["timestamp"][0] or 0.0
            end_sec = c0["timestamp"][1] or min(8.0, metadata.get("duration", 8.0))
            if end_sec - start_sec < 3.0 and len(chunks) > 1:
                end_sec = chunks[1]["timestamp"][1] or (start_sec + 6.0)
                snippet_text = (c0["text"] + " " + chunks[1]["text"]).strip()
            else:
                snippet_text = c0["text"].strip()
            
            qwen_wav = user_voice / f"{profile_id}.qwen.wav"
            qwen_txt = user_voice / f"{profile_id}.qwen.txt"
            subprocess.run([
                "ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
                "-ss", str(start_sec), "-to", str(end_sec),
                "-i", str(normalized_path), "-c", "copy", str(qwen_wav)
            ], check=False)
            if qwen_wav.is_file():
                qwen_txt.write_text(snippet_text, encoding="utf-8")

    try:
        authdb.add_voice(
            profile_id,
            actor["user_id"],
            authdb.next_voice_name(actor["user_id"]),
            language,
            normalized_path,
            voice_file.filename,
            normalized_path,
            metadata,
            reference_text or None,
        )
    except Exception:
        normalized_path.unlink(missing_ok=True)
        raise

    return {
        "voice_path": f"profile:{profile_id}",
        "voice_id": str(profile_id),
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


@app.post("/api/transcribe")
def transcrever_audio(
    audio_file: UploadFile = File(...),
    language: str = Form("portuguese"),
    actor: dict = Depends(current_user),
):
    extensao = Path(audio_file.filename or "audio.wav").suffix.lower()
    if extensao not in SUPPORTED_VOICE_EXTENSIONS:
        raise HTTPException(status_code=400, detail="Formato de áudio não suportado.")

    user_voice = VOICES / str(actor["user_id"])
    user_voice.mkdir(exist_ok=True)
    raw_path = user_voice / f"transcribe_{uuid.uuid4()}{extensao}"
    normalized_path = user_voice / f"transcribe_{uuid.uuid4()}.wav"
    try:
        with raw_path.open("wb") as destino:
            while chunk := audio_file.file.read(1024 * 1024):
                destino.write(chunk)
        normalizar_amostra_voz(raw_path, normalized_path, allow_long=True)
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


@app.get("/outputs/{arquivo_id}.{extensao}")
def baixar_saida(
    arquivo_id: str,
    extensao: str,
    download: bool = False,
    actor: dict = Depends(current_user),
):
    if extensao not in {"wav", "srt"}:
        raise HTTPException(status_code=404, detail="Arquivo não encontrado.")
    arquivo_id = validar_id(arquivo_id)
    registro = authdb.generation_for(actor["user_id"], arquivo_id)
    if not registro:
        raise HTTPException(status_code=404, detail="Arquivo não encontrado.")
    arquivo = Path(registro["audio_path"] if extensao == "wav" else registro["subtitle_path"])
    if not arquivo.is_file():
        raise HTTPException(status_code=404, detail="Arquivo não encontrado.")
    media_type = "audio/wav" if extensao == "wav" else "application/x-subrip"
    nome = "audio-pocket-tts.wav" if extensao == "wav" else "legenda-pocket-tts.srt"
    return FileResponse(
        arquivo,
        media_type=media_type,
        filename=nome,
        content_disposition_type="attachment" if download or extensao == "srt" else "inline",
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


@app.get("/api/generations/{generation_id}/comparison")
def comparar_geracao(
    generation_id: str,
    actor: dict = Depends(current_user),
):
    gen_uuid = validar_id(generation_id)
    registro = authdb.generation_for(actor["user_id"], gen_uuid)
    if not registro:
        raise HTTPException(status_code=404, detail="Locução não encontrada.")

    voice_ref = str(registro.get("voice_reference") or "")
    if not voice_ref.startswith("profile:"):
        return {
            "available": False,
            "message": "A comparação biométrica está disponível apenas para locuções com perfil clonado.",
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

    comparer_script = WORKSPACE / "scripts/compare_voice_profiles.sh"
    if not comparer_script.is_file():
        raise HTTPException(status_code=503, detail="Script comparador indisponível.")

    try:
        resultado = subprocess.run(
            [str(comparer_script), "--reference", str(reference_path), "--candidates", str(audio_path), "--json"],
            capture_output=True,
            text=True,
            check=True,
            timeout=30,
        )
        report = json.loads(resultado.stdout)
        comp = report["comparisons"][0]
        return {
            "available": True,
            "reference_audio_url": f"/api/voices/{profile_id}/reference",
            "cloned_audio_url": f"/outputs/{generation_id}.wav",
            "voice_name": perfil["name"],
            "engine": registro.get("engine", "pocket-tts"),
            "metrics": comp["metrics"],
            "verdict": comp["verdict"],
            "reference": report["reference"],
            "candidate": comp["candidate_profile"],
        }
    except subprocess.TimeoutExpired as exc:
        raise HTTPException(status_code=504, detail="Tempo esgotado na análise comparativa de áudio.") from exc
    except Exception as exc:
        raise HTTPException(status_code=500, detail=f"Falha na análise comparativa: {exc}") from exc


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
        engine="pocket-tts",
        actor=actor,
    )
    arquivo = Path(authdb.generation_for(actor["user_id"], resultado["id"])["audio_path"])
    return FileResponse(arquivo, media_type="audio/wav", filename="audio.wav")
