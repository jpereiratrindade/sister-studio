import hashlib
import json
import os
import secrets
import sys
from datetime import datetime, timedelta, timezone
from pathlib import Path

import psycopg
from argon2 import PasswordHasher
from argon2.exceptions import InvalidHashError, VerificationError
from psycopg.rows import dict_row


BASE = Path(__file__).resolve().parent
DATABASE_URL = os.getenv(
    "DATABASE_URL", "postgresql://pocket_tts:pocket-tts-local@127.0.0.1:55433/pocket_tts"
)
SESSION_HOURS = int(os.getenv("SESSION_HOURS", "24"))
_hasher = PasswordHasher(time_cost=3, memory_cost=65536, parallelism=1)
_dummy_hash = _hasher.hash("pocket-tts-dummy-password-never-authenticates")


def connection():
    return psycopg.connect(DATABASE_URL, row_factory=dict_row)


def migrate() -> None:
    with connection() as conn:
        conn.execute("CREATE TABLE IF NOT EXISTS voice_schema_migrations (name text PRIMARY KEY, applied_at timestamptz NOT NULL DEFAULT now())")
        for migration in sorted((BASE / "migrations").glob("*.sql")):
            if conn.execute("SELECT name FROM voice_schema_migrations WHERE name=%s", (migration.name,)).fetchone():
                continue
            conn.execute(migration.read_text(encoding="utf-8"))
            conn.execute("INSERT INTO voice_schema_migrations(name) VALUES (%s)", (migration.name,))


def normalize_email(email: str) -> str:
    email = email.strip().lower()
    local, separator, domain = email.partition("@")
    if not separator or not local or "." not in domain:
        raise ValueError("E-mail inválido.")
    return email


def hash_password(password: str) -> str:
    if len(password) < 12:
        raise ValueError("A senha deve ter pelo menos 12 caracteres.")
    return _hasher.hash(password)


def verify_password(encoded: str | None, password: str) -> bool:
    try:
        valid = _hasher.verify(encoded or _dummy_hash, password)
        return valid and encoded is not None
    except (InvalidHashError, VerificationError):
        return False


def token_digest(token: str) -> bytes:
    return hashlib.sha256(token.encode()).digest()


def bootstrap_open() -> bool:
    with connection() as conn:
        return conn.execute("SELECT NOT EXISTS (SELECT 1 FROM users) AS open").fetchone()["open"]


def create_user(name: str, email: str, password: str, role: str, bootstrap: bool = False, actor_id=None) -> dict:
    email = normalize_email(email)
    name = name.strip()
    if len(name) < 2 or role not in {"admin", "user"}:
        raise ValueError("Dados de usuário inválidos.")
    with connection() as conn:
        if bootstrap:
            conn.execute("LOCK TABLE users IN EXCLUSIVE MODE")
            if conn.execute("SELECT 1 FROM users LIMIT 1").fetchone():
                raise ValueError("O cadastro inicial já foi realizado.")
            role = "admin"
        row = conn.execute(
            "INSERT INTO users(name,email,password_hash,role) VALUES (%s,%s,%s,%s) RETURNING user_id,name,email,role,status,created_at",
            (name, email, hash_password(password), role),
        ).fetchone()
        conn.execute(
            "INSERT INTO audit_events(actor_user_id,operation,target_type,target_id) VALUES (%s,%s,'user',%s)",
            (actor_id or row["user_id"], "user.bootstrap" if bootstrap else "user.create", str(row["user_id"])),
        )
        return row


def authenticate(email: str, password: str) -> dict | None:
    try:
        email = normalize_email(email)
    except ValueError:
        email = "invalid@example.invalid"
    with connection() as conn:
        row = conn.execute("SELECT * FROM users WHERE email=%s", (email,)).fetchone()
    return row if verify_password(row["password_hash"] if row else None, password) and row["status"] == "active" else None


def create_session(user_id) -> str:
    token = secrets.token_urlsafe(32)
    expires = datetime.now(timezone.utc) + timedelta(hours=SESSION_HOURS)
    with connection() as conn:
        conn.execute("INSERT INTO sessions(user_id,token_hash,expires_at) VALUES (%s,%s,%s)", (user_id, token_digest(token), expires))
        conn.execute("UPDATE users SET last_access_at=now() WHERE user_id=%s", (user_id,))
    return token


def session_user(token: str | None) -> dict | None:
    if not token:
        return None
    with connection() as conn:
        row = conn.execute(
            "SELECT u.user_id,u.name,u.email,u.role,u.status,s.session_id FROM sessions s JOIN users u USING(user_id) WHERE s.token_hash=%s AND s.revoked_at IS NULL AND s.expires_at>now() AND u.status='active'",
            (token_digest(token),),
        ).fetchone()
        if row:
            conn.execute("UPDATE sessions SET last_seen_at=now() WHERE session_id=%s", (row["session_id"],))
        return row


def ensure_local_user(user_id: str) -> dict:
    """Mantém um proprietário técnico estável para o Studio sem autenticação."""
    with connection() as conn:
        row = conn.execute(
            "SELECT user_id,name,email,role,status FROM users WHERE user_id=%s",
            (user_id,),
        ).fetchone()
        if row:
            return row
        password_hash = _hasher.hash(secrets.token_urlsafe(64))
        row = conn.execute(
            "INSERT INTO users(user_id,name,email,password_hash,role) VALUES "
            "(%s,'Workspace local',%s,%s,'admin') "
            "RETURNING user_id,name,email,role,status",
            (user_id, f"local-{user_id}@studio.invalid", password_hash),
        ).fetchone()
        conn.execute(
            "INSERT INTO audit_events(actor_user_id,operation,target_type,target_id,metadata) "
            "VALUES (%s,'identity.local','user',%s,'{\"authority\":\"local_network\"}'::jsonb)",
            (user_id, user_id),
        )
        return row


def revoke_session(token: str | None) -> None:
    if token:
        with connection() as conn:
            conn.execute("UPDATE sessions SET revoked_at=now() WHERE token_hash=%s", (token_digest(token),))


def list_users() -> list[dict]:
    with connection() as conn:
        return conn.execute("SELECT user_id,name,email,role,status,created_at,last_access_at FROM users ORDER BY created_at").fetchall()


def add_voice(
    profile_id,
    user_id,
    name,
    language,
    path,
    source_filename,
    reference_path=None,
    sample_metrics=None,
    reference_text=None,
    *, speaker_name="", notes="",
) -> None:
    with connection() as conn:
        conn.execute(
            "INSERT INTO voice_profiles(profile_id,user_id,name,language,file_path,"
            "source_filename,reference_path,sample_metrics,reference_text,speaker_name,notes) "
            "VALUES (%s,%s,%s,%s,%s,%s,%s,%s::jsonb,%s,%s,%s)",
            (
                profile_id,
                user_id,
                name,
                language,
                str(path),
                source_filename,
                str(reference_path) if reference_path else None,
                json.dumps(sample_metrics or {}),
                reference_text,
                speaker_name,
                notes,
            ),
        )


def next_voice_name(user_id) -> str:
    with connection() as conn:
        row = conn.execute(
            "SELECT COALESCE(MAX((regexp_match(name, '^Voz clonada ([0-9]+)$'))[1]::integer), 0) + 1 AS number "
            "FROM voice_profiles WHERE user_id=%s",
            (user_id,),
        ).fetchone()
        return f"Voz clonada {row['number']}"


def voices_for(user_id) -> list[dict]:
    with connection() as conn:
        return conn.execute(
            "SELECT profile_id,name,language,file_path,source_filename,reference_path,"
            "sample_metrics,reference_text,speaker_name,notes,created_at FROM voice_profiles WHERE user_id=%s "
            "ORDER BY created_at DESC",
            (user_id,),
        ).fetchall()


def voice_for(user_id, profile_id) -> dict | None:
    with connection() as conn:
        return conn.execute("SELECT * FROM voice_profiles WHERE user_id=%s AND profile_id=%s", (user_id,profile_id)).fetchone()


def update_voice_metadata(user_id, profile_id, name, speaker_name, notes) -> dict | None:
    with connection() as conn:
        return conn.execute(
            "UPDATE voice_profiles SET name=%s,speaker_name=%s,notes=%s WHERE user_id=%s AND profile_id=%s "
            "RETURNING profile_id,name,speaker_name,notes,language",
            (name, speaker_name, notes, user_id, profile_id),
        ).fetchone()


def add_generation(values: tuple) -> None:
    with connection() as conn:
        conn.execute(
            "INSERT INTO generations(generation_id,user_id,text_content,language,"
            "voice_reference,paragraph_pause_ms,temperature,duration_seconds,"
            "audio_path,subtitle_path,engine) "
            "VALUES (%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s)",
            values,
        )


def generation_for(user_id, generation_id) -> dict | None:
    with connection() as conn:
        return conn.execute("SELECT * FROM generations WHERE user_id=%s AND generation_id=%s", (user_id,generation_id)).fetchone()


def generations_for(user_id) -> list[dict]:
    with connection() as conn:
        return conn.execute(
            "SELECT generation_id,text_content,language,voice_reference,duration_seconds,"
            "audio_path,subtitle_path,engine,created_at "
            "FROM generations WHERE user_id=%s ORDER BY created_at DESC",
            (user_id,),
        ).fetchall()


def delete_generation(user_id, generation_id) -> dict | None:
    with connection() as conn:
        row = conn.execute(
            "DELETE FROM generations WHERE user_id=%s AND generation_id=%s RETURNING generation_id,audio_path,subtitle_path",
            (user_id, generation_id),
        ).fetchone()
        if row:
            conn.execute(
                "INSERT INTO audit_events(actor_user_id,operation,target_type,target_id) VALUES (%s,'generation.delete','generation',%s)",
                (user_id, str(generation_id)),
            )
        return row


def delete_voice(user_id, profile_id) -> dict | None:
    with connection() as conn:
        row = conn.execute(
            "DELETE FROM voice_profiles WHERE user_id=%s AND profile_id=%s "
            "RETURNING profile_id,file_path,reference_path",
            (user_id, profile_id),
        ).fetchone()
        if row:
            conn.execute(
                "INSERT INTO audit_events(actor_user_id,operation,target_type,target_id) VALUES (%s,'voice.delete','voice_profile',%s)",
                (user_id, str(profile_id)),
            )
        return row


def user_counts(user_id) -> dict:
    with connection() as conn:
        return conn.execute("SELECT (SELECT count(*) FROM voice_profiles WHERE user_id=%s) voices,(SELECT count(*) FROM generations WHERE user_id=%s) outputs", (user_id,user_id)).fetchone()


if __name__ == "__main__" and len(sys.argv) > 1 and sys.argv[1] == "migrate":
    migrate()
    print("Migrações PostgreSQL aplicadas.")
