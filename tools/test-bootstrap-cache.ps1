# Offline regression tests with synthetic downloads and a private profile.
$ErrorActionPreference = 'Stop'
$source = Get-Content -LiteralPath (Join-Path $PSScriptRoot '../install.ps1') -Raw
$start = $source.IndexOf('function Write-KolProgress')
$end = $source.IndexOf('if ($env:OS -ne')
. ([scriptblock]::Create($source.Substring($start, $end - $start)))
$Json = $true
$oldLocal = $env:LOCALAPPDATA
$oldHome = $env:KOL_HOME
$root = Join-Path ([IO.Path]::GetTempPath()) ('Kol cache ' + [guid]::NewGuid())
$script:calls = 0
function Invoke-WebRequest($Uri,$OutFile,[switch]$UseBasicParsing,$TimeoutSec) {
    $script:calls++
    Copy-Item -LiteralPath $sample -Destination $OutFile
}
function Test-Download([string]$Version, [int]$Expected) {
    [IO.File]::WriteAllText($sample, $Version)
    $package = @{Version=[version]$Version; Location='https://example.invalid/fixture'; Hash=(Get-FileHash $sample).Hash}
    $file = Save-KolInstaller $package $root
    if ((Get-FileHash $file).Hash -ne $package.Hash -or $script:calls -ne $Expected) {
        throw "Unexpected installer contents or download count for $Version"
    }
    Remove-Item -LiteralPath $file
}
try {
    $env:LOCALAPPDATA = $root
    $env:KOL_HOME = Join-Path $root 'Kol'
    $cache = Join-Path $env:KOL_HOME 'InstallerCache'
    $null = [IO.Directory]::CreateDirectory($cache)
    $sample = Join-Path $root 'fixture'
    $other = Join-Path $cache 'other.exe'
    [IO.File]::WriteAllText($other,'untouched')
    Test-Download '1.0.0' 1
    Test-Download '1.0.0' 1
    $first = Join-Path $cache 'kol-1.0.0-windows-x64.exe'
    [IO.File]::WriteAllText($first,'corrupt')
    Test-Download '1.0.0' 2
    [IO.File]::SetLastWriteTimeUtc($first,[DateTime]::UtcNow.AddDays(-1))
    Test-Download '2.0.0' 3
    Test-Download '3.0.0' 4
    Test-Download '2.0.0' 4
    Test-Download '3.0.0' 4
    if ((Test-Path $first) -or !(Test-Path $other)) { throw 'Incorrect cache eviction' }
    $failed = $false
    try { Save-KolInstaller @{Version='4.0.0';Location='https://example.invalid/bad';Hash=('0'*64)} $root }
    catch { if ($_.Exception.Message -notmatch 'checksum') { throw }; $failed = $true }
    if (!$failed -or (Test-Path (Join-Path $cache 'kol-4.0.0-windows-x64.exe'))) { throw 'Bad download cached' }
    Write-Host 'Installer cache checks passed'
} finally {
    $env:LOCALAPPDATA = $oldLocal
    $env:KOL_HOME = $oldHome
    Remove-Item -LiteralPath $root -Recurse -Force
}
