#!/usr/bin/env bash
# Source from the common launcher; resolves once for every product module.
# No dependency installation or OS changes.
set -euo pipefail
media_workspace_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cmake -S "$media_workspace_root/apps/audio" -B "$media_workspace_root/apps/audio/build" -G Ninja >/dev/null
cmake --build "$media_workspace_root/apps/audio/build" --target sister_media_cli >/dev/null
export SISTER_MEDIA_MANAGER="${SISTER_MEDIA_MANAGER:-$media_workspace_root/apps/audio/build/sister_media}"
media_resolved_json="$("$SISTER_MEDIA_MANAGER" resolve)"
SISTER_MEDIA_FFMPEG="$(python3 -c 'import json,sys;print(json.load(sys.stdin)["ffmpeg"])' <<<"$media_resolved_json")"
SISTER_MEDIA_FFPROBE="$(python3 -c 'import json,sys;print(json.load(sys.stdin)["ffprobe"])' <<<"$media_resolved_json")"
export SISTER_MEDIA_FFMPEG SISTER_MEDIA_FFPROBE
unset media_resolved_json media_workspace_root
