"""Thin HTTP/file transport for the C++ production domain and existing Voice API."""
from __future__ import annotations

import json
import os
from pathlib import Path
import re
import secrets
import shutil
import ssl
import urllib.error
import urllib.parse
import urllib.request

from flask import Response, jsonify, request, send_file, stream_with_context

UUID = re.compile(r"[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\Z")


def register_production(app, context):
    def origin():
        if request.method not in ("GET", "HEAD") and request.headers.get("Origin") not in (None, request.host_url.rstrip("/")):
            return jsonify(error="Origem não permitida."), 403
        return None

    def call(action, key=None, payload=None):
        data, failed = context.video_records("production-" + action, key, payload)
        if failed:
            raise context.RecordError(data)
        return data

    def transfer():
        root = context.base_user_root()
        for part in (".production", "transfers"):
            root = root / part
            if root.is_symlink():
                raise context.RecordError({"error": "Staging indisponível.", "status": 503})
            root.mkdir(mode=0o700, exist_ok=True)
            root.chmod(0o700)
        token = secrets.token_hex(16)
        target = root / token
        target.mkdir(mode=0o700)
        return token, target

    def save_upload(file, path, maximum):
        if file is None:
            raise context.RecordError({"error": "Arquivo não informado.", "status": 400})
        size = 0
        with path.open("xb") as output:
            path.chmod(0o600)
            while chunk := file.stream.read(65536):
                size += len(chunk)
                if size > maximum:
                    raise context.RecordError({"error": "Upload excede o limite.", "status": 413})
                output.write(chunk)
        if not size:
            raise context.RecordError({"error": "Arquivo vazio.", "status": 400})

    @app.post("/api/production/import/inspect")
    def production_inspect():
        if denied := origin():
            return denied
        file = request.files.get("file")
        if file is None or Path(file.filename or "").suffix.lower() != ".zip":
            return jsonify(error="Selecione um pacote ZIP de mídias."), 415
        token, target = transfer()
        try:
            save_upload(file, target / "package.zip", 180 * 1048576)
            title = request.form.get("title") or Path(file.filename).stem.replace("_", " ")[:150]
            return jsonify(call("inspect", payload={"upload_token": token, "title": title}))
        finally:
            shutil.rmtree(target, ignore_errors=True)

    @app.route("/api/production/import/<import_id>", methods=["GET", "DELETE"])
    def production_import(import_id):
        if denied := origin():
            return denied
        return jsonify(call("cancel" if request.method == "DELETE" else "report", import_id))

    @app.get("/api/production/import/<import_id>/image/<int:index>")
    def production_preview(import_id, index):
        result = call("preview", import_id, {"index": index})
        return send_file(result["path"], mimetype="image/png", max_age=0)

    @app.post("/api/production/import/<import_id>/commit")
    def production_commit(import_id):
        if denied := origin():
            return denied
        result = call("commit", import_id, request.get_json(silent=True) or {})
        return jsonify(result), 200 if result["replay"] else 201

    @app.get("/api/production/projects/<project_id>")
    def production_source(project_id):
        return jsonify(call("source", project_id))

    @app.get("/api/production/projects/<project_id>/background/<int:index>")
    def production_background(project_id, index):
        result = call("background", project_id, {"index": index})
        return send_file(result["path"], mimetype="image/png", max_age=0)

    @app.post("/api/production/projects/<project_id>/narration")
    def production_attach_narration(project_id):
        if denied := origin():
            return denied
        token, target = transfer()
        try:
            save_upload(request.files.get("file"), target / "narration.wav", 96 * 1048576)
            payload = {"upload_token": token, "source_sha256": request.form.get("source_sha256")}
            for field in ("script_text", "generation_id"):
                if field in request.form:
                    payload[field] = request.form[field]
            return jsonify(call("attach", project_id, payload))
        finally:
            shutil.rmtree(target, ignore_errors=True)

    @app.post("/api/production/projects/<project_id>/presentation/plan")
    def presentation_plan(project_id):
        if denied := origin():
            return denied
        return jsonify(call("plan", project_id, request.get_json(silent=True) or {}))

    @app.post("/api/production/projects/<project_id>/presentation")
    def presentation_create(project_id):
        if denied := origin():
            return denied
        try:
            payload = json.loads(request.form.get("payload", ""))
            if not isinstance(payload, dict):
                raise ValueError()
        except ValueError:
            return jsonify(error="Configuração de apresentação inválida."), 400
        token, target = transfer()
        try:
            for role in ("opening", "ending"):
                if role in request.files:
                    save_upload(request.files[role], target / (role + ".png"), 32 * 1048576)
            payload["upload_token"] = token
            result = call("presentation", project_id, payload)
            return jsonify(result), 200 if result["replay"] else 201
        finally:
            shutil.rmtree(target, ignore_errors=True)

    @app.get("/api/production/projects/<project_id>/audio")
    def production_audio(project_id):
        return jsonify(call("audio", project_id))

    @app.post("/api/production/projects/<project_id>/<any(align,trim):operation>")
    def production_audio_edit(project_id, operation):
        if denied := origin():
            return denied
        return jsonify(call(operation, project_id, request.get_json(silent=True) or {}))

    def voice(path, body=None, binary=False, timeout=30):
        # Fixed loopback service and local CA; no user-supplied URL or identity.
        configured = os.getenv("SISTER_STUDIO_LOCAL_USER_ID", "00000000-0000-4000-8000-000000000001")
        if context.current_user_id() != configured:
            return jsonify(error="Integração Voz disponível somente no contexto técnico local."), 503
        ca = Path(os.getenv("POCKET_TTS_DATA_DIR", str(context.CODE_ROOT.parents[1] / "var/pocket-tts"))) / "certs/ca.crt"
        try:
            tls = ssl.create_default_context(cafile=str(ca))
            opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), urllib.request.HTTPSHandler(context=tls))
            headers = {"Content-Type": "application/x-www-form-urlencoded"} if body is not None else {}
            upstream = opener.open(urllib.request.Request("https://127.0.0.1:18043" + path, body, headers), timeout=timeout)
            if binary:
                mime = upstream.headers.get_content_type()

                def chunks():
                    total = 0
                    try:
                        while data := upstream.read(65536):
                            total += len(data)
                            if total > 128 * 1048576:
                                raise OSError("Voice output limit")
                            yield data
                    finally:
                        upstream.close()

                response = Response(stream_with_context(chunks()), mimetype=mime)
                response.headers["Cache-Control"] = "private, no-store"
                return response
            with upstream:
                content = upstream.read(8 * 1048576 + 1)
                if len(content) > 8 * 1048576:
                    raise ValueError("Voice response limit")
                return jsonify(json.loads(content))
        except urllib.error.HTTPError as error:
            content = error.read(16384)
            try:
                detail = json.loads(content).get("detail", "Falha no módulo Voz.")
            except ValueError:
                detail = "Falha no módulo Voz."
            return jsonify(error=detail if isinstance(detail, str) else "Parâmetros de voz inválidos."), error.code
        except (OSError, ValueError, urllib.error.URLError):
            return jsonify(error="Módulo Voz indisponível ou certificado local não validado."), 503

    @app.get("/api/production/voice/<any(voices,engines):kind>")
    def production_voices(kind):
        return voice("/api/" + kind)

    @app.get("/api/production/voice/reference/<profile_id>/<any(details,audio):kind>")
    def production_reference(profile_id, kind):
        if not UUID.fullmatch(profile_id):
            return jsonify(error="Perfil inválido."), 404
        return voice("/api/voices/" + profile_id + ("/reference-details" if kind == "details" else "/reference"), binary=kind == "audio")

    @app.get("/api/production/voice/jobs/<job_id>")
    def production_voice_job(job_id):
        if not UUID.fullmatch(job_id):
            return jsonify(error="Trabalho inválido."), 404
        return voice("/api/voice-jobs/" + job_id)

    @app.post("/api/production/voice/jobs/<job_id>/cancel")
    def production_cancel_voice(job_id):
        if denied := origin():
            return denied
        if not UUID.fullmatch(job_id):
            return jsonify(error="Trabalho inválido."), 404
        return voice("/api/voice-jobs/" + job_id + "/cancel", b"")

    @app.get("/api/production/voice/fidelity/<generation_id>")
    def production_fidelity(generation_id):
        if not UUID.fullmatch(generation_id):
            return jsonify(error="Locução inválida."), 404
        return voice("/api/generations/" + generation_id + "/fidelity")

    @app.get("/api/production/voice/output/<generation_id>.<any(wav,srt,json):extension>")
    def production_voice_output(generation_id, extension):
        if not UUID.fullmatch(generation_id):
            return jsonify(error="Locução inválida."), 404
        return voice("/outputs/" + generation_id + "." + extension, binary=True, timeout=60)

    @app.post("/api/production/voice/generate")
    def production_generate_voice():
        if denied := origin():
            return denied
        payload = request.get_json(silent=True)
        allowed = {"text", "language", "voice", "engine", "paragraph_pause_ms", "temperature", "non_streaming_mode", "reference_confirmed", "reference_audio_sha256", "reference_transcript", "job_id"}
        if not isinstance(payload, dict) or not set(payload) <= allowed or len(json.dumps(payload)) > 65536:
            return jsonify(error="Pedido de voz inválido."), 400
        fields = {key: str(value).lower() if isinstance(value, bool) else value for key, value in payload.items()}
        return voice("/api/generate", urllib.parse.urlencode(fields).encode(), timeout=1800)
