#!/bin/bash
# Production signing and notarization are intentionally separate.
set -euo pipefail
build=${1:-build}
version=$(node -p 'require("./package.json").version')
arch=$(uname -m)
dist="$(pwd)/dist"
stage=$(mktemp -d "$dist/kol-dmg.XXXXXXXX")
trap 'rm -r -- "$stage"' EXIT
app="$stage/Kol.app"
bin="$app/Contents/MacOS"
ditto "$build/Kol.app" "$app"
install -m 755 "$dist/transcribe" "$bin/transcribe"
cp LICENSE "$app/Contents/Resources/"
node tools/notices.mjs "$app/Contents/Resources/notices"
macdeployqt "$app" -qmldir="$(pwd)/native/window" -executable="$bin/kol-cli" -executable="$bin/kol-window" -no-strip -appstore-compliant
# Kol uses SQLite only. Other optional drivers link to third-party database
# clients on the build host that are not present on a clean Mac.
find "$app/Contents/PlugIns/sqldrivers" -name 'libqsql*.dylib' ! -name libqsqlite.dylib -delete
test -f "$app/Contents/PlugIns/sqldrivers/libqsqlite.dylib"
test -f "$app/Contents/PlugIns/platforms/libqcocoa.dylib"
# Detect dependencies on development libraries before sealing the bundle.
external=$(find "$app/Contents" -type f \( -name '*.dylib' -o -path '*/MacOS/*' -o \
  -path '*.framework/Versions/A/*' -perm -100 \) -print0 | xargs -0 otool -L | \
  awk '/^[[:space:]]+\// && $1 !~ /^\/(System\/|usr\/lib\/)/ { print $1 }' | sort -u)
if [[ -n "$external" ]]; then
  echo "Unbundled dependencies in Kol.app" >&2
  echo "$external" >&2
  exit 1
fi
plutil -lint "$app/Contents/Info.plist"
plutil -extract NSMicrophoneUsageDescription raw -o - "$app/Contents/Info.plist" >/dev/null
# The Darwin permissions plugin is static. A valid usage string alone
# doesn't prove that the packaged app can display the microphone prompt.
for symbol in QDarwinMicrophonePermissionHandler 'requestAccessForMediaType:completionHandler:'; do
  if ! LC_ALL=C strings "$bin/Kol" | grep -F "$symbol" >/dev/null; then
    echo "The packaged Kol executable is missing the microphone permission handler ($symbol)." >&2
    exit 1
  fi
done
# Sign the copied inner executables first, then seal the development bundle.
for program in kol-window kol-cli transcribe; do
  codesign --force --sign - "$bin/$program"
done
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
test "$("$bin/kol-cli" --version)" = "kol $version"
test "$("$bin/kol-cli" workbench version)" = "transcribe $version"
KOL_TEST_WINDOW=package node tools/window-smoke.mjs "$bin/kol-window"
ln -s /Applications "$stage/Applications"
image="$dist/kol-$version-macos-$arch.dmg"
hdiutil create -ov -volname Kol -srcfolder "$stage" -format UDZO "$image"
hdiutil verify "$image"
if [[ ${RUNNER_ENVIRONMENT:-} = github-hosted ]]; then
  # Launch from the actual read-only image, including a space in the path.
  mount=$(mktemp -d "$dist/Kol Mount.XXXXXXXX")
  hdiutil attach -readonly -nobrowse -mountpoint "$mount" "$image"
  (
    trap 'hdiutil detach "$mount"' EXIT
    codesign --verify --deep --strict "$mount/Kol.app"
    bin="$mount/Kol.app/Contents/MacOS"
    node tools/import-smoke.mjs "$bin/kol-cli"
    node tools/tray-smoke.mjs "$bin/Kol" "$bin/kol-cli"
  )
  if [[ -d "$mount" ]]; then rmdir "$mount"; fi
fi
