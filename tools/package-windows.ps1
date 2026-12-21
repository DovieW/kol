# Run from the checkout root after a Release build with the Ninja generator.
param([string]$BuildDir = "build")
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$build = (Resolve-Path $BuildDir).Path
$dist = (Resolve-Path "dist").Path
$version = (Get-Content "package.json" -Raw | ConvertFrom-Json).version
$stage = New-Item -ItemType Directory -Path (Join-Path $dist ("Kol-" + [guid]::NewGuid().ToString("N")))
try {
  foreach ($exe in "kol", "kol-desktop", "kol-window") {
    Copy-Item "$build\$exe.exe" $stage
  }
  Copy-Item "$dist\transcribe.exe" $stage
  Copy-Item "LICENSE" $stage
  node tools/notices.mjs "$stage\notices"
  $qt = (Get-Command windeployqt).Source
  & $qt --release --no-translations --qmldir native/window --dir $stage.FullName "$stage\kol-window.exe" "$stage\kol-desktop.exe" "$stage\kol.exe"
  foreach ($file in "platforms\qwindows.dll", "sqldrivers\qsqlite.dll", "Qt6Multimedia.dll", "Qt6Quick.dll") {
    if (!(Test-Path "$stage\$file")) { throw "Missing library $file" }
  }
  if ((& "$stage\kol.exe" --version) -ne "kol $version") { throw "Kol version mismatch" }
  if ((& "$stage\kol.exe" workbench version) -ne "transcribe $version") { throw "Workbench version mismatch" }
  $oldTestMode = $env:KOL_TEST_WINDOW
  $env:KOL_TEST_WINDOW = "package"
  try {
    node tools/window-smoke.mjs "$stage\kol-window.exe"
  } finally { $env:KOL_TEST_WINDOW = $oldTestMode }
  & ISCC.exe "/DKolVersion=$version" "/DKolIcon=$build\icons\kol.ico" "/DKolStage=$stage" "/DKolOutput=$dist" "packaging\windows\kol.iss"
  if (!(Test-Path "$dist\kol-$version-windows-x64.exe")) { throw "Installer not produced" }
} finally {
  # Only this invocation's freshly created staging directory.
  Remove-Item -LiteralPath $stage.FullName -Force -Recurse
}
