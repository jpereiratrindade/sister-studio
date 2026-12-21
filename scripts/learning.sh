#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
data="$root/var/learning"
build="$data/build"
url=http://127.0.0.1:18015
unit=sister-studio-learning.service
unitdir="${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user"
appdir="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
icon="$root/packages/learning/web/panda.svg"
# systemd quoting for literal paths (no shell expansion, % escapes specifiers).
quote_unit(){ local x=${1//\\/\\\\}; x=${x//\"/\\\"}; x=${x//%/%%}; x=${x//\$/\$\$}; printf '"%s"' "$x"; }
quote_desktop(){ local x=${1//\\/\\\\}; x=${x//\"/\\\"}; x=${x//\`/\\\`}; x=${x//\$/\\\$}; x=${x//%/%%}; printf '"%s"' "$x"; }
compile(){
  umask 077; mkdir -p "$data"; chmod 700 "$data"
  cmake -S "$root/packages/learning" -B "$build" -DCMAKE_BUILD_TYPE=Release
  cmake --build "$build" --parallel "${SISTER_LEARNING_JOBS:-2}"
}
install_unit(){
  mkdir -p "$unitdir"
  {
    printf '[Unit]\nDescription=Sister-Studio Learning (local)\n[Service]\nType=simple\nUMask=0077\nEnvironment='
    quote_unit "SISTER_STUDIO_ROOT=$root"
    printf '\nExecStart='
    quote_unit "$build/sister_learning"
    printf ' '
    quote_unit "$data"
    printf ' '
    quote_unit "$root/packages/learning/web"
    printf '\nRestart=on-failure\nRestartSec=2\n[Install]\nWantedBy=default.target\n'
  } > "$unitdir/$unit"
  systemctl --user daemon-reload
}
health(){ curl --noproxy '*' -fsS --max-time 2 "$url/api/health" 2>/dev/null | grep -q '"module":"learning"'; }
api_post(){
  local path="$1"
  local body="${2:-{}}"
  curl --noproxy '*' -fsS -X POST "$url$path" \
    -H "Origin: $url" -H "X-Sister-Learning: 1" -H "Content-Type: application/json" \
    --data "$body"
}
start(){
  if systemctl --user is-active --quiet "$unit" && health; then echo "Learning ativo: $url"; return; fi
  compile; install_unit; systemctl --user restart "$unit"
  for _ in {1..30}; do if health; then echo "Learning pronto: $url"; return; fi; sleep .2; done
  echo 'Learning não respondeu. Consulte ./sister learning logs' >&2; return 1
}
open_app(){
  start
  local browser
  for browser in google-chrome google-chrome-stable chromium chromium-browser; do
    if command -v "$browser" >/dev/null; then exec "$browser" --app="$url"; fi
  done
  exec xdg-open "$url"
}
cmd_generate(){
  start >/dev/null
  local engine="${SISTER_LEARNING_ENGINE:-qwen3-tts-0.6b-customvoice}"
  local speaker="${SISTER_LEARNING_SPEAKER:-Serena}"
  local scope="missing"
  local limit="20"
  local include_examples="false"
  local include_slow="false"
  while [[ $# -gt 0 ]]; do
    case "$1" in
      --engine) engine="$2"; shift 2 ;;
      --speaker) speaker="$2"; shift 2 ;;
      --scope) scope="$2"; shift 2 ;;
      --limit) limit="$2"; shift 2 ;;
      --examples) include_examples="true"; shift ;;
      --slow) include_slow="true"; shift ;;
      *) echo "Opção desconhecida: $1" >&2; return 2 ;;
    esac
  done
  local payload
  payload="$(python3 -c 'import json,sys; print(json.dumps({"engine":sys.argv[1],"speaker":sys.argv[2],"scope":sys.argv[3],"limit":int(sys.argv[4]),"include_examples":sys.argv[5]=="true","include_slow":sys.argv[6]=="true"}))' "$engine" "$speaker" "$scope" "$limit" "$include_examples" "$include_slow")"
  api_post "/api/pronunciations/generate" "$payload"
  echo
  while true; do
    local state
    state="$(curl --noproxy '*' -fsS "$url/api/pronunciations/job")"
    python3 -c 'import json,sys; d=json.loads(sys.stdin.read()); print(f"\r[{d[\"status\"]}] {d[\"completed\"]}/{d[\"total\"]} (falhas: {d[\"failed\"]}) {d.get(\"current_text\",\"\")}", end="", flush=True); sys.exit(0 if d["status"]=="running" else 1)' <<<"$state" || { echo; break; }
    sleep 1
  done
}
case "${1:-help}" in
  build) compile ;;
  start) start ;;
  stop) systemctl --user stop "$unit" ;;
  restart) systemctl --user stop "$unit" || true; start ;;
  status) if systemctl --user is-active --quiet "$unit" && health; then echo "Learning ativo: $url"; else echo 'Learning parado ou indisponível'; exit 1; fi ;;
  open) open_app ;;
  seed) start >/dev/null; api_post "/api/seed" "{}"; echo ;;
  generate) shift; cmd_generate "$@" ;;
  export-pack)
    out="${2:-sister-learning-pronunciations.zip}"
    start >/dev/null
    curl --noproxy '*' -fsS "$url/api/pronunciations/pack" -o "$out"
    echo "Pacote salvo em: $out" ;;
  import-pack)
    pack="${2:-}"
    [[ -f "$pack" ]] || { echo "Uso: ./sister learning import-pack <arquivo.zip>" >&2; exit 2; }
    start >/dev/null
    curl --noproxy '*' -fsS -X POST "$url/api/pronunciations/pack" \
      -H "Origin: $url" -H "X-Sister-Learning: 1" -H "Content-Type: application/zip" \
      --data-binary @"$pack"
    echo ;;
  autostart)
    case "${2:-}" in
      enable) start; systemctl --user enable "$unit" ;;
      disable) systemctl --user disable "$unit" ;;
      status) systemctl --user is-enabled "$unit" ;;
      *) echo "Uso: ./sister learning autostart {enable|disable|status}"; exit 2 ;;
    esac ;;
  logs) journalctl --user -u "$unit" -n 60 --no-pager ;;
  test) compile; python3 "$root/packages/learning/tests/smoke.py" "$build/sister_learning" "$root/packages/learning/web" "${2:-}" ;;
  desktop)
    [[ "${2:-}" == install ]] || { echo 'Uso: ./sister learning desktop install' >&2; exit 2; }
    start
    mkdir -p "$appdir"
    { printf '[Desktop Entry]\nType=Application\nName=Sister-Studio Aprendizagem\nComment=Mandarim e flashcards locais\nExec='; quote_desktop "$root/sister"; printf ' learning open\nIcon=%s\nTerminal=false\nCategories=Education;Languages;\n' "$icon"; } > "$appdir/sister-studio-learning.desktop"
    echo 'Atalho instalado. Procure Sister-Studio Aprendizagem no GNOME e adicione aos favoritos.' ;;
  *) echo 'Uso: ./sister learning {build|start|stop|restart|status|open|seed|generate|export-pack|import-pack|logs|test [planilha.xlsx]|desktop install|autostart enable}' ;;
esac
