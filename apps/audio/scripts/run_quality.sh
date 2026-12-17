#!/usr/bin/env bash

set -euo pipefail

BUILD_DIR="${BUILD_DIR:-build}"

cmake -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build "$BUILD_DIR"
ctest --test-dir "$BUILD_DIR" --output-on-failure
./scripts/check_canonical_midi.sh

if command -v node >/dev/null 2>&1; then
    node --check web/sound-lab.js
    node --check web/platform-home.js
    node --check web/app.js
    node --check web/podcast.js
    node --check web/podcast-editor.js
    node --check web/podcast-episodes.js
    node --check web/settings.js
    node --check web/gpu-usage.js
    node --check web/record-tools.js
    bash ../../scripts/sync_studio_assets.sh --check
    python3 -m py_compile ../../packages/media/python/sister_media.py
    node --test ../../packages/media/tests/capabilities.test.cjs
fi

if command -v clang-format >/dev/null 2>&1; then
    find src include tests -type f \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 -r clang-format --dry-run --Werror
fi

if command -v clang-tidy >/dev/null 2>&1; then
    find src tests -type f -name '*.cpp' -print0 | xargs -0 -r -n 1 clang-tidy -p "$BUILD_DIR" --config-file=.clang-tidy --quiet
fi

python3 -m json.tool ../../contracts/podcast_v1.json >/dev/null
python3 -m json.tool ../../contracts/animation_package_v1.json >/dev/null
python3 -m json.tool ../../contracts/studio_records_v1.json >/dev/null
python3 scripts/validate_tool_contracts.py
python3 scripts/validate_governance_repo.py
bash -n scripts/*.sh
