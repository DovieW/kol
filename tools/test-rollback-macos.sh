#!/bin/bash
# Exercise the same helper as the installed app with signed disposable bundles.
# Replace only the final LaunchServices call so a test never starts a GUI app.
set -euo pipefail
test "$(uname -s)" = Darwin
folder=$(mktemp -d)
trap 'rm -rf -- "$folder"' EXIT
target="$folder/Current Kol.app"
stage="$folder/restore"
sign_bundle() {
    local app="$1"
    mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
    printf '%s\n' 'int main(void) { return 0; }' | /usr/bin/clang -x c - -o "$app/Contents/MacOS/Kol"
    printf '%s\n' "$2" > "$app/Contents/Resources/version"
    cat > "$app/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>app.kol.rollback-test</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleExecutable</key><string>Kol</string>
<key>CFBundleVersion</key><string>$2</string>
</dict></plist>
PLIST
    /usr/bin/codesign --sign - "$app"
}
sign_bundle "$target" 2
sign_bundle "$stage/Kol.app" 1
seal=$(/usr/bin/codesign -dv --verbose=4 "$stage/Kol.app" 2>&1 | sed -n 's/^CDHash=//p')
[[ $seal =~ ^[0-9a-fA-F]{40}$ ]] || exit 1
sed 's|^relaunch().*|relaunch() { cat "$target/Contents/Resources/version" > "$target.launched"; }|' \
    packaging/macos/rollback.sh > "$stage/rollback.sh"
grep -q 'target.launched' "$stage/rollback.sh"
/bin/bash -c 'exit 0' &
exited=$!
wait "$exited"
if /bin/bash "$stage/rollback.sh" "$target" "$exited" 0000000000000000000000000000000000000000; then
    echo 'Accepted wrong Mac restore point' >&2
    exit 1
fi
test "$(cat "$target.launched")" = 2
test "$(cat "$target/Contents/Resources/version")" = 2
test -d "$stage/Kol.app"
echo 'changed' > "$stage/Kol.app/Contents/Resources/version"
if /bin/bash "$stage/rollback.sh" "$target" "$exited" "$seal" 2>/dev/null; then
    echo 'Accepted altered bundle' >&2
    exit 1
fi
test "$(cat "$target.launched")" = 2
test "$(cat "$target/Contents/Resources/version")" = 2
test -d "$stage/Kol.app"
echo '1' > "$stage/Kol.app/Contents/Resources/version"
/bin/bash "$stage/rollback.sh" "$target" "$exited" "$seal"
test "$(cat "$target.launched")" = 1
test ! -e "$stage"
/usr/bin/codesign --verify --strict --deep "$target"
echo 'Mac rollback verified the selected build, refused an altered copy and relaunched the prior version.'
