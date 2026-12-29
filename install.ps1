# Kol for Windows. See docs/windows-setup.md. Compatible with Windows PowerShell 5.1.
[CmdletBinding()]
param(
    [ValidateSet('Auto','Machine','User')][string]$InstallScope = 'Auto',
    [string]$Gateway,
    [Alias('ApiKey')][string]$Key,
    [switch]$PromptKey,
    [string]$Name,
    [string]$Speech,
    [Alias('Text')][string]$TextModel,
    [Alias('Org')][string]$Organization,
    [string]$CustomerId,
    [switch]$NoIdentity,
    [ValidateSet('Auto','On','Off')][string]$Diagnostics = 'Auto',
    [switch]$NoDiagnostics,
    [ValidateSet('Auto','On','Off')][string]$Sharing = 'Auto',
    [ValidateSet('Keep','On','Off')][string]$Cleanup = 'Keep',
    [ValidateSet('Auto','Import','Keep','Gateway')][string]$Providers = 'Auto',
    [ValidateSet('Auto','All','Settings','History','None')][string]$Import = 'Auto',
    [string]$From,
    [Alias('Proxy')][string]$NetworkProxy = 'auto',
    [string]$ProxyBypass,
    [switch]$NoAudio,
    [switch]$KeepKolboo,
    [switch]$Force,
    [ValidateSet('Auto','On','Off','Keep')][string]$Startup = 'Auto',
    [ValidateSet('Always','First','Tray','Keep')][string]$ShowWindow = 'Keep',
    [ValidateSet('On','Off','Keep')][string]$UpdateOnStartup = 'Keep',
    [ValidateSet('On','Off','Keep')][string]$Cli = 'Keep',
    [ValidateSet('On','Off','Keep')][string]$CloseToTray = 'Keep',
    [ValidateRange(0,3600)][int]$WaitSeconds = 5,
    [ValidateSet('Keep','Native','GitBash','Prompt')][string]$StartupMethod = 'Keep',
    [switch]$MigrateStartupShortcut,
    [switch]$Preview,
    [switch]$Rollback,
    [ValidateSet('Stable','Preview')][string]$UpdateChannel,
    [string]$Installer,
    [string]$Sha256,
    [ValidatePattern('^[0-9a-fA-F]{40}$')][string]$PublisherThumbprint,
    [ValidateRange(1,2147483647)][int]$AutoUpdatePid,
    [switch]$Json,
    [string]$ConfigUrl,
    [string]$ReleaseUrl
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
# Native error details are returned in Kol's JSON response, including on exit 1.
$PSNativeCommandUseErrorActionPreference = $false

function Write-KolProgress([string]$Message) {
    if (!$Json) { Write-Host $Message }
}

function Resolve-KolReleaseUrl([string]$Value, [string]$File, [bool]$Explicit) {
    if (!$Explicit) {
        if (![IO.File]::Exists($File)) { return 'https://github.com/DovieW/kol/releases' }
        $Value = [IO.File]::ReadAllText($File)
    }
    $base = $Value -as [uri]
    if (!$base.IsAbsoluteUri -or $base.Scheme -ne 'https' -or !$base.Host -or
        $base.UserInfo -or $base.Query -or $base.Fragment -or $Value -match '[\s\\]') {
        throw 'Use a trusted HTTPS -ReleaseUrl without credentials, query or fragment.'
    }
    return $base.AbsoluteUri.TrimEnd('/')
}

function Get-KolPreview {
    # Only successful pushes from the upstream default branch qualify. The
    # anonymous download relay supplies bytes, never the trusted checksum.
    $api = 'https://api.github.com/repos/DovieW/kol/actions'
    $runs = Invoke-RestMethod -UseBasicParsing -TimeoutSec 45 -Uri "$api/workflows/ci.yml/runs?branch=master&event=push&status=success&per_page=1"
    $run = $runs.workflow_runs[0]
    if ($run.head_repository.full_name -ne 'DovieW/kol' -or $run.head_branch -cne 'master' -or
        $run.event -ne 'push' -or $run.conclusion -ne 'success' -or $run.path -cne '.github/workflows/ci.yml' -or
        $run.head_sha -cnotmatch '^[0-9a-f]{40}$' -or $run.id -notmatch '^\d+$') {
        throw 'Cannot verify the latest passing Kol build.'
    }
    $builds = Invoke-RestMethod -UseBasicParsing -TimeoutSec 45 -Uri "$api/runs/$($run.id)/artifacts"
    $archives = @($builds.artifacts | Where-Object { $_.name -ceq 'kol-windows-2025' -and !$_.expired })
    if ($archives.Count -ne 1 -or $archives[0].digest -cnotmatch '^sha256:([a-f0-9]{64})$') {
        throw 'No verified Windows preview is available from this run.'
    }
    $hash = $Matches[1]
    $manifest = Invoke-RestMethod -UseBasicParsing -TimeoutSec 45 -Uri "https://raw.githubusercontent.com/DovieW/kol/$($run.head_sha)/package.json"
    if ($manifest -is [string]) { $manifest = $manifest | ConvertFrom-Json }
    if ($manifest.version -notmatch '^\d+\.\d+\.\d+$') { throw 'Invalid Kol preview version.' }
    return @{ Version = [version]$manifest.version; Hash = $hash; Revision = $run.head_sha; SupportsSetup = $true
              Location = "https://nightly.link/DovieW/kol/actions/runs/$($run.id)/kol-windows-2025.zip" }
}

function Get-KolPackage {
    if ($Preview) {
        if ($Installer -or $Sha256) { throw 'Choose -Preview or -Installer, not both.' }
        return Get-KolPreview
    }
    if ($Installer) {
        if ($Sha256 -notmatch '\A[0-9a-fA-F]{64}\z') { throw 'Supply the trusted SHA-256 with -Installer.' }
        $location = $Installer
        if ($location -match '^https://') { $leaf = ([uri]$location).Segments[-1] }
        else { $leaf = [IO.Path]::GetFileName((Get-Item -LiteralPath $location).FullName) }
        if ($leaf -cnotmatch '^kol-(\d+\.\d+\.\d+)-windows-x64\.exe$') {
            throw 'Use the original kol-X.Y.Z-windows-x64.exe filename.'
        }
        return @{ Version = [version]$Matches[1]; Hash = $Sha256; Location = $location }
    }
    if ($Sha256) { throw 'Supply -Installer with -Sha256.' }
    $releases = $ReleaseUrl
    $checks = Invoke-RestMethod -Uri "$releases/latest/download/SHA256SUMS" -UseBasicParsing -TimeoutSec 60
    if ($checks -is [byte[]]) { $checks = [Text.Encoding]::UTF8.GetString($checks) }
    $entries = [regex]::Matches([string]$checks, '(?m)^([0-9a-fA-F]{64}) +\*?(kol-(\d+\.\d+\.\d+)-windows-x64\.exe)\r?$')
    if ($entries.Count -ne 1) { throw 'No unique Kol Windows installer in the latest release checksums.' }
    $entry = $entries[0].Groups
    # Resolve the version once so a release switch cannot mix the checksum and installer.
    return @{ Version = [version]$entry[3].Value; Hash = $entry[1].Value
              Location = "$releases/download/v$($entry[3].Value)/$($entry[2].Value)"
              SupportsSetup = ([string]$checks -cmatch '(?m)^[0-9a-fA-F]{64} +\*?install\.ps1\r?$') }
}

# Resolve the launcher before even probing an existing installation. Keep
# preserves the setting on disk, including when sign-in is disabled.
function Get-KolCliShell([string]$Method) {
    if ($Method -eq 'Keep') {
        $root = if ($env:KOL_HOME) { $env:KOL_HOME } else { Join-Path $env:LOCALAPPDATA 'Kol' }
        $file = Join-Path $root 'settings.json'
        if (Test-Path -LiteralPath $file -PathType Leaf) {
            try { $Method = ([IO.File]::ReadAllText($file) | ConvertFrom-Json).startupMethod }
            catch { throw 'Cannot read the saved launch method. Check Kol settings or specify -StartupMethod.' }
        }
    }
    if ($Method -ne 'GitBash') { return }
    $launcher = Get-KolGitBash
    if (!$launcher) { throw 'Install Git for Windows or choose -StartupMethod Native.' }
    return Join-Path (Split-Path -Parent $launcher) 'usr\bin\bash.exe'
}

function Invoke-KolCli([string]$Path, [string[]]$Options, [string]$InputKey) {
    $program = $Path
    if ($kolCliShell) {
        # Only the fixed command is shell syntax. Keep paths and user values
        # as positional parameters and leave Windows arguments intact.
        $program = $kolCliShell
        $command = 'export MSYS2_ARG_CONV_EXCL=*; exec "$@"'
        if ($PSVersionTable.PSVersion.Major -lt 7 -or
            (Get-Variable PSNativeCommandArgumentPassing -ValueOnly -ErrorAction SilentlyContinue) -notin 'Standard','Windows') {
            $command = $command.Replace('"','\"')
        }
        $Options = @('--noprofile','--norc','-c',$command,'kol',$Path.Replace('\','/')) + $Options
    }
    if ($InputKey) {
        # Never put a key in arguments, a file, the environment or a log.
        $OutputEncoding = [Text.Encoding]::ASCII
        $InputKey | & $program @Options
    } else {
        & $program @Options
    }
}

function Get-KolUserDirectory {
    # Inno remembers a custom per-user install directory across upgrades.
    $uninstall = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\app.kol.dictation_is1'
    $dir = (Get-ItemProperty -LiteralPath $uninstall -ErrorAction SilentlyContinue).InstallLocation
    if (!$dir) { $dir = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Programs\Kol' }
    return $dir
}

function Get-KolMachineDirectory {
    $root = if ($env:ProgramW6432) { $env:ProgramW6432 } else { [Environment]::GetFolderPath('ProgramFiles') }
    return Join-Path $root 'Kol'
}

function Resolve-KolScope([string]$Choice, [bool]$MachinePresent, [bool]$UserPresent, [bool]$Automatic) {
    # The bundled tray helper can only update the invoking user's copy.
    if ($Automatic) { return 'User' }
    if ($Choice -ne 'Auto') { return $Choice }
    if ($MachinePresent -or !$UserPresent) { return 'Machine' }
    return 'User'
}

function Get-KolInstalled {
    $cli = Join-Path $installDirectory 'kol.exe'
    if (!(Test-Path -LiteralPath $cli -PathType Leaf)) { return }
    $versionText = Invoke-KolCli $cli @('--version')
    if ($LASTEXITCODE -ne 0 -or $versionText -cnotmatch '^kol (\d+\.\d+\.\d+)$') {
        throw 'Cannot identify the installed Kol version. Repair the installation first.'
    }
    $version = [version]$Matches[1]
    $schema = Invoke-KolCli $cli @('schema') | ConvertFrom-Json
    if ($LASTEXITCODE -ne 0 -or $schema.product -ne 'kol') { throw 'Could not verify the Kol CLI.' }
    return @{ Path = $cli; Version = $version; Supported = $schema.desktop -contains 'setup'; Revision = $schema.revision; WindowPreferences = $schema.windowPreferences; CliPreference = $schema.cliPreference }
}

function Invoke-KolCommand([string]$Path, [string[]]$Options, [string]$InputKey) {
    if ($InputKey) { $Options += '--key-stdin' }
    $Options += '--json'
    $response = Invoke-KolCli $Path $Options $InputKey
    $exitCode = $LASTEXITCODE
    if (!$response) { throw 'Kol did not return a result.' }
    $result = $response | ConvertFrom-Json
    if ($exitCode -ne 0 -or !$result.ok) {
        if ($result.error) { throw $result.error }
        throw 'Kol did not complete setup.'
    }
    return $result.data
}

function Save-KolCachedPackage($Package, [string]$Download) {
    # The setup mutex serializes writers. Keep unrelated files and local pins intact.
    $cache = Join-Path $env:LOCALAPPDATA 'Kol\InstallerCache'
    $suffix = if ($Package.Revision) { 'zip' } else { 'exe' }
    $file = Join-Path $cache "kol-$($Package.Version)-windows-x64.$suffix"
    try {
        if (Test-Path -LiteralPath $file -PathType Leaf) {
            Copy-Item -LiteralPath $file -Destination $Download
            # Only run the checked copy from this invocation's scratch directory.
            if ((Get-FileHash -LiteralPath $Download -Algorithm SHA256).Hash -eq $Package.Hash) {
                Write-KolProgress "Using verified Kol $($Package.Version) from the installer cache."
                return
            }
        }
    } catch { Write-Verbose 'Could not read the cached installer.' }
    if (Test-Path -LiteralPath $Download) { Remove-Item -LiteralPath $Download -Force }
    Write-KolProgress "Downloading Kol $($Package.Version)..."
    Invoke-WebRequest -UseBasicParsing -Uri $Package.Location -OutFile $Download -TimeoutSec 600
    if ((Get-FileHash -LiteralPath $Download -Algorithm SHA256).Hash -ne $Package.Hash) {
        throw 'The Kol installer checksum does not match. Installation cancelled.'
    }
    # Save before stopping Kol so deferred updates and failed setup can reuse it.
    $temp = Join-Path $cache ([guid]::NewGuid().ToString('N') + '.part')
    try {
        $null = [IO.Directory]::CreateDirectory($cache)
        Copy-Item -LiteralPath $Download -Destination $temp
        [IO.File]::SetLastWriteTimeUtc($temp, [DateTime]::UtcNow)
        Move-Item -LiteralPath $temp -Destination $file -Force
        Get-ChildItem -LiteralPath $cache -File |
            Where-Object { $_.Name -match "^kol-\d+\.\d+\.\d+-windows-x64\.$suffix$" -and $_.FullName -ne $file } |
            Sort-Object LastWriteTimeUtc -Descending | Select-Object -Skip 1 |
            ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force }
    } catch { Write-Verbose 'Could not update the optional installer cache.' }
    finally { Remove-Item -LiteralPath $temp -Force -ErrorAction SilentlyContinue }
}

function Save-KolInstaller($Package, [string]$Directory) {
    $exe = Join-Path $Directory 'setup.exe'
    $download = if ($Package.Revision) { Join-Path $Directory 'build.zip' } else { $exe }
    if ($Package.Location -match '^https://') {
        Save-KolCachedPackage $Package $download
    } else {
        Copy-Item -LiteralPath $Package.Location -Destination $download
        if ((Get-FileHash -LiteralPath $download -Algorithm SHA256).Hash -ne $Package.Hash) {
            throw 'The Kol installer checksum does not match. Installation cancelled.'
        }
    }
    if ($Package.Revision) {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $archive = [IO.Compression.ZipFile]::OpenRead($download)
        try {
            $entry = $archive.GetEntry("kol-$($Package.Version)-windows-x64.exe")
            if (!$entry) { throw 'Missing Windows installer in the preview archive.' }
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $exe)
        } finally { $archive.Dispose() }
    }
    return $exe
}

function Confirm-KolPublisher([string]$Path, $Installed) {
    # The release builder sets this value in the staged copy before signing.
    # An administrator's pin always takes precedence over the release copy.
    $releasePublisher = ''
    $policy = (Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Policies\Kol' -ErrorAction SilentlyContinue).PublisherThumbprint
    $pin = if ($policy) { $policy } else { $PublisherThumbprint }
    if (!$pin -and $Installed) {
        $existing = Get-AuthenticodeSignature -LiteralPath $Installed.Path
        if ($existing.SignerCertificate) {
            if ($existing.Status -ne 'Valid') { throw 'Cannot verify the installed Kol publisher.' }
            $pin = $existing.SignerCertificate.Thumbprint
        }
    }
    if (!$pin) { $pin = $releasePublisher }
    if (!$pin -and $InstallScope -eq 'Machine') {
        throw 'Use the signed release bootstrap or supply the approved Kol certificate with -PublisherThumbprint.'
    }
    if ($pin) {
        $signature = Get-AuthenticodeSignature -LiteralPath $Path
        if ($pin -notmatch '\A[a-fA-F0-9]{40}\z' -or $signature.Status -ne 'Valid' -or
            !$signature.SignerCertificate -or !$signature.TimeStamperCertificate -or
            $signature.SignerCertificate.Thumbprint -ne $pin) {
            throw 'The Kol installer does not have a valid timestamped signature from the expected publisher.'
        }
    }
}

function Resume-Kol($Installed, $Previous) {
    if (!$Previous.running -or !(Test-Path -LiteralPath $Installed.Path -PathType Leaf)) { return }
    try {
        $status = Invoke-KolCommand $Installed.Path @('recording','status')
        if ($status.state -ne 'Offline') { return }
        $mode = if ($Previous.windowOpen) { 'desktop' } else { 'desktop --tray' }
        $desktop = Join-Path (Split-Path -Parent $Installed.Path) 'kol-desktop.exe'
        if ($Previous.startupMethod -eq 'gitbash') {
            $launcher = Get-KolGitBash
            if (!$launcher) {
                Write-Warning 'Git for Windows is missing. Restore Git Bash before restarting Kol.'
                return
            }
            $arguments = '--hide --no-needs-console --command=usr\bin\bash.exe --login -c "exec \"$@\"" kol "' +
                         $desktop.Replace('\','/') + '" ' + $mode
            Start-Process -FilePath $launcher -ArgumentList $arguments -WindowStyle Hidden
        } else {
            Start-Process -FilePath $desktop -ArgumentList $mode -WindowStyle Hidden
        }
    } catch { Write-Warning 'Reopen Kol from the Start menu.' }
}

function Get-KolRestoreDirectory {
    $base = if ($env:KOL_HOME) { $env:KOL_HOME } else { Join-Path $env:LOCALAPPDATA 'Kol' }
    return Join-Path $base 'Restore'
}

function Read-KolReceipt([string]$Name) {
    $root = Get-KolRestoreDirectory
    $file = Join-Path $root "$Name.json"
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) { return }
    $info = [IO.File]::ReadAllText($file) | ConvertFrom-Json
    if ($info.version -cnotmatch '^\d+\.\d+\.\d+$' -or $info.sha256 -cnotmatch '^[0-9a-fA-F]{64}$' -or
        ($info.revision -and $info.revision -cnotmatch '^[0-9a-f]{40}$')) { throw 'Invalid Kol restore record.' }
    # Older builds reject settings containing updateOnStartup and showAtLogin. Never stop a
    # working installation for a restore that cannot read its preferences.
    if ($Name -eq 'previous' -and [version]$info.version -lt [version]'4.2.22') { return }
    $exe = Join-Path $root "$($info.sha256).exe"
    if (!(Test-Path -LiteralPath $exe -PathType Leaf) -or (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash -ne $info.sha256) {
        throw 'Rollback installer checksum does not match. Kol has not been stopped.'
    }
    return @{Version=[version]$info.version; Hash=$info.sha256; Location=$exe; ExpectedRevision=$info.revision; SupportsSetup=$true}
}

function Write-KolReceipt([string]$Name, $Package, [string]$Exe, [string]$Revision) {
    $root = Get-KolRestoreDirectory
    $null = [IO.Directory]::CreateDirectory($root)
    $hash = (Get-FileHash -LiteralPath $Exe -Algorithm SHA256).Hash
    if (!$Package.Revision -and $hash -ne $Package.Hash) { throw 'Invalid installer receipt.' }
    $target = Join-Path $root "$hash.exe"
    if ($Exe -ne $target) { Copy-Item -LiteralPath $Exe -Destination $target -Force }
    $meta = @{version=$Package.Version.ToString(); sha256=$hash; revision=$Revision} | ConvertTo-Json -Compress
    $temp = Join-Path $root ([guid]::NewGuid().ToString('N') + '.tmp')
    [IO.File]::WriteAllText($temp,$meta)
    Move-Item -LiteralPath $temp -Destination (Join-Path $root "$Name.json") -Force
}

function Save-KolRestorePoint($Installed, $Current, $Package, [string]$Exe) {
    # Only a verified installer that actually became the installed version qualifies.
    # Keep a separate copy so preview ZIPs and cache eviction cannot remove the previous build.
    $root = Get-KolRestoreDirectory
    $prior = Read-KolReceipt 'current'
    if ($Installed -and $Installed.Supported -and $Installed.Version -ge [version]'4.2.22' -and
        ($Installed.Version -ne $Current.Version -or $Installed.Revision -ne $Current.Revision)) {
        if ($prior -and $prior.Version -eq $Installed.Version -and $prior.ExpectedRevision -eq $Installed.Revision) {
            Write-KolReceipt 'previous' $prior $prior.Location $Installed.Revision
        } else {
            # Pre-4.3 installers had no receipt. Adopt a cached stable EXE only
            # when it agrees with the pinned release manifest.
            $name = "kol-$($Installed.Version)-windows-x64.exe"
            $cached = Join-Path $env:LOCALAPPDATA "Kol\InstallerCache\$name"
            if (Test-Path -LiteralPath $cached -PathType Leaf) {
                $sums = Invoke-RestMethod -UseBasicParsing -TimeoutSec 15 -Uri "$ReleaseUrl/download/v$($Installed.Version)/SHA256SUMS"
                if ($sums -is [byte[]]) { $sums = [Text.Encoding]::UTF8.GetString($sums) }
                $match = [regex]::Matches([string]$sums, ('(?m)^([a-fA-F0-9]{64}) +\*?' + [regex]::Escape($name) + '\r?$'))
                if ($match.Count -eq 1 -and (Get-FileHash -LiteralPath $cached).Hash -eq $match[0].Groups[1].Value) {
                    Write-KolReceipt 'previous' @{Version=$Installed.Version;Hash=$match[0].Groups[1].Value} $cached ''
                }
            }
        }
    }
    Write-KolReceipt 'current' $Package $Exe $Current.Revision
    $keep = @(foreach ($record in 'current','previous') { (Read-KolReceipt $record).Location })
    Get-ChildItem -LiteralPath $root -File | Where-Object { $_.Name -match '^[A-Fa-f0-9]{64}\.exe$' -and $_.FullName -notin $keep } |
        ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force }
}

# Construct a small allowlisted report. Never serialize exceptions, paths or arguments.
function Send-KolSetupFailure($Failure) {
    if ($NoDiagnostics -or $Diagnostics -eq 'Off') { return }
    $root = Split-Path -Parent (Get-KolRestoreDirectory)
    $file = Join-Path $root 'settings.json'
    $prefs = $null
    if ([IO.File]::Exists($file)) {
        $prefs = [IO.File]::ReadAllText($file) | ConvertFrom-Json
        if (!$prefs) { return }
    }
    $saved = $prefs.diagnosticsProvider
    if ($Diagnostics -ne 'On' -and $saved -eq 'off') { return }
    $work = $prefs.customProviders | Where-Object { $_.work.url } | Select-Object -First 1
    $endpoint = $ConfigUrl
    if (!$endpoint) {
        if (!$saved -or $saved -ne $work.id -or !$work.work.sync) { return }
        $endpoint = $work.work.url
    }
    $uri = $endpoint -as [uri]
    if (!$uri.IsAbsoluteUri -or $uri.Scheme -ne 'https' -or $uri.UserInfo -or $uri.Query -or $uri.Fragment) { return }
    $base = $uri.AbsoluteUri.TrimEnd('/') -creplace '/v1/config$',''
    $same = $work.work.url -ceq "$base/v1/config"
    if ($Diagnostics -ne 'On' -and $saved -and (!$same -or !$work.work.sync -or $saved -ne $work.id)) { return }
    $stage = $Failure.Exception.Data['KolStage']
    if (!$stage) { $stage = $setupStage }
    switch -Wildcard ($Failure.Exception.Message) {
        'Kol is busy.*' { $stage = 'Busy' }
        '*checksum*' { $stage = 'Checksum' }
        '*main window did not confirm*' { $stage = 'WindowTimeout' }
        '*did not respond to the startup check*' { $stage = 'StartupTimeout' }
        'Kol did not confirm startup.*' { $stage = 'StartupTimeout' }
        'Cannot start the installed Kol desktop.*' { $stage = 'Launch' }
        'Another copy of Kol started.*' { $stage = 'Conflict' }
    }
    $version = if ($package.Version) { [string]$package.Version } else { [string]$installed.Version }
    if ($version -notmatch '^\d{1,4}\.\d{1,4}\.\d{1,4}$') { $version = 'unknown' }
    $kind = if ($AutoUpdatePid) { 'UpdateFailed' } else { 'InstallFailed' }
    $event = @{timestamp=[DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds(); event=$kind; reason=$stage
               version=$version; revision='unknown'}
    $body = @{submission='automatic'; platform='winnt'; events=@($event)}
    if (!$NoIdentity) {
        $account = if ($CustomerId) { $CustomerId }
            elseif (!$same -or $work.litellm.identity -eq 'username') { [Environment]::UserName }
            else { $work.litellm.id }
        if ($account -cmatch '\A[A-Za-z0-9_.@+-]{1,128}\z') { $body.reporter = $account }
    }
    $json = ConvertTo-Json -InputObject $body -Depth 4 -Compress
    Submit-KolDiagnostic "$base/v1/diagnostics" $json
}

function Submit-KolDiagnostic([string]$Url, [string]$JsonBody) {
    $request = [Net.HttpWebRequest]::Create($Url)
    $request.AllowAutoRedirect = $false
    $request.Timeout = $request.ReadWriteTimeout = 3500
    if ($NetworkProxy -eq 'direct') { $request.Proxy = $null }
    $request.Method = 'POST'
    $request.ContentType = 'application/json'
    $bytes = [Text.Encoding]::UTF8.GetBytes($JsonBody)
    $request.ContentLength = $bytes.Length
    $stream = $request.GetRequestStream()
    try { $stream.Write($bytes, 0, $bytes.Length) } finally { $stream.Dispose() }
    $request.GetResponse().Dispose()
}

function Stop-KolForManualSetup($Installed) {
    if (!$Force -or $AutoUpdatePid) { throw 'Forced shutdown requires manual setup.' }
    Write-KolProgress 'Force-stopping this Kol installation. Active recordings and unsaved work may be lost.'
    $dir = Split-Path -Parent $Installed.Path
    $session = [Diagnostics.Process]::GetCurrentProcess().SessionId
    $previous = @{running=$false; windowOpen=$false; startupMethod=$(if ($kolCliShell) {'gitbash'} else {'native'})}
    # Stop the resident first so it cannot spawn another window or workbench.
    foreach ($name in 'kol-desktop','kol-window','kol','transcribe') {
        $expected = Join-Path $dir "$name.exe"
        foreach ($proc in Get-Process -Name $name -ErrorAction SilentlyContinue) {
            if ($proc.SessionId -ne $session -or $proc.Path -ne $expected) { continue }
            if ($name -eq 'kol-desktop') { $previous.running = $true }
            if ($name -eq 'kol-window' -and $proc.MainWindowHandle -ne 0) { $previous.windowOpen = $true }
            try {
                $proc.Kill()
                if (!$proc.WaitForExit(10000)) { throw "Timed out stopping $name." }
            } catch {
                if (!$proc.HasExited) { throw }
            }
            if ($name -eq 'kol-desktop') {
                $marker = Join-Path (Split-Path -Parent (Get-KolRestoreDirectory)) 'resident.session'
                if ((Get-Content -LiteralPath $marker -First 1 -ErrorAction SilentlyContinue) -eq [string]$proc.Id) {
                    Remove-Item -LiteralPath $marker -Force -ErrorAction SilentlyContinue
                }
            }
        }
    }
    return $previous
}

function Install-KolPackage($Package, $Installed) {
    $scratch = Join-Path ([IO.Path]::GetTempPath()) ('kol-' + [guid]::NewGuid().ToString('N'))
    $null = New-Item -ItemType Directory -Path $scratch
    $previous = $null
    try {
        $setupStage = 'Download'
        $exe = Save-KolInstaller $Package $scratch
        Confirm-KolPublisher $exe $Installed
        $flags = '/SP- /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /NORESTARTAPPLICATIONS /NOFORCECLOSEAPPLICATIONS'
        if ($InstallScope -eq 'Machine') { $flags += ' /ALLUSERS /NOCLOSEAPPLICATIONS' }
        else { $flags += ' /CURRENTUSER' }
        $setupStage = 'Shutdown'
        if ($Installed) {
            if ($Force -and !$AutoUpdatePid) {
                $previous = Stop-KolForManualSetup $Installed
            } elseif ($Installed.Supported) {
                $stop = if ($AutoUpdatePid) { @('setup','--stop-for-update',"$AutoUpdatePid") }
                        else { @('setup','--stop') }
                $previous = Invoke-KolCommand $Installed.Path $stop
            } else {
                $status = Invoke-KolCommand $Installed.Path @('recording','status')
                if ($status.busy -or $status.recording -or $status.meetingRecording -or $status.importing) {
                    throw 'Kol is busy. Finish the active work before upgrading.'
                }
                # Legacy versions lack setup.stop. Let Inno request normal app closure.
                $previous = @{running=$status.state -ne 'Offline'; windowOpen=$status.windowOpen}
            }
        }
        $setupStage = 'Install'
        Write-KolProgress "Installing Kol $($Package.Version) ($InstallScope)..."
        # Only the installer elevates. Wallet writes and configuration stay in the user session.
        $launch = @{FilePath=$exe; ArgumentList=$flags; PassThru=$true; Wait=$true}
        if ($InstallScope -eq 'Machine') { $launch.Verb = 'RunAs' }
        $process = Start-Process @launch
        if ($process.ExitCode -ne 0) { throw "Kol installer exited with $($process.ExitCode)." }
        $current = Get-KolInstalled
        if (!$current.Supported -or $current.Version -ne $Package.Version -or
            ($Package.Revision -and $Package.Revision -ne $current.Revision) -or
            ($Package.ExpectedRevision -and $Package.ExpectedRevision -ne $current.Revision)) {
            throw 'The installed CLI does not match this setup package.'
        }
        try { Save-KolRestorePoint $Installed $current $Package $exe }
        catch { Write-Warning 'The new version was installed, but the rollback copy could not be saved.' }
        $current.Previous = $previous
        return $current
    } catch {
        $_.Exception.Data['KolStage'] = $setupStage
        Resume-Kol $Installed $previous
        throw
    } finally {
        Remove-Item -LiteralPath $scratch -Force -Recurse -ErrorAction SilentlyContinue
    }
}

function Get-KolGitBash {
    $roots = @()
    foreach ($hive in 'HKCU:','HKLM:') {
        $roots += (Get-ItemProperty "$hive\SOFTWARE\GitForWindows" -ErrorAction SilentlyContinue).InstallPath
    }
    $roots += @("$env:ProgramFiles\Git","$env:LOCALAPPDATA\Programs\Git")
    $git = Get-Command git.exe -ErrorAction SilentlyContinue
    if ($git) { $roots += Split-Path -Parent (Split-Path -Parent $git.Source) }
    foreach ($root in $roots) {
        if ($root -and (Test-Path -LiteralPath "$root\usr\bin\bash.exe" -PathType Leaf) -and
            (Test-Path -LiteralPath "$root\git-bash.exe" -PathType Leaf)) {
            return (Get-Item -LiteralPath "$root\git-bash.exe").FullName
        }
    }
}

function Get-KolStartupShortcut([string]$Directory) {
    $folder = [Environment]::GetFolderPath('Startup')
    if (!$folder -or !(Test-Path -LiteralPath $folder)) { return }
    $shell = New-Object -ComObject WScript.Shell
    $base = $Directory.Replace('\','/').TrimEnd('/')
    $posix = $base -replace '^([a-z]):/', '/$1/'
    $pattern = '(?:' + [regex]::Escape($base) + '|' + [regex]::Escape($posix) + ')/kol(?:-desktop)?\.exe'
    $invoke = '^\s*(?:(?:--login|-l|--no-cd|--hide|--no-needs-console)\s+)*-(?:lc|c)\s+["'']?\s*(?:exec\s+)?["'']?'
    $tray = '["'']?\s+(?:desktop\s+)?--tray\s*["'']?\s*$'
    foreach ($link in Get-ChildItem -LiteralPath $folder -Filter '*.lnk' -File) {
        $shortcut = $shell.CreateShortcut($link.FullName)
        $target = $shortcut.TargetPath.Replace('\','/')
        $argsText = [Environment]::ExpandEnvironmentVariables($shortcut.Arguments).Replace('\"','"').Replace('\','/')
        $direct = $target -match "^$pattern$" -and $argsText -match '^\s*(?:desktop\s+)?--tray\s*$'
        if ($direct) { $link; continue }
        if ($target -notmatch '/(?:git-bash|bash)\.exe$') { continue }
        if ($argsText -match ($invoke + $pattern + $tray)) { $link; continue }
        # Relative commands require a verified installation directory. Do not
        # guess for shell variables, cd commands, extra commands or other apps.
        if ($argsText -notmatch ($invoke + '(?:\./)?(?<exe>kol(?:-desktop)?\.exe)' + $tray)) { continue }
        $name = $Matches.exe
        $cwd = [Environment]::ExpandEnvironmentVariables($shortcut.WorkingDirectory)
        if (!$cwd -or $cwd -notmatch '^(?:[a-z]:[\\/]|\\\\)') { continue }
        try {
            $candidate = [IO.Path]::GetFullPath([IO.Path]::Combine($cwd, $name))
            $expected = [IO.Path]::GetFullPath([IO.Path]::Combine($Directory, $name))
            if ($candidate -eq $expected -and (Test-Path -LiteralPath $expected -PathType Leaf)) { $link }
        } catch { continue }
    }
}

function Update-KolInTray($Installed) {
    if (!$installed.Supported) { return }
    $desktop = Join-Path (Split-Path -Parent $installed.Path) 'kol-desktop.exe'
    if ((Get-Process -Id $AutoUpdatePid -ErrorAction Stop).Path -ne $desktop) { return }
    $setupStage = 'Manifest'
    if ($Rollback) {
        $package = Read-KolReceipt 'previous'
        if (!$package -or $package.Version -gt $installed.Version -or
            ($package.Version -eq $installed.Version -and (!$package.ExpectedRevision -or $package.ExpectedRevision -eq $installed.Revision))) {
            throw 'No earlier verified Kol installer is available.'
        }
    } else {
        $package = Get-KolPackage
        if (!$package.SupportsSetup -or $package.Version -lt $installed.Version -or
            ($package.Version -eq $installed.Version -and (!$package.Revision -or $package.Revision -eq $installed.Revision))) { return }
    }
    try { $installed = Install-KolPackage $package $installed }
    catch {
        # A window or recording that opened during download is normal.
        # Leave the user alone and check again on the next scheduled run.
        if ($_.Exception.Message -eq 'Automatic update deferred until Kol is idle in the tray.') { return }
        throw
    }
    Resume-Kol $installed $installed.Previous
}

if ($Force -and $AutoUpdatePid) { throw '-Force cannot be used for automatic updates.' }
if ($env:OS -ne 'Windows_NT' -or ![Environment]::Is64BitOperatingSystem) {
    throw 'Run Kol setup on Windows x64, as the person who will use Kol.'
}
if ([Security.Principal.WindowsIdentity]::GetCurrent().IsSystem) { throw 'Run as the target user, not SYSTEM.' }
if ($PSBoundParameters.ContainsKey('Key') -and (!$Key -or $PromptKey)) { throw 'Specify a nonempty -Key or use -PromptKey.' }
if ($PSBoundParameters.ContainsKey('ConfigUrl') -and [string]::IsNullOrWhiteSpace($ConfigUrl)) {
    throw 'Supply a trusted organization URL with -ConfigUrl.'
}
if ($ConfigUrl -match '[\r\n]' -or $ConfigUrl -match '\[scriptblock\]::Create') {
    throw 'The install command appears incomplete or pasted twice. Press Ctrl+C and paste the full command once.'
}
if ($NoDiagnostics -and $PSBoundParameters.ContainsKey('Diagnostics')) { throw 'Choose -Diagnostics or -NoDiagnostics.' }
if ($NoDiagnostics) { $Diagnostics = 'Off' }
if (($NoDiagnostics -or $PSBoundParameters.ContainsKey('Diagnostics')) -and !$ConfigUrl) {
    throw 'Use -Diagnostics or -NoDiagnostics with -ConfigUrl.'
}
if (!$Gateway -and !$ConfigUrl -and ($Key -or $PromptKey -or $Speech -or $TextModel -or $Organization -or $Name -or $CustomerId -or $NoIdentity -or $Providers -eq 'Gateway')) {
    throw 'Specify -Gateway or -ConfigUrl with gateway options.'
}
if ($Gateway -or $ConfigUrl) {
    if ($ConfigUrl -and ($Gateway -or $Speech -or $TextModel -or $Name)) {
        throw '-ConfigUrl supplies the gateway, name and models. Omit -Gateway, -Name, -Speech and -TextModel.'
    }
    if ($Providers -notin 'Auto','Gateway') { throw 'Omit -Providers when specifying -Gateway or -ConfigUrl.' }
    if ($NoIdentity -and ($Organization -or $CustomerId)) { throw 'Remove -NoIdentity to specify a customer.' }
    if ($Gateway -and $Cleanup -eq 'On' -and !$TextModel) { throw 'Supply -TextModel to enable gateway cleanup.' }
    $uri = if ($ConfigUrl) { $ConfigUrl -as [uri] } else { $Gateway -as [uri] }
    if (!$uri.IsAbsoluteUri -or !$uri.Host -or $uri.Query -or $uri.Fragment -or $uri.UserInfo -or
        ($uri.Scheme -ne 'https' -and !($uri.Scheme -eq 'http' -and $uri.IsLoopback))) {
        throw 'Supply an HTTPS URL with no embedded credentials, query or fragment.'
    }
}
if (!$ConfigUrl -and $Sharing -ne 'Auto') { throw '-Sharing requires -ConfigUrl.' }
if ($PromptKey) {
    $secret = Read-Host 'Gateway virtual key' -AsSecureString
    try { $Key = [Net.NetworkCredential]::new('', $secret).Password }
    finally { $secret.Dispose() }
    if (!$Key) { throw 'No gateway key supplied.' }
}
if ($Key -and $Key -cnotmatch '\A[!-~]{1,2048}\z') { throw 'Invalid gateway key format.' }
if ($NetworkProxy -in 'auto','keep','system','direct') {
    $NetworkProxy = $NetworkProxy.ToLowerInvariant()
    if ($ProxyBypass) { throw 'Supply a manual -NetworkProxy URL with -ProxyBypass.' }
} else {
    $proxyUri = $NetworkProxy -as [uri]
    if (!$proxyUri.IsAbsoluteUri -or !$proxyUri.Host -or $proxyUri.Scheme -notin 'http','socks5' -or
        $proxyUri.UserInfo -or $proxyUri.Query -or $proxyUri.Fragment -or $proxyUri.AbsolutePath -ne '/') {
        throw 'Use system, direct, keep, auto or a plain HTTP or SOCKS5 proxy URL without credentials.'
    }
}

$setupStage = 'Setup'
$installed = $null
$package = $null
$mutex = [Threading.Mutex]::new($false, 'Local\app.kol.dictation.setup')
$locked = $false
try {
    try { $locked = $mutex.WaitOne(0) } catch [Threading.AbandonedMutexException] { $locked = $true }
    if (!$locked) { throw 'Kol setup is already running.' }
    if ($Rollback -and (!$AutoUpdatePid -or $Preview)) { throw 'Use Kol update rollback from the installed app.' }
    if ($AutoUpdatePid -and $PSBoundParameters.Count -ne (1 + [int][bool]$Preview + [int][bool]$Rollback)) { return }
    $interactive = $StartupMethod -eq 'Prompt'
    if ($interactive) {
        if (Get-KolGitBash) {
            $choice = Read-Host 'Startup method [1] Native (default) or [2] Git Bash'
            if ($choice -in '2','Git Bash','GitBash') { $StartupMethod = 'GitBash' }
            elseif ($choice -in '1','Native','') { $StartupMethod = 'Native' }
            else { throw 'Choose 1 for Native or 2 for Git Bash.' }
        } else {
            $choice = Read-Host 'Git Bash unavailable. Install Git for Windows to use it. Continue with Native? [y/N]'
            if ($choice -notin 'y','yes') { throw 'Setup cancelled.' }
            $StartupMethod = 'Native'
        }
    }
    $releaseFile = Join-Path (Split-Path -Parent (Get-KolRestoreDirectory)) 'release-url.txt'
    $saveReleaseUrl = $PSBoundParameters.ContainsKey('ReleaseUrl')
    if ($Preview -and $saveReleaseUrl) { throw 'Choose -Preview or -ReleaseUrl.' }
    $ReleaseUrl = Resolve-KolReleaseUrl $ReleaseUrl $releaseFile $saveReleaseUrl
    $setupStage = 'Detect'
    $machineDirectory = Get-KolMachineDirectory
    $userDirectory = Get-KolUserDirectory
    $machinePresent = Test-Path -LiteralPath (Join-Path $machineDirectory 'kol.exe') -PathType Leaf
    $userPresent = Test-Path -LiteralPath (Join-Path $userDirectory 'kol.exe') -PathType Leaf
    $InstallScope = Resolve-KolScope $InstallScope $machinePresent $userPresent ([bool]$AutoUpdatePid)
    $installDirectory = if ($InstallScope -eq 'Machine') { $machineDirectory } else { $userDirectory }
    $kolCliShell = Get-KolCliShell $StartupMethod
    $installed = Get-KolInstalled
    # Tray updates never migrate, change preferences,
    # restart an up-to-date app or replace a different installation.
    if ($AutoUpdatePid) {
        Update-KolInTray $installed
        return
    }
    $directory = $installDirectory
    $manual = @(Get-KolStartupShortcut $directory)
    if ($manual.Count -and $Startup -ne 'Off') {
        if ($interactive -and !$MigrateStartupShortcut) {
            $names = ($manual.Name -join ', ')
            $MigrateStartupShortcut = (Read-Host "Replace $names with one Kol sign-in entry and back up the shortcuts? [y/N]") -in 'y','yes'
        }
        if ($MigrateStartupShortcut) { $Startup = 'On' }
        elseif ($Startup -eq 'On') {
            throw 'Existing Kol Startup shortcut found. Confirm with -MigrateStartupShortcut or leave startup unchanged.'
        } else {
            Write-Warning 'Keeping your manual Kol Startup shortcut. Add -MigrateStartupShortcut to let Kol manage sign-in.'
            $Startup = 'Keep'
        }
    }
    $setupStage = 'Manifest'
    $package = Get-KolPackage
    $fresh = !$installed
    if ($ConfigUrl -and $package.Version -lt [version]'4.2.7' -and ($fresh -or $installed.Version -lt [version]'4.2.7')) {
        throw '-ConfigUrl requires Kol 4.2.7 or later.'
    }
    $upgrade = $fresh -or $installed.Version -lt $package.Version -or
        ($installed.Version -eq $package.Version -and (!$installed.Supported -or $Installer -or
            ($package.Revision -and $package.Revision -ne $installed.Revision)))
    if ($upgrade) {
        if (!$Installer -and !$package.SupportsSetup) {
            throw 'The latest public release predates managed setup. Use the verified preview installer until the next release.'
        }
        $installed = Install-KolPackage $package $installed
    } elseif (!$installed.Supported) {
        throw 'The installed version is newer but does not support managed setup. No downgrade was attempted.'
    }
    $setupStage = 'Configure'
    if ($Startup -eq 'Auto') { $Startup = if ($fresh) { 'On' } else { 'Keep' } }
    $options = @('setup','--apply','--restart','--import',$Import.ToLowerInvariant(),
                 '--providers',$Providers.ToLowerInvariant(),'--start-at-login',$Startup.ToLowerInvariant(),
                 '--cleanup',$Cleanup.ToLowerInvariant(),'--network-proxy',$NetworkProxy)
    if ($StartupMethod -ne 'Keep') { $options += @('--startup-method',$StartupMethod.ToLowerInvariant()) }
    if ($ProxyBypass) { $options += @('--proxy-bypass',$ProxyBypass) }
    if (!$KeepKolboo) { $options += @('--disable-kolboo','--wait-seconds',[string]$WaitSeconds) }
    $firstWindow = $fresh -and $ShowWindow -in @('First','Keep')
    if ($installed.Previous.windowOpen -or $firstWindow -or $ShowWindow -eq 'Always') { $options += '--show' }
    if ($installed.WindowPreferences) {
        if ($ShowWindow -ne 'Keep') {
            $visible = if ($ShowWindow -eq 'Always') { 'on' } else { 'off' }
            $options += @('--show-at-login',$visible)
        }
        if ($UpdateOnStartup -ne 'Keep') { $options += @('--update-on-startup',$UpdateOnStartup.ToLowerInvariant()) }
        if ($Cli -ne 'Keep') {
            if (!$installed.CliPreference) { throw 'This Kol version lacks CLI policy support.' }
            $options += @('--cli',$Cli.ToLowerInvariant())
        }
        if ($CloseToTray -ne 'Keep') { $options += @('--close-to-tray',$CloseToTray.ToLowerInvariant()) }
    } elseif ($Cli -ne 'Keep' -or $ShowWindow -ne 'Keep' -or $CloseToTray -ne 'Keep' -or $UpdateOnStartup -ne 'Keep') {
        Write-Warning 'This Kol version cannot save window preferences. Upgrade Kol to apply them.'
    }
    if ($UpdateChannel) {
        if ($installed.Version -lt [version]'4.3.0') { throw '-UpdateChannel requires Kol 4.3.0 or later.' }
        $options += @('--update-channel',$UpdateChannel.ToLowerInvariant())
    }
    if ($ConfigUrl -and $installed.Version -ge [version]'4.2.19') {
        $mode = $Diagnostics.ToLowerInvariant()
        $options += @('--diagnostics', $mode)
    }
    if ($ConfigUrl -and $installed.Version -ge [version]'4.2.18') { $options += '--optional-config' }
    if ($ConfigUrl -and $installed.Version -ge [version]'4.3.0') {
        $options += @('--sharing', $Sharing.ToLowerInvariant())
    } elseif ($Sharing -ne 'Auto') { throw '-Sharing requires Kol 4.3.0 or later.' }
    if ($NoAudio) { $options += '--no-audio' }
    if ($NoIdentity) { $options += '--no-identity' }
    foreach ($item in @{
        '--gateway'=$Gateway; '--config-url'=$ConfigUrl; '--name'=$Name; '--speech'=$Speech; '--text'=$TextModel
        '--organization'=$Organization; '--customer-id'=$CustomerId; '--from'=$From
    }.GetEnumerator()) {
        if ($item.Value) { $options += @($item.Key,$item.Value) }
    }
    if (!$KeepKolboo) {
        Write-KolProgress 'Setup will force-stop Kolboo if running. Unsaved recordings may be lost.'
    }
    if ($Force -and !$upgrade) {
        $setupStage = 'Shutdown'
        $installed.Previous = Stop-KolForManualSetup $installed
        if ($installed.Previous.windowOpen -and '--show' -notin $options) { $options += '--show' }
        $setupStage = 'Configure'
    }
    Write-KolProgress 'Applying settings and starting Kol...'
    try { $report = Invoke-KolCommand $installed.Path $options $Key }
    catch {
        Resume-Kol $installed $installed.Previous
        if ($_.Exception.Message -match 'Omit --key-stdin') { throw 'Your organization supplies the gateway key. Omit -Key and -PromptKey.' }
        if ($_.Exception.Message -match 'Use --key-stdin') { throw 'Use -Key or -PromptKey to save a key for this gateway.' }
        throw
    }
    if (!$report.restarted -or (!$KeepKolboo -and !$report.kolbooDisabled)) { throw 'Kol could not confirm setup.' }
    if ($saveReleaseUrl) {
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($releaseFile))
        [IO.File]::WriteAllText($releaseFile, $ReleaseUrl)
    }
    if ($manual.Count -and $MigrateStartupShortcut -and $report.startAtLogin -and $Startup -eq 'On') {
        $backup = Join-Path $env:LOCALAPPDATA ('Kol\Startup Backup\' + [guid]::NewGuid().ToString('N'))
        $null = New-Item -ItemType Directory -Path $backup -Force
        $confirmed = @(Get-KolStartupShortcut $directory)
        foreach ($link in $manual) {
            if ($link.FullName -in $confirmed.FullName) {
                Move-Item -LiteralPath $link.FullName -Destination $backup -ErrorAction Stop
            }
        }
        Write-KolProgress "Previous Kol shortcuts saved in $backup"
    }
    if ($Json) {
        [ordered]@{version=$installed.Version.ToString(); revision=$installed.Revision
                   installed=$upgrade; setup=$report} | ConvertTo-Json -Depth 5 -Compress
    } else {
        if ($report.import) {
            Write-KolProgress ("Imported {0} history items, {1} recordings and {2} spelling hints." -f
                [int]$report.entries,[int]$report.audioFiles,[int]$report.words)
            if ($report.skipped -or $report.unsupported -or $report.unsupportedAudio -or $report.missingAudio -or
                $report.invalidNames -or $report.expired -or $report.unsupportedProviders) {
                Write-Warning 'Some source items were unavailable or skipped. Originals remain in Kolboo. Review Import in Settings > Data & privacy.'
            }
        }
        if ($report.configWarning) {
            if ($report.pendingEnrollment) {
                Write-Warning "Kol is installed. Waiting for organization settings. $($report.configWarning) Kol will retry automatically."
            } else {
                Write-Warning "Kol is installed, but could not download organization settings. $($report.configWarning) Rerun this command when access is available."
            }
        }
        elseif ($report.organizationSync) {
            Write-KolProgress 'Organization settings connected. Manage updates in Settings > AI providers.'
            if ($report.diagnosticsEnabled) {
                Write-KolProgress 'Automatic diagnostics are on. Kol sends the configured organization account ID (system username or custom ID), error codes, times, version, OS and Kol shortcut and delivery details to your organization. Reports exclude transcripts, audio, clipboard contents and API keys. Turn off in Settings > Data & privacy or rerun with -Diagnostics Off.'
            } elseif ($installed.Version -ge [version]'4.2.19') {
                Write-KolProgress 'Automatic diagnostics are off. You can change this in Settings > Data & privacy.'
            }
        }
        elseif ($report.gateway) { Write-KolProgress 'AI gateway configured.' }
        if ($report.sharing) {
            Write-KolProgress 'Work health and usage sharing is on. Kol sends account ID if enabled, installation ID, version, setup health and aggregate work metrics. Turn it off in Dictation stats or rerun with -Sharing Off.'
        }
        if ($report.skippedTrust) { Write-Warning 'Kol uses system certificate trust. Install any required trusted certificates in Windows.' }
        if ($report.kolbooDisabled) { Write-KolProgress 'Kolboo is closed and its sign-in entry is disabled.' }
        if ($report.shortcutError) { Write-Warning $report.shortcutError }
        $label = $installed.Version.ToString()
        if ($installed.Revision -match '^[0-9a-f]{40}$') { $label += " ($($installed.Revision.Substring(0,7)))" }
        Write-KolProgress "Kol $label is running."
        if (!$report.onboarded -and !$report.configWarning) { Write-KolProgress 'Finish choosing a provider in the Kol window.' }
    }
} catch {
    $failure = $_
    try { Send-KolSetupFailure $failure } catch { Write-KolProgress 'Setup diagnostics could not be delivered.' }
    throw $failure
} finally {
    $Key = $null
    if ($locked) { $mutex.ReleaseMutex() }
    $mutex.Dispose()
}
