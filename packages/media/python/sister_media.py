"""Thin binding to the shared C++20 MediaCapabilityManager. No selection policy here."""
import functools
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]

class CapabilityUnavailable(RuntimeError):
    pass

def invoke(command, *arguments):
    binary = os.environ.get("SISTER_MEDIA_MANAGER", str(ROOT / "apps/audio/build/sister_media"))
    result = subprocess.run([binary, command, *arguments], capture_output=True, text=True, timeout=360)
    try:
        data = json.loads(result.stdout)
    except ValueError as error:
        raise RuntimeError("MediaCapabilityManager returned an invalid response") from error
    if result.returncode == 77:
        raise CapabilityUnavailable(data.get("error", "Media capability unavailable"))
    if result.returncode:
        raise RuntimeError(data.get("error", "Media capability validation failed"))
    return data

@functools.lru_cache(maxsize=1)
def executables():
    return invoke("resolve")

def executable(name):
    return executables()[name]

def select(**request):
    return invoke("select", json.dumps(request))

def prepare(command, selection):
    options = selection["parameters"]
    command = list(command)
    for index in range(len(command) - len(options) + 1):
        if command[index:index + len(options)] == options:
            del command[index:index + len(options)]
            break
    return invoke("prepare", json.dumps({"arguments": command, "selection": selection}))

def record(output, selection):
    validation = invoke("validate", str(output), selection["container"], selection["codec"])
    report = {**selection, "validation": validation}
    target = Path(str(output) + ".media.json")
    temporary = target.with_suffix(target.suffix + ".tmp")
    with temporary.open("w") as stream:
        os.chmod(temporary, 0o600)
        json.dump(report, stream, ensure_ascii=False, indent=2)
    temporary.replace(target)
    return report
