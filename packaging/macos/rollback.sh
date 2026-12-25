#!/bin/bash
# Launch this copy from the staging directory, outside the bundle being swapped.
set -euo pipefail
target=$1
pid=$2
expected=$3
stage=$(cd "$(dirname "$0")" && pwd -P)
candidate="$stage/Kol.app"
[[ -d "$target" && ! -L "$target" && -d "$candidate" && ! -L "$candidate" ]] || exit 1
[[ $pid =~ ^[1-9][0-9]*$ && $expected =~ ^[a-fA-F0-9]{40}$ ]] || exit 1
for attempt in {1..300}; do
  if ! kill -0 "$pid" 2>/dev/null; then break; fi
  sleep 0.1
done
if kill -0 "$pid" 2>/dev/null; then exit 1; fi
relaunch() { /usr/bin/open -n "$target" --args desktop --tray; }
# Retain the original and relaunch it on any failure, including an invalid copy.
restore() {
  trap - EXIT
  if [[ -d "$stage/Original.app" ]]; then
    if [[ -d "$target" ]]; then /bin/mv "$target" "$stage/Rejected.app" || exit 1; fi
    /bin/mv "$stage/Original.app" "$target" || exit 1
  fi
  relaunch || true
  exit 1
}
trap restore EXIT
# macOS still ships Bash 3.2. Guard every precondition explicitly, including
# compound commands, and never let a successful relaunch mask a failed swap.
/usr/bin/codesign --verify --strict --deep "$candidate" || exit 1
actual=$(/usr/bin/codesign -dv --verbose=4 "$candidate" 2>&1 | /usr/bin/sed -n 's/^CDHash=//p') || exit 1
[[ "$actual" == "$expected" ]] || exit 1
/bin/mv "$target" "$stage/Original.app" || exit 1
/bin/mv "$candidate" "$target" || exit 1
relaunch || exit 1
trap - EXIT
/bin/rm -rf -- "$stage/Original.app"
/bin/rm -f -- "$stage/rollback.sh"
/bin/rmdir "$stage"
