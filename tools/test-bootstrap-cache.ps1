# Offline regression tests with synthetic downloads and a private profile.
$ErrorActionPreference = 'Stop'
$source = Get-Content -LiteralPath (Join-Path $PSScriptRoot '../install.ps1') -Raw
$start = $source.IndexOf('function Write-KolProgress')
$end = $source.IndexOf('if ($env:OS -ne')
. ([scriptblock]::Create($source.Substring($start, $end - $start)))
foreach ($case in @(
    @('Auto', $false, $false, $false, 'Machine'),
    @('Auto', $true,  $true,  $false, 'Machine'),
    @('Auto', $false, $true,  $false, 'User'),
    @('Machine', $false, $true, $false, 'Machine'),
    @('User', $true, $false, $false, 'User'),
    @('Auto', $true, $false, $true, 'User')
)) {
    if ((Resolve-KolScope $case[0] $case[1] $case[2] $case[3]) -ne $case[4]) { throw 'Incorrect install scope' }
}
# Exercise only the bootstrap's signature decision with synthetic certificates.
& {
    $InstallScope = 'Machine'
    $policyPin = $null
    $PublisherThumbprint = $null
    $signatureFixture = @{Status='Valid';SignerCertificate=@{Thumbprint='a' * 40};TimeStamperCertificate=@{}}
    function Get-ItemProperty { @{PublisherThumbprint=$policyPin} }
    function Get-AuthenticodeSignature { $signatureFixture }
    function Assert-KolRejected {
        try { Confirm-KolPublisher 'fixture' $null } catch { return }
        throw 'Unexpected trust in a machine installer.'
    }
    Assert-KolRejected
    $PublisherThumbprint = 'a' * 40
    Confirm-KolPublisher 'fixture' $null
    $policyPin = 'b' * 40
    Assert-KolRejected
    $policyPin = 'a' * 40
    $signatureFixture.TimeStamperCertificate = $null
    Assert-KolRejected
    $signatureFixture.TimeStamperCertificate = @{}
    $signatureFixture.Status = 'HashMismatch'
    Assert-KolRejected
    $policyPin = $PublisherThumbprint = $null
    $signatureFixture.Status = 'Valid'
    Confirm-KolPublisher 'fixture' @{Path='installed'}
    # The signed release bootstrap carries the public signer identifier.
    $staged = $source.Substring($start, $end - $start).Replace("`$releasePublisher = ''", "`$releasePublisher = '$('a' * 40)'")
    . ([scriptblock]::Create($staged))
    Confirm-KolPublisher 'fixture' $null
}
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
    $file = Join-Path $root 'release-url.txt'
    if ((Resolve-KolReleaseUrl '' $file $false) -ne 'https://github.com/DovieW/kol/releases') { throw 'Wrong default' }
    foreach ($bad in @('', 'http://mirror.invalid', 'https://user@mirror.invalid', 'https://mirror.invalid/?token=x', 'https://mirror.invalid/#x')) {
        try { Resolve-KolReleaseUrl $bad $file $true; throw 'Accepted unsafe release URL' }
        catch { if ($_.Exception.Message -notlike 'Use a trusted HTTPS*') { throw } }
    }
    $mirror = 'https://mirror.invalid/kol/releases'
    [IO.File]::WriteAllText($file, (Resolve-KolReleaseUrl "$mirror/" $file $true))
    $ReleaseUrl = Resolve-KolReleaseUrl '' $file $false
    function Invoke-RestMethod($Uri,[switch]$UseBasicParsing,$TimeoutSec) {
        if ($Uri -cne "$mirror/latest/download/SHA256SUMS") { throw 'Wrong checksum URL' }
        return ('a' * 64) + '  kol-4.2.9-windows-x64.exe'
    }
    if ((Get-KolPackage).Location -cne "$mirror/download/v4.2.9/kol-4.2.9-windows-x64.exe") { throw 'Wrong download URL' }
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
    $one = @{Version=[version]'4.3.0';Supported=$true;Revision='a'*40}
    $two = @{Version=[version]'4.3.1';Supported=$true;Revision='b'*40}
    [IO.File]::WriteAllText($sample,'one')
    $pkg = @{Version=$one.Version;Hash=(Get-FileHash $sample).Hash}
    Save-KolRestorePoint $null $one $pkg $sample
    [IO.File]::WriteAllText($sample,'two')
    $pkg = @{Version=$two.Version;Hash=(Get-FileHash $sample).Hash}
    Save-KolRestorePoint $one $two $pkg $sample
    $prior = Read-KolReceipt 'previous'
    if ($prior.Version -ne $one.Version -or $prior.ExpectedRevision -ne $one.Revision) { throw 'Lost rollback version' }
    foreach ($legacy in '4.2.17','4.2.21','4.2.22','4.2.23') {
        Write-KolReceipt 'previous' @{ Version=[version]$legacy; Hash=$prior.Hash } $prior.Location ''
        if ([bool](Read-KolReceipt 'previous') -ne ($legacy -in '4.2.22','4.2.23')) {
            throw "Incorrect restore compatibility for $legacy"
        }
    }
    [IO.File]::WriteAllText($prior.Location,'corrupt')
    try { Read-KolReceipt 'previous'; throw 'Accepted a changed restore point' }
    catch { if ($_.Exception.Message -notlike 'Rollback installer checksum*') { throw } }
    function Submit-KolDiagnostic($Url, $JsonBody) {
        if ($Url -ne 'https://fixture.invalid/v1/diagnostics') { throw 'Incorrect destination' }
        if ($JsonBody -match 'PRIVATE') { throw 'Raw setup error disclosed' }
        $script:reports += @($JsonBody | ConvertFrom-Json)
    }
    $script:reports = @()
    $ConfigUrl = 'https://fixture.invalid/v1/config'
    $Diagnostics = 'Auto'
    $NoIdentity = $true
    $setupStage = 'Configure'
    try { throw 'Kol is busy. PRIVATE' } catch { Send-KolSetupFailure $_ }
    if ($reports.Count -ne 1 -or $reports[0].reporter -or $reports[0].events[0].reason -ne 'Busy') {
        throw 'Missing or incorrectly attributed installer failure'
    }
    $AutoUpdatePid = 42
    $Force = $true
    try { Stop-KolForManualSetup @{}; throw 'Accepted forced automatic update' }
    catch { if ($_.Exception.Message -notlike 'Forced shutdown requires*') { throw } }
    $AutoUpdatePid = $null
    # Synthetic processes only. Never target the actual running desktop.
    function Get-Process($Name,$ErrorAction) {
        if ($Name -ne 'kol-desktop') { return }
        foreach ($path in 'target','unrelated') {
            $proc = [pscustomobject]@{Path=(Join-Path $root "$path/kol-desktop.exe"); Id=42
                SessionId=[Diagnostics.Process]::GetCurrentProcess().SessionId}
            $proc | Add-Member ScriptMethod Kill { $script:stopped += @($this.Path) }
            $proc | Add-Member ScriptMethod WaitForExit { return $true }
            $proc
        }
    }
    $script:stopped = @()
    $prev = Stop-KolForManualSetup @{Path=(Join-Path $root 'target/kol.exe')}
    if (!$prev.running -or $stopped.Count -ne 1 -or $stopped[0] -ne (Join-Path $root 'target/kol-desktop.exe')) {
        throw 'Manual shutdown did not isolate the current installation'
    }
    $Diagnostics = 'Off'
    try { throw 'PRIVATE' } catch { Send-KolSetupFailure $_ }
    $Diagnostics = 'Auto'
    [IO.File]::WriteAllText((Join-Path $env:KOL_HOME 'settings.json'), '{"diagnosticsProvider":"off"}')
    try { throw 'PRIVATE' } catch { Send-KolSetupFailure $_ }
    if ($reports.Count -ne 1) { throw 'Diagnostics opt-out was ignored' }
    Write-Host 'Installer cache and reporting checks passed'
} finally {
    $env:LOCALAPPDATA = $oldLocal
    $env:KOL_HOME = $oldHome
    Remove-Item -LiteralPath $root -Recurse -Force
}
