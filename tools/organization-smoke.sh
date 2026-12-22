#!/usr/bin/env bash
# Run in an isolated X display and D-Bus session. No real wallet, model calls or login items.
set -euo pipefail
umask 077
cli=$(realpath "$1")
temp=$(mktemp -d)
port=$(python3 -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1])')
url="http://127.0.0.1:$port"
project="kol-config-test-$$"
compose=(docker compose --project-name "$project" --file service/compose.yaml --env-file "$temp/.env")
pid=
stop_tray() {
    if [[ -n "$pid" ]]; then
        kill -TERM "$pid" 2>/dev/null || true
        wait "$pid" || true
        pid=
    fi
}
cleanup() {
    stop_tray
    "${compose[@]}" down --rmi local >/dev/null 2>&1 || true
    rm -rf -- "$temp"
}
trap cleanup EXIT
mkdir "$temp/bin" "$temp/data" "$temp/run"
cat > "$temp/bin/secret-tool" <<'TOOL'
#!/bin/sh
case $1 in
    store) cat > "$KOL_HOME/test-key" ;;
    lookup) test -f "$KOL_HOME/test-key" && cat "$KOL_HOME/test-key" ;;
    clear) rm -f "$KOL_HOME/test-key" ;;
    *) exit 1 ;;
esac
TOOL
chmod +x "$temp/bin/secret-tool"
client=(env HOME="$temp" KOL_HOME="$temp/data" TRANSCRIBE_STATE_DIR="$temp/workbench"
    PATH="$temp/bin:$PATH" XDG_CURRENT_DESKTOP=Test XDG_RUNTIME_DIR="$temp/run" QT_QPA_PLATFORM=xcb "$cli")
prefs="$temp/data/settings.json"
echo '{"autoCatalog":false,"autoUpdate":false,"featureRules":false,"paste":false,"startAtLogin":false}' > "$prefs"
config() {
    printf 'KOL_ORG_NAME=Test\nKOL_GATEWAY_URL=https://%s.invalid/v1\nKOL_SPEECH_MODEL=%s,fast\nKOL_CLEANUP_MODEL=clean\nKOL_CONFIG_PORT=%s\n' "$1" "$1" "$port" > "$temp/.env"
    "${compose[@]}" up -d --build --wait --wait-timeout 60
}
config first
setup=(setup --config-url "$url" --import none --network-proxy direct --no-identity --json)
"${client[@]}" "${setup[@]}" | jq -e '.ok and (.data.applied | not) and .data.speech=="first"'
test ! -f "$temp/data/test-key"
echo "fixture" | "${client[@]}" "${setup[@]}" --key-stdin --apply | jq -e '.ok and .data.applied'
id=$(jq -er '.provider | select(startswith("custom-work-"))' "$prefs")
! grep -q fixture "$prefs"
config second
"${client[@]}" desktop --tray >"$temp/log" 2>&1 &
pid=$!
for _ in {1..120}; do
    kill -0 "$pid" || { cat "$temp/log"; exit 1; }
    if jq -e '.model == "second"' "$prefs" >/dev/null; then break; fi
    sleep .1
done
jq -e --arg id "$id" '.provider==$id and .model=="second" and .customProviders[0].base=="https://second.invalid/v1"' "$prefs"
"${client[@]}" organization status --json | jq -e '.ok and .data.enabled and .data.checkedAt>0'
config third
"${client[@]}" organization refresh --json | jq -e '.ok and .data.error==""'
jq -e --arg id "$id" '.provider==$id and .model=="third" and .customProviders[0].base=="https://third.invalid/v1"' "$prefs"
cp "$prefs" "$temp/last"
"${compose[@]}" stop
if "${client[@]}" organization refresh --json > "$temp/failure"; then exit 1; fi
jq -e '.ok==false' "$temp/failure"
"${client[@]}" organization status --json | jq -e '.data.error!="" and .data.checkedAt>0'
cmp "$prefs" "$temp/last"
stop_tray
echo "Kol enrollment, automatic and manual refresh and offline fallback passed."
