import hashlib
import subprocess
from pathlib import Path
from html.parser import HTMLParser
from urllib.parse import urljoin, urlsplit, unquote

from pip._vendor.packaging.tags import sys_tags
from pip._vendor.packaging.utils import parse_wheel_filename
from pip._vendor.packaging.specifiers import SpecifierSet
from pip._vendor.packaging.version import Version

import platform

PROXY = "http://200.132.3.3:3128"

PYPI = "https://pypi.org/simple/"
ROCM = "https://download.pytorch.org/whl/rocm7.1/"

WHEELS = Path("wheelhouse")
INDEXES = Path("indexes")

WHEELS.mkdir(exist_ok=True)
INDEXES.mkdir(exist_ok=True)

TAGS = {tag: i for i, tag in enumerate(sys_tags())}

PACKAGES = [
    (PYPI, "filelock", ""),
    (PYPI, "typing-extensions", ">=4.10.0"),
    (PYPI, "setuptools", ""),
    (PYPI, "sympy", ">=1.13.3"),
    (PYPI, "mpmath", ">=1.1.0,<1.4"),
    (PYPI, "networkx", ">=2.5.1"),
    (PYPI, "jinja2", ""),
    (PYPI, "markupsafe", ">=2.0"),
    (PYPI, "fsspec", ">=0.8.5"),
    (PYPI, "numpy", ""),
    (PYPI, "pillow", ">=5.3.0"),
    (ROCM, "triton-rocm", "==3.6.0"),
    (ROCM, "torchvision", "==0.25.0+rocm7.1"),
    (ROCM, "torchaudio", "==2.10.0+rocm7.1"),
]

def download(url, dest):
    subprocess.run([
        "curl", "-q",
        "--fail", "--location",
        "--retry", "3",
        "--proxy", PROXY,
        "--proto", "=https",
        "--proto-redir", "=https",
        url, "-o", str(dest)
    ], check=True)

class IndexParser(HTMLParser):
    def __init__(self):
        super().__init__()
        self.links = []

    def handle_starttag(self, tag, attrs):
        if tag == "a":
            self.links.append(dict(attrs))

def fetch(base, package, requirement):
    url = f"{base}{package}/"
    index = INDEXES / f"{package}.html"

    print(f"\n===== {package} =====", flush=True)

    download(url, index)

    parser = IndexParser()
    parser.feed(index.read_text())

    candidates = []

    for attrs in parser.links:
        if "data-yanked" in attrs:
            continue

        href = urljoin(url, attrs.get("href", ""))
        parts = urlsplit(href)
        filename = unquote(parts.path.rsplit("/", 1)[-1])

        if not filename.endswith(".whl"):
            continue

        if not parts.fragment.startswith("sha256="):
            continue

        try:
            _, version, _, tags = parse_wheel_filename(filename)

            if version.is_prerelease:
                continue

            if not SpecifierSet(requirement).contains(version):
                continue

            requires_python = attrs.get("data-requires-python")

            if requires_python and not SpecifierSet(
                requires_python
            ).contains(Version(platform.python_version())):
                continue

            compatible = [
                TAGS[tag] for tag in tags if tag in TAGS
            ]

            if not compatible:
                continue

            candidates.append((
                version,
                -min(compatible),
                filename,
                href.split("#", 1)[0],
                parts.fragment.split("=", 1)[1]
            ))

        except ValueError:
            continue

    if not candidates:
        raise RuntimeError(f"No compatible wheel: {package}")

    _, _, filename, href, expected = max(candidates)

    dest = WHEELS / filename
    partial = WHEELS / (filename + ".part")

    def verify(path):
        with path.open("rb") as f:
            return hashlib.file_digest(f, "sha256").hexdigest() == expected

    if dest.exists():
        if verify(dest):
            print(f"CACHE PASS: {filename}")
            return
        raise RuntimeError(f"Invalid cached wheel: {filename}")

    download(href, partial)

    if not verify(partial):
        raise RuntimeError(f"SHA256 FAIL: {filename}")

    partial.rename(dest)

    print(f"SHA256 PASS: {filename}", flush=True)

for args in PACKAGES:
    fetch(*args)

print("\n===== SIS FETCH: PASS =====")
