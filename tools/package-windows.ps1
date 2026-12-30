# Run from the checkout root after a Release build with the Ninja generator.
param([string]$BuildDir = "build")
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$pin = $env:KOL_WINDOWS_CERT_SHA1
$tsa = $env:KOL_WINDOWS_TIMESTAMP_URL
$signOptions = @()
if ($pin -or $env:KOL_PRODUCTION -eq '1') {
  if ($pin -notmatch '\A[0-9a-fA-F]{40}\z' -or $tsa -notmatch '\Ahttps://[a-zA-Z0-9./:_-]+\z') {
    throw 'Provide the Windows signing certificate thumbprint and an HTTPS timestamp service.'
  }
  node tools/dependency-policy.mjs Windows
  if ($LASTEXITCODE -ne 0) { throw 'Dependency checks failed.' }
  $certificate = Get-Item -LiteralPath "Cert:\CurrentUser\My\$pin"
  if (!$certificate.HasPrivateKey) { throw 'The selected code-signing key is unavailable.' }
  $signTool = (Get-Command signtool.exe -CommandType Application).Source
  $signOptions = @('/DKolSign=1', ('/Skol=$q' + $signTool + '$q sign /sha1 ' + $pin +
      ' /fd SHA256 /tr ' + $tsa + ' /td SHA256 $f'))
}
function Assert-KolSignature([string]$File) {
  $result = Get-AuthenticodeSignature -LiteralPath $File
  if ($result.Status -ne 'Valid' -or !$result.TimeStamperCertificate -or $result.SignerCertificate.Thumbprint -ne $pin) {
    throw "Missing or unexpected signature on $File"
  }
}
$build = (Resolve-Path $BuildDir).Path
$dist = (New-Item -Force -ItemType Directory -Path "dist").FullName
$version = (Get-Content "package.json" -Raw | ConvertFrom-Json).version
$stage = New-Item -ItemType Directory -Path (Join-Path $dist ("Kol-" + [guid]::NewGuid().ToString("N")))
try {
  foreach ($exe in "kol", "kol-desktop", "kol-window") {
    Copy-Item "$build\$exe.exe" $stage
  }
  Copy-Item "LICENSE","install.ps1","tools\managed-update.ps1" $stage
  node tools/notices.mjs "$stage\notices"
  $qt = (Get-Command windeployqt).Source
  & $qt --release --no-compiler-runtime --no-translations --skip-plugin-types "qmltooling,generic" --qmldir native/window --dir $stage.FullName "$stage\kol-window.exe" "$stage\kol-desktop.exe" "$stage\kol.exe"
  $expectedQt = (Get-Content 'packaging/dependencies.json' -Raw | ConvertFrom-Json).native.Qt.version
  if ([version](Get-Item "$stage\Qt6Core.dll").VersionInfo.ProductVersion -ne [version]"$expectedQt.0") {
    throw "Package with the reviewed Qt $expectedQt SDK."
  }
  # Qt can copy the SDK shader compiler. Use the supported Windows
  # system copy, consistent with the installer cleanup on upgrades.
  $compiler = Join-Path $stage 'D3Dcompiler_47.dll'
  if (Test-Path -LiteralPath $compiler) { Remove-Item -LiteralPath $compiler }
  # Do not deploy optional database clients. Kol only opens SQLite.
  Get-ChildItem "$stage\sqldrivers" -File -Filter "qsql*.dll" |
    Where-Object Name -ne "qsqlite.dll" | Remove-Item -Force
  # An unexecuted vc_redist installer does not satisfy the runtime imports.
  # Both scopes must work on a clean machine.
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
                    "Qt6Multimedia.dll", "Qt6Quick.dll", "avutil-61.dll", "avformat-63.dll", "avcodec-63.dll",
                    "swscale-10.dll", "swresample-7.dll", "vcruntime140.dll", "vcruntime140_1.dll",
                    "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll") {
    if (!(Test-Path "$stage\$file")) { throw "Missing library $file" }
  }
  if ((& "$stage\kol.exe" --version) -ne "kol $version") { throw "Kol version mismatch" }
  if (Test-Path "$stage\transcribe.exe") { throw "Unexpected optional workbench in the desktop installer" }
  $oldTestMode = $env:KOL_TEST_WINDOW
  $env:KOL_TEST_WINDOW = "package"
  try {
    node tools/window-smoke.mjs "$stage\kol-window.exe"
  } finally { $env:KOL_TEST_WINDOW = $oldTestMode }
  if ($pin) {
    $scriptPath = Join-Path $stage.FullName 'install.ps1'
    $source = [IO.File]::ReadAllText($scriptPath)
    $marker = "`$releasePublisher = ''"
    if (!$source.Contains($marker)) { throw 'Missing bootstrap publisher pin marker.' }
    [IO.File]::WriteAllText($scriptPath, $source.Replace($marker, "`$releasePublisher = '$pin'"),
        [Text.UTF8Encoding]::new($true))
    # SignTool supports the PowerShell SIP and RFC 3161 HTTPS timestamps.
    # Set-AuthenticodeSignature can leave the signature without a timestamp.
    foreach ($name in 'kol.exe','kol-desktop.exe','kol-window.exe','install.ps1','managed-update.ps1') {
      & $signTool sign /sha1 $pin /fd SHA256 /tr $tsa /td SHA256 "$stage\$name"
      Assert-KolSignature "$stage\$name"
    }
    Copy-Item "$stage\install.ps1" "$dist\install.ps1" -Force
  }
  Copy-Item "packaging\windows\app.kol.rules.json" $stage
  node tools/inventory.mjs windows-x64 "$dist\kol-$version-windows-x64.cdx.json" $stage.FullName
  & ISCC.exe @signOptions "/DKolVersion=$version" "/DKolIcon=$build\icons\kol.ico" "/DKolStage=$stage" "/DKolOutput=$dist" "packaging\windows\kol.iss"
  if ($pin) { Assert-KolSignature "$dist\kol-$version-windows-x64.exe" }
  if (!(Test-Path "$dist\kol-$version-windows-x64.exe")) { throw "Installer not produced" }
} finally {
  # Only this invocation's freshly created staging directory.
  Remove-Item -LiteralPath $stage.FullName -Force -Recurse
}
