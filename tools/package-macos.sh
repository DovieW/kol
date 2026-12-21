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
macdeployqt "$app" -qmldir="$(pwd)/native/window" -executable="$bin/kol-cli" -executable="$bin/kol-window" -no-strip
test -f "$app/Contents/PlugIns/sqldrivers/libqsqlite.dylib"
test -f "$app/Contents/PlugIns/platforms/libqcocoa.dylib"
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
if [[ ${RUNNER_ENVIRONMENT:-} = github-hosted ]]; then
  node tools/tray-smoke.mjs "$bin/Kol" "$bin/kol-cli"
fi
ln -s /Applications "$stage/Applications"
hdiutil create -ov -volname Kol -srcfolder "$stage" -format UDZO "$dist/kol-$version-macos-$arch.dmg"
hdiutil verify "$dist/kol-$version-macos-$arch.dmg"
