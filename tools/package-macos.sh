#!/bin/bash
# Local previews may be ad hoc. Production requires Developer ID and notarization.
set -euo pipefail
build=${1:-build}
production=${KOL_PRODUCTION:-0}
identity=${KOL_MACOS_SIGN_IDENTITY:--}
if [[ "$production" == 1 ]]; then
  [[ "$identity" != - ]] || { echo 'Missing Developer ID Application identity.' >&2; exit 1; }
  : "${KOL_NOTARY_PROFILE:?Specify the notarytool Keychain profile}"
  node tools/dependency-policy.mjs macOS
fi
version=$(node -p 'require("./package.json").version')
arch=$(uname -m)
expected_qt=$(node -p 'require("./packaging/dependencies.json").native.Qt.version')
[[ "$(qtpaths --qt-version)" == "$expected_qt" ]] || { echo "Package with the reviewed Qt $expected_qt SDK." >&2; exit 1; }
node tools/sign-macos.mjs --test "$build/sparkle/bin/sign_update"
bash tools/test-rollback-macos.sh
dist="$(pwd)/dist"
mkdir -p "$dist"
stage=$(mktemp -d "$dist/kol-dmg.XXXXXXXX")
trap 'rm -r -- "$stage"' EXIT
app="$stage/Kol.app"
bin="$app/Contents/MacOS"
ditto "$build/Kol.app" "$app"
test ! -e "$bin/transcribe"
cp LICENSE "$app/Contents/Resources/"
node tools/notices.mjs "$app/Contents/Resources/notices"
macdeployqt "$app" -qmldir="$(pwd)/native/window" -executable="$bin/kol-cli" -executable="$bin/kol-window" -no-strip -appstore-compliant
ditto "$build/sparkle/Sparkle.framework" "$app/Contents/Frameworks/Sparkle.framework"
cp "$build/sparkle/LICENSE" "$app/Contents/Resources/notices/Sparkle.txt"
cp packaging/macos/rollback.sh "$app/Contents/Resources/"
test "$(plutil -extract SUPublicEDKey raw -o - "$app/Contents/Info.plist")" = "$(cat packaging/macos/sparkle-public.key)"
test -x "$app/Contents/Frameworks/Sparkle.framework/Versions/Current/Autoupdate"
# Debugging plugins and network touch input are development-only.
find "$app/Contents/PlugIns" -type f \( -name 'libqmldbg_*.dylib' -o -name 'libqtuiotouchplugin.dylib' \) -delete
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
sign_component() {
  if [[ "$production" == 1 ]]; then
    codesign --force --options runtime --timestamp --sign "$identity" "$@"
  else
    codesign --force --sign "$identity" "$@"
  fi
}
if [[ "$identity" != - ]]; then
  # Sign leaf code before its enclosing bundle. Keep the microphone
  # entitlement on the capture process only.
  find "$app/Contents" -type f -name '*.dylib' -print0 > "$stage/sign-list"
  if [[ "$production" == 1 ]]; then
    find "$app/Contents" -type f -name Autoupdate -print0 >> "$stage/sign-list"
    find "$app/Contents" -depth -type d \( -name '*.xpc' -o -name '*.app' \) -print0 >> "$stage/sign-list"
  fi
  find "$app/Contents" -depth -type d -name '*.framework' -print0 >> "$stage/sign-list"
  while IFS= read -r -d '' component; do
    sign_component "$component"
  done < "$stage/sign-list"
  rm "$stage/sign-list"
fi
for program in kol-window kol-cli; do
  sign_component "$bin/$program"
done
if [[ "$identity" == - ]]; then
  codesign --force --deep --sign - "$app"
elif [[ "$production" == 1 ]]; then
  sign_component --entitlements packaging/macos/Kol.entitlements "$app"
  codesign -dv "$app" 2>&1 | grep '^Authority=Developer ID Application:' >/dev/null || {
    echo "Expected a Developer ID Application identity." >&2
    exit 1
  }
else
  sign_component "$app"
  codesign -dv "$app" 2>&1 | grep '^Authority=Apple Development:' >/dev/null || {
    echo "Expected an Apple Development signing identity." >&2
    exit 1
  }
fi
codesign --verify --deep --strict "$app"
test "$("$bin/kol-cli" --version)" = "kol $version"
KOL_TEST_WINDOW=package node tools/window-smoke.mjs "$bin/kol-window"
if [[ "$arch" == arm64 ]]; then
  node tools/inventory.mjs macos-arm64 "$dist/kol-$version-macos-arm64.cdx.json" "$app"
fi
ln -s /Applications "$stage/Applications"
image="$dist/kol-$version-macos-$arch.dmg"
# Spotlight can briefly hold the staged app open after the launch test.
for attempt in 1 2 3; do
  if hdiutil create -ov -volname Kol -srcfolder "$stage" -format UDZO "$image"; then break; fi
  if [[ $attempt == 3 ]]; then exit 1; fi
  sleep "$((attempt * 3))"
done
if [[ "$production" == 1 ]]; then
  notarize() {
    xcrun notarytool submit "$1" --keychain-profile "$KOL_NOTARY_PROFILE" --wait
    xcrun stapler staple "$1"
    xcrun stapler validate "$1"
  }
  codesign --force --timestamp --sign "$identity" "$image"
  notarize "$image"
  spctl --assess --type open --context context:primary-signature "$image"
  if [[ -n "${KOL_MACOS_INSTALLER_IDENTITY:-}" ]]; then
    package="$dist/kol-$version-macos-$arch.pkg"
    productbuild --component "$app" /Applications --sign "$KOL_MACOS_INSTALLER_IDENTITY" --timestamp "$package"
    notarize "$package"
    spctl --assess --type install "$package"
  fi
fi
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
