"""Local inference telemetry; C++ owns job lifecycle and cancellation requests."""
import json
import time
from pathlib import Path
from fastapi import HTTPException


class TranscriptionProgress:
    def __init__(self, cancel_file, root):
        self.cancel = Path(cancel_file).resolve() if cancel_file else None
        root = Path(root).resolve()
        if self.cancel and (self.cancel.name != "cancel" or
                            self.cancel.parent.parent.parent != root or
                            not self.cancel.parent.is_dir()):
            raise HTTPException(400, "Controle de transcrição inválido.")
        self.update("loading")

    def check(self, *args):
        if self.cancel and self.cancel.exists():
            raise HTTPException(409, "Transcrição cancelada pelo usuário.")

    def update(self, phase, completed=0, total=None):
        self.check()
        if not self.cancel:
            return
        value = {"phase": phase, "completed": completed, "total": total,
                 "percent": int(100 * completed / total) if total else None,
                 "updated_at": time.time()}
        target = self.cancel.with_name("progress.json")
        temporary = target.with_suffix(".tmp")
        temporary.write_text(json.dumps(value), encoding="utf-8")
        temporary.chmod(0o600)
        temporary.replace(target)
