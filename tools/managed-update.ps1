# For IT deployment agents. Run the installed, administrator-owned copy in
# 64-bit Windows PowerShell. No profile, per-user setup or code from HKCU.
[CmdletBinding()]
param([ValidatePattern('^[a-fA-F0-9]{40}$')][string]$PublisherThumbprint)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

function Read-KolRelease([string]$Checksums) {
    $entries = [regex]::Matches($Checksums, '(?m)^([a-fA-F0-9]{64}) +\*?(kol-(\d+\.\d+\.\d+)-windows-x64\.exe)\r?$')
    if ($entries.Count -ne 1) { throw 'Expected exactly one Windows x64 installer checksum.' }
    $parts = $entries[0].Groups
    return @{ Hash=$parts[1].Value; Name=$parts[2].Value; Version=[version]$parts[3].Value }
}

function Test-KolRollout($Policy, [int]$Bucket, [version]$Installed) {
    # Match the desktop's six-field policy and minimum-version priority.
    $versionPattern = '\A(?:[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4})?\z'
    if (!$Installed -or $Policy -isnot [pscustomobject] -or @($Policy.PSObject.Properties).Count -ne 6 -or
        ($Policy.schema -isnot [int] -and $Policy.schema -isnot [long]) -or $Policy.schema -ne 1 -or
        $Policy.paused -isnot [bool] -or $Policy.channel -isnot [string] -or
        $Policy.channel -cnotin @('', 'stable', 'preview') -or
        ($Policy.rollout -isnot [int] -and $Policy.rollout -isnot [long]) -or
        $Policy.rollout -lt 0 -or $Policy.rollout -gt 100 -or
        $Policy.minimum -isnot [string] -or $Policy.minimum -notmatch $versionPattern -or
        $Policy.recommended -isnot [string] -or $Policy.recommended -notmatch $versionPattern -or
        ($Policy.minimum -and $Policy.recommended -and [version]$Policy.recommended -lt [version]$Policy.minimum)) {
        throw 'Invalid Kol update policy.'
    }
    # A minimum overrides the rollout percentage only. Pauses still apply.
    $priority = $Policy.minimum -and $Installed -lt [version]$Policy.minimum
    return !$Policy.paused -and $Policy.channel -ne 'preview' -and ($priority -or $Bucket -lt $Policy.rollout)
}

function Get-KolPolicyUrl([string]$Config) {
    $uri = $Config -as [uri]
    if (!$uri.IsAbsoluteUri -or $uri.Scheme -ne 'https' -or !$uri.Host -or $uri.UserInfo -or $uri.Query -or $uri.Fragment) {
        throw 'Invalid Kol configuration URL.'
    }
    return ($uri.AbsoluteUri.TrimEnd('/') -creplace '/v1/config$','') + '/v1/updates'
}

function Assert-KolPublisher($Signature, [string]$Pin) {
    if ($Pin -notmatch '\A[a-fA-F0-9]{40}\z' -or $Signature.Status -ne 'Valid' -or
        !$Signature.TimeStamperCertificate -or !$Signature.SignerCertificate -or
        $Signature.SignerCertificate.Thumbprint -ne $Pin) {
        throw 'Kol publisher verification failed.'
    }
}

function Test-KolRunning {
    return [bool]@(Get-Process -Name kol,kol-desktop,kol-window -ErrorAction SilentlyContinue)
}

function Invoke-KolManagedUpdate {
    if ($env:OS -ne 'Windows_NT' -or ![Environment]::Is64BitProcess -or
        !([Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())).IsInRole(
            [Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run from a 64-bit elevated Windows deployment agent.'
    }
    $root = [Environment]::GetFolderPath('ProgramFiles')
    $dir = Join-Path $root 'Kol'
    $exe = Join-Path $dir 'kol-desktop.exe'
    $machine = Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Kol'
    if ($machine.InstallDir -ne $dir -or !(Test-Path -LiteralPath $exe -PathType Leaf) -or
        ((Get-Item -LiteralPath $dir).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Expected a machine installation in Program Files.'
    }
    $settings = Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Policies\Kol' -ErrorAction SilentlyContinue
    $pin = if ($settings.PublisherThumbprint) { $settings.PublisherThumbprint } else { $PublisherThumbprint }
    Assert-KolPublisher (Get-AuthenticodeSignature -LiteralPath $exe) $pin
    if (Test-KolRunning) { return 1618 }
    $installed = [version](Get-Item -LiteralPath $exe).VersionInfo.ProductVersion
    $url = if ($settings.ConfigUrl) { $settings.ConfigUrl } else { $machine.ConfigUrl }
    if ($url) {
        $policy = Invoke-RestMethod -UseBasicParsing -Uri (Get-KolPolicyUrl $url) -MaximumRedirection 0 -TimeoutSec 30
        # Stable machine cohort. No device identifier is sent to the server.
        $digest = [Security.Cryptography.SHA256]::Create()
        try { $bytes = $digest.ComputeHash([Text.Encoding]::UTF8.GetBytes([Environment]::MachineName)) }
        finally { $digest.Dispose() }
        if (!(Test-KolRollout $policy ([BitConverter]::ToUInt32($bytes, 0) % 100) $installed)) { return 0 }
    }
    $base = 'https://github.com/DovieW/kol/releases'
    $list = Invoke-RestMethod -UseBasicParsing -Uri "$base/latest/download/SHA256SUMS" -TimeoutSec 60
    if ($list -is [byte[]]) { $list = [Text.Encoding]::UTF8.GetString($list) }
    $release = Read-KolRelease $list
    if ($release.Version -le $installed) { return 0 }
    $scratch = Join-Path $root ('KolUpdate-' + [guid]::NewGuid().ToString('N'))
    $null = New-Item -ItemType Directory -Path $scratch
    try {
        $setup = Join-Path $scratch $release.Name
        Invoke-WebRequest -UseBasicParsing -Uri "$base/download/v$($release.Version)/$($release.Name)" -OutFile $setup -TimeoutSec 600
        if ((Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash -ne $release.Hash) { throw 'Kol checksum mismatch.' }
        Assert-KolPublisher (Get-AuthenticodeSignature -LiteralPath $setup) $pin
        if ([version](Get-Item -LiteralPath $setup).VersionInfo.FileVersion -ne [version]"$($release.Version).0") {
            throw 'Kol installer version mismatch.'
        }
        if ((Test-KolRunning) -or [version](Get-Item -LiteralPath $exe).VersionInfo.ProductVersion -ne $installed) { return 1618 }
        $flags = '/ALLUSERS /SP- /VERYSILENT /SUPPRESSMSGBOXES /NOCLOSEAPPLICATIONS /NORESTART /NORESTARTAPPLICATIONS'
        $p = Start-Process -FilePath $setup -ArgumentList $flags -WorkingDirectory $scratch -Wait -PassThru
        if ($p.ExitCode -ne 0) { throw "Kol setup exited with $($p.ExitCode)." }
        foreach ($name in 'kol.exe','kol-desktop.exe','kol-window.exe') {
            $file = Join-Path $dir $name
            Assert-KolPublisher (Get-AuthenticodeSignature -LiteralPath $file) $pin
            if ([version](Get-Item -LiteralPath $file).VersionInfo.ProductVersion -ne $release.Version) {
                throw 'Kol upgrade did not install the expected application version.'
            }
        }
        return 0
    } finally {
        Remove-Item -LiteralPath $scratch -Recurse -Force
    }
}

exit (Invoke-KolManagedUpdate)
