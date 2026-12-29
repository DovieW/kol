# Offline checks. Never execute the deployment entry point on a developer PC.
$ErrorActionPreference = 'Stop'
$source = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'managed-update.ps1') -Raw
. ([scriptblock]::Create($source.Substring(0, $source.IndexOf('exit (Invoke-KolManagedUpdate)'))))
function Assert-Rejected([scriptblock]$Check) {
    try { $null = & $Check } catch { return }
    throw 'Expected rejection'
}
$manifest = ('a' * 64) + '  kol-1.2.3-windows-x64.exe'
$release = Read-KolRelease $manifest
if ($release.Version -ne [version]'1.2.3' -or $release.Hash -ne ('a' * 64)) { throw 'Incorrect version or checksum' }
Assert-Rejected { Read-KolRelease ($manifest + [Environment]::NewLine + $manifest) }
Assert-Rejected { Read-KolRelease ($manifest.Replace('kol-', '..\kol-')) }
Assert-Rejected { Get-KolPolicyUrl 'http://example.invalid' }
Assert-Rejected { Get-KolPolicyUrl 'https://example.invalid/?token=1' }
if ((Get-KolPolicyUrl 'https://example.invalid/kol/v1/config/') -ne 'https://example.invalid/kol/v1/updates') { throw 'Incorrect policy path' }
$policy = '{"schema":1,"minimum":"","recommended":"","channel":"stable","paused":false,"rollout":50}' | ConvertFrom-Json
if (!(Test-KolRollout $policy 49 '1.2.3') -or (Test-KolRollout $policy 50 '1.2.3')) { throw 'Rollout failed' }
$policy.minimum = '1.2.10'
if (!(Test-KolRollout $policy 99 '1.2.3') -or (Test-KolRollout $policy 99 '1.2.10')) { throw 'Minimum priority failed' }
$policy.channel = 'preview'
if (Test-KolRollout $policy 0 '1.2.3') { throw 'Preview channel ignored' }
$policy.channel = ''
$policy.paused = $true
if (Test-KolRollout $policy 0 '1.2.3') { throw 'Pause ignored' }
$policy.recommended = '1.2.5'
Assert-Rejected { Test-KolRollout $policy 0 '1.2.3' }
$policy.recommended = 'invalid'
Assert-Rejected { Test-KolRollout $policy 0 '1.2.3' }
$policy.recommended = '1.2.10'
$policy.rollout = -1
Assert-Rejected { Test-KolRollout $policy 0 '1.2.3' }
$policy.rollout = 100
$policy.schema = '1'
Assert-Rejected { Test-KolRollout $policy 0 '1.2.3' }
$policy.schema = 1
$policy.PSObject.Properties.Remove('minimum')
Assert-Rejected { Test-KolRollout $policy 0 '1.2.3' }
$cert = @{Status='Valid';SignerCertificate=@{Thumbprint='b' * 40}}
Assert-Rejected { Assert-KolPublisher $cert ('b' * 40) }
$cert.TimeStamperCertificate = @{}
Assert-KolPublisher $cert ('b' * 40)
Assert-Rejected { Assert-KolPublisher $cert ('c' * 40) }
$cert.Status = 'HashMismatch'
Assert-Rejected { Assert-KolPublisher $cert ('b' * 40) }
Write-Host 'Managed update checks passed'
