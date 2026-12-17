"""Real VP9 capability probe with a controlling terminal (Linux regression)."""
import json
import os
from pathlib import Path
import pty
import signal
import sys
import tempfile
import time


def main():
    binary = str(Path(sys.argv[1]).resolve(strict=True))
    policy = json.dumps(dict(container="webm", codec="vp9", acceleration="cpu",
                             quality="speed", purpose="preview"))
    tests_root = Path(__file__).resolve().parents[3] / "var/tests"
    tests_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="sister-media-terminal-", dir=tests_root) as temp:
        root = Path(temp)
        env = dict(os.environ, SISTER_MEDIA_DATA_DIR=str(root / "media"))
        pid, master = pty.fork()
        if pid == 0:
            try:
                # Keep stdin attached to the controlling terminal, as in a shell.
                with (root / "stdout").open("wb") as out, (root / "stderr").open("wb") as err:
                    os.dup2(out.fileno(), 1)
                    os.dup2(err.fileno(), 2)
                    os.execve(binary, [binary, "select", policy], env)
            except BaseException:
                os._exit(127)
        status = None
        try:
            deadline = time.monotonic() + 100
            while time.monotonic() < deadline:
                waited, value = os.waitpid(pid, os.WNOHANG)
                if waited == pid:
                    status = value
                    break
                time.sleep(0.05)
            if status is None:
                raise AssertionError("Media capability CLI did not finish with a controlling terminal")
            raw = (root / "stdout").read_text()
            err = (root / "stderr").read_text()
            if os.waitstatus_to_exitcode(status) != 0:
                raise AssertionError(f"Media selection failed: {raw}\n{err}")
            data = json.loads(raw)
            assert data["codec"] == "vp9" and data["container"] == "webm", data
            sample = data["sample"]
            assert sample["status"] == "available", sample
            assert sample["validation"]["valid"], sample
            assert sample["encode_timeout"] is False, sample
            assert sample["encode_stop_signal"] == 0, sample
            assert sample["encode_term_signal"] == 0, sample
            print("VP9 encode/decode probe passed with a controlling terminal.")
        finally:
            if status is None:
                try:
                    os.kill(pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                os.waitpid(pid, 0)
            os.close(master)


if __name__ == "__main__":
    main()
