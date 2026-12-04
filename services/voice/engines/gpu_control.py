"""Thin inference mechanism: C++ admission/pacing, CUDA synchronization and sleep."""
import contextvars
import ctypes
import functools
import os
import time
from pathlib import Path

from fastapi import HTTPException

ROOT = Path(__file__).resolve().parents[3]
_CURRENT = contextvars.ContextVar('sister_gpu_lease', default=None)


@functools.lru_cache(maxsize=1)
def native():
    path = os.environ.get('SISTER_GPU_CONTROL_LIBRARY', str(ROOT / 'var/tools/gpu/lib/libsister_gpu_control.so'))
    library = ctypes.CDLL(path)
    library.sister_gpu_acquire.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
    library.sister_gpu_acquire.restype = ctypes.c_void_p
    library.sister_gpu_last_error.restype = ctypes.c_char_p
    for name in ('step_begin', 'step_end', 'resume', 'release'):
        function = getattr(library, 'sister_gpu_' + name)
        function.argtypes = [ctypes.c_void_p]
        function.restype = ctypes.c_longlong if name == 'step_end' else (None if name == 'release' else ctypes.c_int)
    return library


def configuration():
    return {'enabled': os.environ.get('SISTER_GPU_CONTROL_ENABLED') == '1',
            'mechanism': 'cpp_cooperative_duty_cycle',
            'hard_device_percent_limit': False}


class GpuControl:
    def __init__(self, gpu_available):
        self.enabled = configuration()['enabled'] and gpu_available
        self.handle = None
        self.token = None

    def __enter__(self):
        if _CURRENT.get() is not None:
            return self
        if not self.enabled:
            return self
        try:
            self.library = native()
            self.handle = self.library.sister_gpu_acquire(
                b'/sys/class/drm', str(ROOT / 'var/run/gpu').encode())
        except (OSError, AttributeError) as error:
            raise HTTPException(503, 'Controle GPU indisponível; inferência não iniciada.') from error
        if not self.handle:
            reason = self.library.sister_gpu_last_error().decode('ascii', errors='replace')
            raise HTTPException(503, f'Inferência aguardando recurso GPU: {reason}. Nenhuma tarefa foi agendada.',
                                headers={'Retry-After': '30'})
        self.token = _CURRENT.set(self)
        return self

    def __exit__(self, *_):
        if self.token is not None:
            _CURRENT.reset(self.token)
        if self.handle:
            # Synchronization failure deliberately retains the native OS lease
            # until worker exit. Never admit work while GPU commands might run.
            import torch
            torch.cuda.synchronize()
            self.library.sister_gpu_release(self.handle)
            self.handle = None


def before_step(check):
    control = _CURRENT.get()
    if control is None:
        return
    check()
    import torch
    torch.cuda.synchronize()
    if control.library.sister_gpu_step_begin(control.handle) != 0:
        raise HTTPException(503, 'Falha no controle GPU.')


def after_step(check):
    control = _CURRENT.get()
    if control is None:
        return
    import torch
    torch.cuda.synchronize()
    pause_us = control.library.sister_gpu_step_end(control.handle)
    if pause_us < 0:
        raise HTTPException(503, 'Falha no controle GPU.')
    deadline = time.monotonic() + pause_us / 1_000_000
    while True:
        check()
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        time.sleep(min(remaining, .05))
    if control.library.sister_gpu_resume(control.handle) != 0:
        raise HTTPException(503, 'Falha no controle GPU.')
