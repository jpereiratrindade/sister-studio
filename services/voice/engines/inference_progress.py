"""Qwen talker forward-call telemetry and cooperative cancellation."""
import json
import threading
import time
from pathlib import Path

from fastapi import HTTPException
try:
    from . import gpu_control
except ImportError:
    import gpu_control


from collections.abc import Sequence


class QwenProgress:
    def __init__(self, cancel_file: str, root: Path | Sequence[Path], items: int):
        self.cancel = Path(cancel_file).resolve() if cancel_file else None
        roots = (root,) if isinstance(root, Path) else tuple(root)
        if self.cancel and (
            not any(self.cancel.is_relative_to(r.resolve()) for r in roots)
            or self.cancel.name != "cancel"
            or not self.cancel.parent.is_dir()
        ):
            raise HTTPException(status_code=400, detail="Controle de execução inválido.")
        self.items, self.item, self.completed = items, 0, 0
        self.finished = 0
        self.lock = threading.Lock()
        self.update("loading")

    def check(self):
        if self.cancel and self.cancel.is_file():
            raise HTTPException(status_code=409, detail="Síntese interrompida pelo usuário.")

    def download_bar(self):
        from tqdm.auto import tqdm
        progress = self

        class CancelableDownload(tqdm):
            def __init__(self, *args, **kwargs):
                kwargs["disable"] = True
                super().__init__(*args, **kwargs)

            def update(self, amount=1):
                progress.check()
                return super().update(amount)

        return CancelableDownload

    def update(self, phase):
        self.check()
        if not self.cancel:
            return
        # Qwen ends on EOS; the total number of audio tokens is unknown.
        percent = int(100 * self.finished / self.items) if self.items > 1 and phase in ("synthesizing", "finalizing") else None
        payload = {"phase": phase, "percent": percent, "completed_steps": self.completed,
                   "counter_unit": "talker_forward_calls",
                   "completed_tokens": self.completed,  # Legacy alias; not a token count.
                   "item": self.item, "total_items": self.items, "updated_at": time.time()}
        target = self.cancel.with_name("progress.json")
        temporary = target.with_suffix(".tmp")
        temporary.write_text(json.dumps(payload), encoding="utf-8")
        temporary.replace(target)

    def begin(self, index):
        with self.lock:
            self.item = index
            self.update("preparing")

    def before_step(self, module, args):
        self.check()
        gpu_control.before_step(self.check)

    def after_step(self, module, args, output):
        gpu_control.after_step(self.check)
        with self.lock:
            self.completed += 1
            self.update("synthesizing")

    def finish_item(self, index):
        with self.lock:
            self.finished = index + 1
            self.update("finalizing")
