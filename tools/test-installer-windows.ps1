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
  node tools/window-smoke.mjs "$dir\kol-window.exe"
} finally {
  $p = Start-Process -FilePath $uninstaller -ArgumentList $options -Wait -PassThru
  if ($p.ExitCode -ne 0 -or (Test-Path "$dir\kol.exe")) { throw "Uninstall failed" }
}
