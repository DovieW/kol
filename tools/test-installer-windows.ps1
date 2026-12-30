# Exercise the Inno installer only in a disposable GitHub-hosted VM.
$ErrorActionPreference = "Stop"
$PSNativeCommandUseErrorActionPreference = $true
if ($env:RUNNER_ENVIRONMENT -ne "github-hosted" -or !$env:RUNNER_TEMP) {
  throw "This check requires a fresh GitHub-hosted runner."
}
$version = (Get-Content "package.json" -Raw | ConvertFrom-Json).version
$installer = (Resolve-Path "dist\kol-$version-windows-x64.exe").Path
$dir = Join-Path $env:RUNNER_TEMP ("Kol Install " + [guid]::NewGuid().ToString("N"))
$machine = Join-Path $env:ProgramFiles 'Kol'
$registration = 'HKLM:\Software\Kol'
if ((Test-Path $machine) -or (Test-Path $registration)) { throw 'Expected a clean runner.' }
$options = "/CURRENTUSER /SP- /VERYSILENT /SUPPRESSMSGBOXES /NORESTART"
$p = Start-Process -FilePath $installer -ArgumentList ($options + ' /DIR="' + $dir + '"') -Wait -PassThru
if ($p.ExitCode -ne 0) { throw "Kol installer exited with $($p.ExitCode)" }
$uninstaller = Join-Path $dir "unins000.exe"
if (!(Test-Path $uninstaller)) { throw "No uninstaller in the selected folder" }
try {
  foreach ($file in "vcruntime140.dll", "msvcp140.dll", "notices\LICENSE-Lucide.txt", "kol-desktop.exe") {
    if (!(Test-Path (Join-Path $dir $file))) { throw "Missing installed file $file" }
  }
  if ((& "$dir\kol.exe" --version) -ne "kol $version") { throw "Installed Kol version mismatch" }
  if (Test-Path "$dir\managed-update.ps1") { throw "Managed updater in user install" }
  if (Test-Path "$dir\transcribe.exe") { throw "Unexpected bundled workbench" }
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
  $legacy = @("Qt6LabsQmlModels.dll", "D3Dcompiler_47.dll", "qmltooling\qmldbg_debugger.dll",
              "generic\qtuiotouchplugin.dll", "icuuc.dll", "vc_redist.x64.exe", "sqldrivers\qsqlodbc.dll", "transcribe.exe",
              "avcodec-61.dll", "avformat-61.dll", "avutil-59.dll", "swresample-5.dll", "swscale-8.dll")
  foreach ($file in $legacy) {
    if (Test-Path "$dir\$file") { throw "Unexpected legacy file $file in fresh install" }
    $null = New-Item -ItemType Directory -Force -Path (Split-Path -Parent "$dir\$file")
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

# Exercise the unattended IT path on this disposable host. No user setup,
# wallet interaction or process launch is necessary for this scope.
if (Test-Path $machine) { throw 'User install left a Program Files directory.' }
if (Test-Path $registration) { throw 'User install left an HKLM registration.' }
$allUsers = '/ALLUSERS /SP- /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /NOCLOSEAPPLICATIONS'
$service = 'https://fixture.invalid'
try {
  foreach ($arguments in @("$allUsers /CONFIGURL=$service /TASKS=browserhost", $allUsers)) {
    $p = Start-Process -FilePath $installer -ArgumentList $arguments -Wait -PassThru
    $hostKey = Get-Item -LiteralPath 'HKLM:\Software\Google\Chrome\NativeMessagingHosts\app.kol.rules'
    if ($hostKey.GetValue('') -ne "$machine\app.kol.rules.json" -or !(Test-Path "$machine\app.kol.rules.json")) {
      throw 'Missing optional Chrome registration after upgrade.'
    }
    if (!(Test-Path "$machine\managed-update.ps1")) { throw 'Missing managed updater.' }
    $reg = Get-ItemProperty -LiteralPath $registration
    if ($p.ExitCode -ne 0 -or $reg.InstallDir -ne $machine -or $reg.ConfigUrl -ne $service) {
      throw 'Machine enrollment did not survive installation and upgrade.'
    }
    if ((& "$machine\kol.exe" --version) -ne "kol $version" -or
        (Get-Item "$machine\unins000.exe").Length -lt 1) { throw 'Invalid machine package.' }
    if (Get-Process -Name kol-desktop -ErrorAction SilentlyContinue) { throw 'Silent setup launched Kol.' }
  }
} finally {
  if (Test-Path "$machine\unins000.exe") {
    $p = Start-Process -FilePath "$machine\unins000.exe" -ArgumentList '/VERYSILENT /NORESTART' -Wait -PassThru
    if ($p.ExitCode -ne 0 -or (Test-Path "$machine\kol.exe") -or
        (Get-ItemProperty $registration -ErrorAction SilentlyContinue).ConfigUrl) { throw 'Machine uninstall failed.' }
  }
}
