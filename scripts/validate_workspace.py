#!/usr/bin/env python3
import json
from pathlib import Path

root = Path(__file__).resolve().parents[1]
resources = json.loads((root / "config/local_resources.json").read_text())
manifest = json.loads((root / "contracts/system_manifest.json").read_text())
sister_api = json.loads((root / "contracts/sister_api_v1.json").read_text())

assert manifest["system_id"] == resources["system_id"] == "sister_studio"
version_file = root / "VERSION"
if version_file.exists():
    expected_version = version_file.read_text().strip()
    assert manifest["system_version"] == expected_version, f"Versão no manifesto ({manifest['system_version']}) difere de VERSION ({expected_version})"
else:
    assert manifest["system_version"] == "0.3.0-alpha.12"
assert manifest["license"] == "GPL-3.0-only"
assert manifest["sister_integration"]["status"] == "phase_1_implemented"
assert sister_api["status"] == "phase_1_implemented"
assert sister_api["contract_id"] == "sister-studio.integration"
assert sister_api["privacy"]["default"] == "no_personal_data"
assert sister_api["privacy"]["internal_user_id_exposed"] is False
ports = [item["port"] for item in resources["resources"]]
assert len(ports) == len(set(ports)), "Há portas duplicadas no Sister-Studio."
for path in (
    "LICENSE",
    "apps/audio/CMakeLists.txt",
    "services/voice/app.py",
    "services/video/app.py",
    "scripts/run_all.sh",
    "docs/governance/DATA_PROTECTION.md",
    "docs/governance/SISTER_API.md",
    "contracts/sister_api_v1.json",
    "contracts/sister/sister_studio_capabilities.schema.json",
    "contracts/sister/sister_studio_health.schema.json",
):
    assert (root / path).is_file(), f"Arquivo obrigatório ausente: {path}"
print(f"Sister-Studio workspace validado: {len(ports)} recursos, {len(manifest['modules'])} módulos.")
