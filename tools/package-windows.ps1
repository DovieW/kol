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
  Copy-Item "LICENSE","install.ps1" $stage
  node tools/notices.mjs "$stage\notices"
  $qt = (Get-Command windeployqt).Source
  & $qt --release --no-compiler-runtime --no-translations --qmldir native/window --dir $stage.FullName "$stage\kol-window.exe" "$stage\kol-desktop.exe" "$stage\kol.exe"
  # Do not deploy optional database clients. Kol only opens SQLite.
  Get-ChildItem "$stage\sqldrivers" -File -Filter "qsql*.dll" |
    Where-Object Name -ne "qsqlite.dll" | Remove-Item -Force
  # An unexecuted vc_redist installer does not satisfy the runtime imports.
  # Keep this per-user package self-contained, including on a clean machine.
  if (!$env:VCToolsRedistDir) { throw "Use the x64 Visual Studio developer shell to package Kol." }
  $crt = Get-ChildItem (Join-Path $env:VCToolsRedistDir "x64") -Directory -Filter "Microsoft.VC*.CRT" |
    Sort-Object Name -Descending | Select-Object -First 1
  if (!$crt) { throw "Install the x64 Visual C++ redistributable files for this toolset." }
  Get-ChildItem $crt.FullName -File -Filter "*.dll" | Copy-Item -Destination $stage
  # Some Qt versions copy the build OS's ICU forwarder from System32.
  # Leave that component to the destination OS.
  $icu = Join-Path $stage "icuuc.dll"
  $osIcu = Join-Path $env:SystemRoot "System32\icuuc.dll"
  if ((Test-Path $icu) -and (Test-Path $osIcu) -and ((Get-FileHash $icu).Hash -eq (Get-FileHash $osIcu).Hash)) {
    Remove-Item -LiteralPath $icu
  }
  foreach ($file in "platforms\qwindows.dll", "sqldrivers\qsqlite.dll", "tls\qschannelbackend.dll",
                    "Qt6Multimedia.dll", "Qt6Quick.dll", "vcruntime140.dll", "vcruntime140_1.dll",
                    "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll") {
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
