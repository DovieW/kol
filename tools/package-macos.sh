#!/bin/bash
# Production signing and notarization are intentionally separate.
set -euo pipefail
build=${1:-build}
version=$(node -p 'require("./package.json").version')
arch=$(uname -m)
node tools/sign-macos.mjs --test "$build/sparkle/bin/sign_update"
bash tools/test-rollback-macos.sh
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
ditto "$build/sparkle/Sparkle.framework" "$app/Contents/Frameworks/Sparkle.framework"
cp "$build/sparkle/LICENSE" "$app/Contents/Resources/notices/Sparkle.txt"
cp packaging/macos/rollback.sh "$app/Contents/Resources/"
test "$(plutil -extract SUPublicEDKey raw -o - "$app/Contents/Info.plist")" = "$(cat packaging/macos/sparkle-public.key)"
test -x "$app/Contents/Frameworks/Sparkle.framework/Versions/Current/Autoupdate"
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
# Use the same Apple Development identity on successive local previews.
# A missing or invalid requested identity must fail the build, never fall back.
identity=${KOL_MACOS_SIGN_IDENTITY:--}
if [[ "$identity" != - ]]; then
  find "$app/Contents" -type f -name '*.dylib' -print0 > "$stage/sign-list"
  find "$app/Contents" -depth -type d -name '*.framework' -print0 >> "$stage/sign-list"
  while IFS= read -r -d '' component; do
    codesign --force --sign "$identity" "$component"
  done < "$stage/sign-list"
  rm "$stage/sign-list"
fi
for program in kol-window kol-cli transcribe; do
  codesign --force --sign "$identity" "$bin/$program"
done
if [[ "$identity" == - ]]; then
  codesign --force --deep --sign - "$app"
else
  codesign --force --sign "$identity" "$app"
  codesign -dv "$app" 2>&1 | grep '^Authority=Apple Development:' >/dev/null || {
    echo "Expected an Apple Development signing identity." >&2
    exit 1
  }
fi
codesign --verify --deep --strict "$app"
test "$("$bin/kol-cli" --version)" = "kol $version"
test "$("$bin/kol-cli" workbench version)" = "transcribe $version"
KOL_TEST_WINDOW=package node tools/window-smoke.mjs "$bin/kol-window"
ln -s /Applications "$stage/Applications"
image="$dist/kol-$version-macos-$arch.dmg"
# Spotlight can briefly hold the staged app open after the launch test.
for attempt in 1 2 3; do
  if hdiutil create -ov -volname Kol -srcfolder "$stage" -format UDZO "$image"; then break; fi
  if [[ $attempt == 3 ]]; then exit 1; fi
  sleep "$((attempt * 3))"
done
hdiutil verify "$image"
if [[ ${RUNNER_ENVIRONMENT:-} = github-hosted ]]; then
  node tools/sign-macos.mjs --test-updater "$app"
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
