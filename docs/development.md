# Build and verify Kol

Use a separate profile for development. Don't reuse a production library
for migrations, measurements or simulated input. Keep system keyboard and
clipboard tests in a disposable graphical session, never on a live desktop.

## Local builds

Use Node 24 with npm, CMake ≥3.22, Ninja, C++20 and Qt ≥6.5 (Core, Gui,
Widgets, Network, WebSockets, Sql/SQLite, Multimedia, Concurrent, Quick, QML, Quick
Controls, Test and Svg, including the SVG image plugin). The desktop uses native code and Qt. CMake fetches pinned Opus and
Ogg sources and checks the hashes in [the register](../packaging/dependencies.json).
The optional workbench has its own Bun and TypeScript build. Desktop packaging
checks for accidental inclusion of the workbench or a development runtime.

Linux: install Qt DBus, Qt WebSockets development files (`qt6-websockets-dev` on Ubuntu), the runtime QML modules, X11/XTest, XComposite for
active-window screenshots, AT-SPI and GLib.
For Plasma Wayland include KWayland, LayerShellQt, KF6StatusNotifierItem
(6.14+) and KF6WindowSystem when configuring. Kol uses the KDE notifier to
pass activation from the tray to the separate window process. Other platforms
and builds without the KDE libraries use the Qt system tray. The
[Linux CI step](../.github/workflows/platform.yml) lists the Ubuntu 26.04 packages,
including test-only Xvfb, xauth, PulseAudio, X11 tools and FFmpeg. Use a
clean test VM for platform package provisioning; a real desktop may use
PipeWire's Pulse compatibility instead of the PulseAudio daemon.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
./build/kol --version
./build/kol desktop
```

To test the separate terminal workbench and SDK on Linux, run the following
after the desktop build. Desktop dictation and meetings do not need these steps.

```sh
node tools/dependency-policy.mjs npm
npm audit --package-lock-only --ignore-scripts --audit-level=high
npm ci --ignore-scripts
npm run check
npm --prefix sdk run build
npm --prefix sdk test
npm test
npm run build
cmake --build build --target workbench_test --parallel 3
./build/workbench_test
```

The real file-engine test depends on `stage-terminal` (copy the compiled
`dist/transcribe` beside the native binaries). Rerun that target after a
terminal rebuild. To iterate on native code or QML with a prebuilt engine,
just run `cmake --build build --target kol kol-window --parallel 3`.
For ccache add `-DCMAKE_CXX_COMPILER_LAUNCHER=ccache` on configure.
Add new QML files to `native/window/window.qrc` and the local module.
Use a separate Debug build with `-DKOL_SANITIZE=ON` (Clang/GCC) for ASan
and UBSan or `-DKOL_COVERAGE=ON` for gcov instrumentation.

For an interactive Plasma Wayland check, run
`/usr/bin/python3 tools/plasma-tray-smoke.py build/kol` with python3-dbus.
It starts a temporary tray instance without configured shortcuts or provider access,
checks the exported context menu and primary activation, and quits that instance.

## Offline Linux checks

Run in a temporary user session with no provider keys, wallet or live
shortcuts. The smoke tests create private data and virtual audio. Node 24
is needed for the SQLite assertion in the integration run.

```sh
KOL_IMPORT_SAMPLES=1000 node tools/import-smoke.mjs build/kol
KOL_TEST_MEETING_AUDIO=1 dbus-run-session -- build/meeting_test virtualAudio
QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software qmltestrunner -style Basic -input native/tests -import native/window
KOL_TEST_WINDOW=xvfb xvfb-run -a -s "-screen 0 1280x880x24" dbus-run-session -- node tools/window-smoke.mjs build/kol-window
KOL_INTEGRATION=1 xvfb-run -a dbus-run-session -- env KOL_ISOLATED_X11=1 node tools/linux-smoke.mjs build/kol
KOL_TEST_QUEUE_EDITOR=build/x11_test KOL_INTEGRATION=1 xvfb-run -a dbus-run-session -- env KOL_ISOLATED_X11=1 node tools/linux-smoke.mjs build/kol
KOL_SAMPLES=2 KOL_TEST_CAPTURE=1 KOL_PERF_SECONDS=6 xvfb-run -a dbus-run-session -- env KOL_ISOLATED_X11=1 node tools/linux-smoke.mjs build/kol
KOL_SAMPLES=30 KOL_IDLE_SECONDS=300 xvfb-run -a dbus-run-session -- env KOL_ISOLATED_X11=1 node tools/linux-smoke.mjs build/kol
```

The editor test needs pactl and xdotool. It exercises out-of-order provider
responses, retries, ordered paste, microphone removal, cropped images, app
overrides, switching editors before auto-enter and recovery when Kol has
focus. It also checks Escape and graceful shutdown on an isolated display.
For Plasma, stage an install
in an empty directory outside your PATH and run
`node tools/kwin-smoke.mjs /absolute/path/to/staged/prefix`. This requires
kwin_wayland, kdialog, software OpenGL, dbus-daemon and pulseaudio. It uses
a private session bus, virtual compositor and synthetic test client to verify
display and active-window images reach the local fixture. With KWayland,
build the optional `kwin_picker_test` target and pass
`build/kwin_picker_test` as a second argument to also verify the exact crop,
Escape and the overlay's skip action. With `kscreen-doctor` and `qdbus6` installed,
set `KOL_TEST_MULTI=1` to stop a recording on a second virtual monitor at
125% scaling and verify the crop in native pixels. Only the temporary test client receives
virtual input permission. Never substitute an existing desktop session.
KWin matches the launcher's absolute Exec path
to the actual caller; these KDE interface keys are not semicolon lists.
Use DESTDIR for package staging, not the package's final install prefix.

The benchmark reports the resident process's proportional set size (MiB),
first buffer latency and CPU ticks over the idle interval. These measurements
exclude the window, file engine, compositor and audio server. Synthetic
first-buffer timings are **not** real microphone wake-up times or provider
latency. Integration also checks the process map for accidental video/QML
loading, window attach/reopen, a real library draft, F3 and hold-to-cancel.
The test-only `KOL_WINDOW_SHOTS` directory requires ImageMagick's `import`.
Never capture personal data as test fixtures.

### Performance checks

Use `KOL_TEST_CAPTURE=1` to compare Studio, Quick transcribe and the warm
and released mic in one run with a synthetic tone.
Run another pass with `KOL_PREROLL=1` to exercise the warm
buffer. In the integration run, add `KOL_MEETING_SECONDS=2520` to sample a
minimized session every five seconds, including the resident, UI and
loopback helper. Check that the file keeps growing and the memory footprint
stays bounded. The test pauses, resumes and finishes the same meeting.

`KOL_IMPORT_SAMPLES=1000` generates 1,000 synthetic three-second recordings.
All three CI platforms run the 1,000-recording case with the packaged CLI.
The test measures preview, move, repeated preview and return, then verifies
the recordings and the original index. For a cross-volume test, set
`KOL_IMPORT_SOURCE_PARENT` to a writable directory on another filesystem
with sufficient free space. Keep all of these tests isolated from real
profiles.

Run `QT_QPA_PLATFORM=offscreen KOL_MEASURE_OVERLAY=1 build/overlay_test indicators staticLoading`
in an optimized build to compare all 31 styles during recording and loading.
For each pixel ratio (1× and 2×), it warms the raster cache for ten frames and
prints median and 95th percentile draw time in microseconds over the next 180
frames. These numbers exclude capture, audio analysis and the OS compositor.
The static loading probe counts update requests for one second each with
the recorded duration alone and with a spinner. The duration stays fixed
and should need no periodic refresh. Use an isolated display to compare
different compositor backends.
Each native CI job logs the same measurements under **Measure recording and
loading frames**. Compare like builds on the same runner type. A busy shared
runner can change times and there is no hard cutoff.

The native tests cover fractional audio blocks, a live WebSocket dropped
mid-utterance, multi-hour meeting metadata, 10,000 history rows, overlay
rendering at multiple scales and profiles sharing a large vocabulary.
Timings vary with the filesystem, Qt build, CPU, compositor and workload.
Collect both CPU time and elapsed time before comparing a change.

## Package and review

Package from the root after the native build. See
[production packaging](managed-deployment.md#production-packaging) and
the [dependency review process](cybersecurity-assessment.md#supply-chain-and-security-checks). Packaging downloads fixed,
hash-checked licensing texts (and, for AppImage, a pinned type-2 runtime).
The files below are unsigned development artifacts unless separately signed.
Pushing a matching version tag runs the native matrix, computes checksums
and assembles a draft release for review.

- Ubuntu 26.04 x86-64: `node tools/package-linux.mjs build`. Requires
  dpkg-dev, squashfs-tools, patchelf, curl, qtpaths6 and the system runtime
  packages. After extracting the AppImage, run
  `node tools/meetings-smoke.mjs build/squashfs-root/AppRun` to verify Chrome
  registration and the library handshake. Inspect the Debian control file and
  test both extracted layouts with
  the offline commands above. Include the DEB's `usr/share` in XDG_DATA_DIRS
  when testing desktop entry discovery. Verify actual installation in a
  throwaway KDE Wayland session before broad distribution. The AppImage
  needs compatible host GPU, display, audio and FFmpeg libraries.
- Windows x64: use an MSVC developer prompt with Ninja, Qt (including
  windeployqt), PowerShell 7 and Inno Setup on PATH, then
  `pwsh -File tools/package-windows.ps1`. The installer supports Program Files and per-user scope. The
  console binary is `kol.exe`. The Start menu launches `kol-desktop.exe`.
  On a fresh hosted runner `tools/test-installer-windows.ps1` installs Kol,
  checks that the synthetic library paints without a resize, opens the
  actual window from the tray, checks the CLI, upgrades and uninstalls.
  `tools/test-setup-windows.ps1` also runs the PowerShell 5.1 setup command
  with synthetic Kolboo data and a disposable Windows credential. It covers
  an initial install, a repeat run, checksum failure, key rotation, startup
  overrides and a recording Kolboo fixture with and without `-KeepKolboo`. Keep both installer
  tests off everyday Windows accounts. See the [Windows desktop checks](windows-verification.md)
  for the installed application, input, scaling and launch tests.
- macOS arm64: use Xcode 16 or later with the macOS 15 SDK or newer, Ninja, Qt and macdeployqt.
  Set `MACOSX_DEPLOYMENT_TARGET=14.4` for the native build,
  then `bash tools/package-macos.sh`. The disk image contains Kol.app.
  The console executable inside the bundle is `Contents/MacOS/kol-cli`.
  Ad hoc signatures are for development only. Packaging checks the microphone
  permission handler and linked libraries, then mounts the DMG read-only
  and smoke-tests the packaged tray, window and CLI.

Windows and macOS packages use Qt 6.12.1. The pinned
[aqtinstall revision](https://github.com/miurahr/aqtinstall/commit/4c759852b1108cc801d8e24979136b895b5155d4)
supports the 6.12 archive layout. Version 3.3.0 does not. CI uses
[a verified pip wheel](https://pypi.org/project/pip/26.3.1/) in a fresh Python
environment. The Qt installation step uses `PIP_UPLOADED_PRIOR_TO=P7D` for PyPI
packages. The Git revision is checked separately. Review the
[dependency register](../packaging/dependencies.json) and update Qt, bundled
FFmpeg versions, license texts, installer upgrade cleanup and CI pins together.

For recurring local Mac previews, set `KOL_MACOS_SIGN_IDENTITY` to the
fingerprint of an installed Apple Development identity before packaging.
Use the same team and bundle identifier across updates. The script signs
nested code first and rejects an invalid identity. Without an identity,
CI and local builds use ad hoc signatures, whose designated requirements
can change with each rebuild. Compare `codesign -dr - /Applications/Kol.app`
with the same command on the mounted preview before replacing the app.
Switching identities can require fresh approval for Accessibility and
Microphone. This development option does not notarize the app.

## Acceptance before release

See the [Kol 4 verification log](kol-4-verification.md) for the findings,
regression tests and measurements from this release.

Linux offline checks use a virtual input, isolated X11 session, synthetic
Wayland portal, synthetic library and mock providers. Don't infer real
microphone, KDE session, network or other platform acceptance from them.
The Windows and macOS jobs exercise their native packages with temporary
profiles. Manually verify device, permission and desktop integration on
the target systems before general distribution.

1. Verify installation, launch from the OS, tray-only restart, conflicting
   binding, grant denial/revocation and reassignment without restarting.
2. Use a real microphone and verify capture on first press, cancel, change
   device, disconnect, sleep/wake, a longer recording and interruption recovery.
3. With explicit permission and non-sensitive test content, verify both
   providers, auto and explicit language, mixed-direction text, raw and
   cleaned variants, grant revocation, and recovery after a lost response.
4. Verify insertion and Stop and Send between two disposable text fields.
   With focus protection off, switch fields and verify insertion at the current
   cursor. With protection on, switch apps and verify both shortcuts stop
   before inserting into the other app. Check clipboard restoration, high-DPI
   displays and keyboard-only setup.
5. Upgrade an isolated existing library, compare alternate file runs, export,
   edit and delete. Verify old originals, user credentials and unrelated
   shortcuts are untouched. Test reverting to the previous installation
   with its original data backup.
6. Test a meeting with headphones. Change the default output, mute each
   source, minimize, restore, take a screenshot, pause and resume. Check
   draft recovery on a disposable profile and verify that restarting
   never sends audio on its own.
