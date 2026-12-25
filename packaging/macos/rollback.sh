#!/bin/bash
# Launch this copy from the staging directory, outside the bundle being swapped.
set -eu
target=$1
pid=$2
expected=$3
stage=$(cd "$(dirname "$0")" && pwd -P)
candidate="$stage/Kol.app"
test -d "$target" && test ! -L "$target" && test -d "$candidate" && test ! -L "$candidate"
[[ $pid =~ ^[0-9]+$ && $expected =~ ^[a-fA-F0-9]{40}$ ]]
for attempt in {1..300}; do
  if ! kill -0 "$pid" 2>/dev/null; then break; fi
  sleep 0.1
done
if kill -0 "$pid" 2>/dev/null; then exit 1; fi
relaunch() { /usr/bin/open -n "$target" --args desktop --tray; }
# Retain the original and relaunch it on any failure, including an invalid copy.
restore() {
  if [[ -d "$stage/Original.app" ]]; then
    if [[ -d "$target" ]]; then /bin/mv "$target" "$stage/Rejected.app" || return; fi
    /bin/mv "$stage/Original.app" "$target" || return
  fi
  relaunch
}
trap restore EXIT
/usr/bin/codesign --verify --strict --deep "$candidate"
actual=$(/usr/bin/codesign -dv --verbose=4 "$candidate" 2>&1 | /usr/bin/sed -n 's/^CDHash=//p')
[[ "$actual" == "$expected" ]]
/bin/mv "$target" "$stage/Original.app"
/bin/mv "$candidate" "$target"
relaunch
trap - EXIT
/bin/rm -rf -- "$stage/Original.app"
/bin/rm -f -- "$stage/rollback.sh"
/bin/rmdir "$stage"
