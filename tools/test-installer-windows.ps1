# Exercise the Inno installer only in a disposable GitHub-hosted VM.
$ErrorActionPreference = "Stop"
$PSNativeCommandUseErrorActionPreference = $true
if ($env:RUNNER_ENVIRONMENT -ne "github-hosted" -or !$env:RUNNER_TEMP) {
  throw "This check requires a fresh GitHub-hosted runner."
}
$version = (Get-Content "package.json" -Raw | ConvertFrom-Json).version
$installer = (Resolve-Path "dist\kol-$version-windows-x64.exe").Path
$dir = Join-Path $env:RUNNER_TEMP ("Kol Install " + [guid]::NewGuid().ToString("N"))
$options = "/SP- /VERYSILENT /SUPPRESSMSGBOXES /NORESTART"
$p = Start-Process -FilePath $installer -ArgumentList ($options + ' /DIR="' + $dir + '"') -Wait -PassThru
if ($p.ExitCode -ne 0) { throw "Kol installer exited with $($p.ExitCode)" }
$uninstaller = Join-Path $dir "unins000.exe"
if (!(Test-Path $uninstaller)) { throw "No uninstaller in the selected folder" }
try {
  foreach ($file in "vcruntime140.dll", "msvcp140.dll", "notices\LICENSE-Lucide.txt", "kol-desktop.exe") {
    if (!(Test-Path (Join-Path $dir $file))) { throw "Missing installed file $file" }
  }
  if ((& "$dir\kol.exe" --version) -ne "kol $version") { throw "Installed Kol version mismatch" }
  if ((& "$dir\kol.exe" workbench version) -ne "transcribe $version") { throw "Installed workbench version mismatch" }
  $env:KOL_TEST_WINDOW = "package"
  node tools/window-smoke.mjs "$dir\kol-window.exe" "build\window_paint_test.exe"
  # Also exercise the preloaded library when a launcher overrides the DPI manifest.
  $env:KOL_TEST_PREPARE = "1"
  $env:__COMPAT_LAYER = "GDIDPISCALING DPIUNAWARE"
  try {
    node tools/window-smoke.mjs "$dir\kol-window.exe" "build\window_paint_test.exe"
  } finally {
    Remove-Item Env:KOL_TEST_PREPARE, Env:__COMPAT_LAYER
  }
  node tools/import-smoke.mjs "$dir\kol.exe"
  node tools/tray-smoke.mjs "$dir\kol-desktop.exe" "$dir\kol.exe"
  $legacy = @("icuuc.dll", "vc_redist.x64.exe", "sqldrivers\qsqlodbc.dll")
  foreach ($file in $legacy) {
    if (Test-Path "$dir\$file") { throw "Unexpected legacy file $file in fresh install" }
    Set-Content -LiteralPath "$dir\$file" -Value "Previous installation"
  }
  $p = Start-Process -FilePath $installer -ArgumentList ($options + ' /DIR="' + $dir + '"') -Wait -PassThru
  if ($p.ExitCode -ne 0) { throw "Upgrade exited with $($p.ExitCode)" }
  foreach ($file in $legacy) {
    if (Test-Path "$dir\$file") { throw "Upgrade left behind $file" }
  }
  if ((& "$dir\kol.exe" --version) -ne "kol $version") { throw "Upgraded Kol version mismatch" }
} finally {
  $p = Start-Process -FilePath $uninstaller -ArgumentList $options -Wait -PassThru
  if ($p.ExitCode -ne 0 -or (Test-Path "$dir\kol.exe")) { throw "Uninstall failed" }
}
