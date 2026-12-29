#!/usr/bin/env bash
# Run in an isolated X display and D-Bus session. No real wallet, model calls or login items.
set -euo pipefail
umask 077
cli=$(realpath "$1")
temp=$(mktemp -d)
read -r port admin_port < <(python3 -c '
import socket
listeners = [socket.socket(), socket.socket()]
for s in listeners: s.bind(("127.0.0.1", 0))
print(*(s.getsockname()[1] for s in listeners))')
url="http://127.0.0.1:$port"
project="kol-config-test-$$"
compose=(docker compose --project-name "$project" --file service/compose.yaml --env-file "$temp/.env")
pid=
proxy=
unset KOL_FEATURE_POLICY KOL_GATEWAY_KEY KOL_CONFIG_TOKEN KOL_GATEWAY_URL KOL_ORG_NAME KOL_SPEECH_MODEL KOL_CLEANUP_MODEL
unset KOL_CONFIG_PORT KOL_ADMIN_PORT KOL_STATS_DB KOL_STATS_TOKEN KOL_LITELLM_ADMIN_KEY KOL_LITELLM_ADMIN_URL
unset KOL_UPDATE_MINIMUM KOL_UPDATE_RECOMMENDED KOL_UPDATE_CHANNEL KOL_UPDATE_ROLLOUT KOL_UPDATE_PAUSED
stop_tray() {
    if [[ -n "$pid" ]]; then
        kill -TERM "$pid" 2>/dev/null || true
        wait "$pid" || true
        pid=
    fi
}
cleanup() {
    if [[ -n "$proxy" ]]; then kill "$proxy" || true; fi
    stop_tray
    "${compose[@]}" down --volumes --rmi local >/dev/null 2>&1 || true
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
    cat >> "$temp/.env" <<ENV
KOL_ADMIN_PORT=$admin_port
KOL_FEATURE_POLICY='{"defaults":{"featureCli":true}}'
KOL_STATS_DB=/data/stats.sqlite3
KOL_STATS_TOKEN=fixture-aggregate-test-authorization-only
KOL_UPDATE_MINIMUM=99.0.0
KOL_UPDATE_RECOMMENDED=99.1.0
KOL_UPDATE_ROLLOUT=0
KOL_UPDATE_CHANNEL=preview
KOL_UPDATE_PAUSED=true
ENV
    if [[ -n "${2:-}" ]]; then
        sed -i '/^KOL_FEATURE_POLICY=/d' "$temp/.env"
        echo "KOL_FEATURE_POLICY='{\"users\":{\"tester\":{\"featureCli\":true}}}'" >> "$temp/.env"
        printf 'KOL_GATEWAY_KEY=%s\nKOL_CONFIG_TOKEN=1234567890abcdefghijklmnopqrstuvwxyz\n' "$2" >> "$temp/.env"
    fi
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
# A loopback stand-in for the deployment's authenticated proxy.
python3 - "$port" "$temp" <<'PROXY' &
import http.client, http.server, pathlib, sys
directory = pathlib.Path(sys.argv[2])
class Proxy(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        upstream = http.client.HTTPConnection("127.0.0.1", int(sys.argv[1]))
        headers = {"X-Kol-Managed-Key": self.headers.get("X-Kol-Managed-Key", "")}
        headers["X-Kol-Features"] = self.headers.get("X-Kol-Features", "")
        headers["X-Kol-User"] = "other" if (directory / "revoke").exists() else "tester"
        if not (directory / "deny").exists():
            headers["Authorization"] = "Bearer 1234567890abcdefghijklmnopqrstuvwxyz"
        upstream.request("GET", self.path, headers=headers)
        reply = upstream.getresponse()
        self.send_response(reply.status)
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(reply.read())
        upstream.close()
server = http.server.HTTPServer(("127.0.0.1", 0), Proxy)
(directory / "port").write_text(str(server.server_port))
server.serve_forever()
PROXY
proxy=$!
config fourth fixture-managed-a
url="http://127.0.0.1:$(cat "$temp/port")"
echo '{"autoCatalog":false,"autoUpdate":false,"featureRules":false,"paste":false,"startAtLogin":false}' > "$prefs"
rm "$temp/data/test-key"
setup=(setup --config-url "$url" --import none --network-proxy direct --organization staff --json)
"${client[@]}" "${setup[@]}" > "$temp/preview"
jq -e '.ok and .data.managedKey' "$temp/preview"
test ! -f "$temp/data/test-key"
"${client[@]}" "${setup[@]}" --apply > "$temp/apply"
jq -e '.ok and .data.keySaved' "$temp/apply"
jq -e '.key=="fixture-managed-a"' "$temp/data/test-key"
"${client[@]}" desktop --tray >"$temp/log" 2>&1 &
pid=$!
jq -e '.featureCli and (.featureMeetings | not) and (.featureMods | not)' "$prefs"
config fourth fixture-managed-b
"${client[@]}" organization refresh --json > "$temp/refresh"
jq -e '.ok and .data.managedKey' "$temp/refresh"
jq -e '.key=="fixture-managed-b"' "$temp/data/test-key"
jq -e '.customProviders[0].litellm == {"identity":"username","organization":"staff"}' "$prefs"
touch "$temp/deny"
if "${client[@]}" organization refresh --json > "$temp/failure"; then exit 1; fi
jq -e '.key=="fixture-managed-b"' "$temp/data/test-key"
if grep -q fixture-managed "$prefs" "$temp"/{log,preview,apply,refresh,failure}; then exit 1; fi
# A refresh can revoke CLI access in the current resident. Setup still
# needs a minimal liveness check, but must not disclose the active context.
rm "$temp/deny"
touch "$temp/revoke"
"${client[@]}" organization refresh --json | jq -e '.ok'
jq -e '(.featureCli | not)' "$prefs"
"${client[@]}" recording status --json | jq -e '.ok and (.data | has("state") and (has("lastApp") or has("pasteStatus") or has("queue") | not))'
if "${client[@]}" history list --json > "$temp/blocked"; then exit 1; fi
jq -e '(.ok | not) and (.error | contains("disabled"))' "$temp/blocked"
stop_tray
"${client[@]}" "${setup[@]}" --cli on --apply | jq -e '.ok and (.data.cli | not)'
jq -e '(.featureCli | not)' "$prefs"
echo "Kol enrollment, key rotation, authenticated refresh, grant revocation and offline fallback passed."
if command -v bwrap >/dev/null && bwrap --ro-bind / / -- true 2>/dev/null; then
    config voice-one private-fixture-credential
    node tools/enrollment-smoke.mjs "$cli" "$port" "$admin_port"
else
    echo "Skipping the isolated HTTPS fixture because bubblewrap is unavailable."
fi
