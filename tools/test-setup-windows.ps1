# Run only on a disposable machine. Exercise the shipped CLI and unmodified
# PowerShell bootstrap with a synthetic wallet entry and a real Inno install.
$ErrorActionPreference = 'Stop'
if ($env:RUNNER_ENVIRONMENT -ne 'github-hosted' -or !$env:RUNNER_TEMP -or $env:OS -ne 'Windows_NT') {
    throw 'This check requires a fresh GitHub-hosted Windows runner.'
}
& (Join-Path $PSScriptRoot 'test-bootstrap-cache.ps1')
$repoManifest = Get-Content package.json -Raw | ConvertFrom-Json
$filename = "kol-$($repoManifest.version)-windows-x64.exe"
$asset = (Resolve-Path "dist\$filename").Path
$hash = (Get-FileHash -LiteralPath $asset).Hash
$bootstrap = [scriptblock]::Create((Get-Content -Raw install.ps1))
$installPath = Join-Path $env:LOCALAPPDATA 'Programs\Kol'
# The dot-sourced installer binds its -Cli preference in the caller's scope.
$testKolExe = Join-Path $installPath 'kol.exe'
$old = Join-Path $env:APPDATA 'com.kolboo.app'
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$env:KOL_HOME = Join-Path $env:RUNNER_TEMP ('Managed Kol ' + [guid]::NewGuid().ToString('N'))
$settings = Join-Path $env:KOL_HOME 'settings.json'
$env:TRANSCRIBE_STATE_DIR = Join-Path $env:KOL_HOME 'workbench'
if (!(Test-Path $run)) { $null = New-Item -Path $run }
if ((Test-Path $installPath) -or (Test-Path $old) -or (Get-ItemProperty $run).Kolboo -or
    (Get-ItemProperty $run).KolbooOther -or (Get-ItemProperty $run).Kol) {
    throw 'Existing user installation. Refusing the managed setup test.'
}
$fixture = [guid]::NewGuid().ToString('N')
$flags = @{InstallScope='User'; Cli='On'; Gateway="https://$fixture.example.invalid/v1"; Speech='team-voice'; TextModel='team-text'
           Organization='Team A'; Name='Team Gateway'; Cleanup='On'; WaitSeconds=0; Json=$true}
$login = '"C:\Program Files\Kolboo\Kolboo.exe" '
$testKey = 'fixture-' + [guid]::NewGuid().ToString('N')
$script:stableChecks = 0
$downloaded = [Collections.Generic.List[string]]::new()
# Use the actual installer with deterministic metadata and offline downloads.
$fixtureZip = Join-Path $env:RUNNER_TEMP "$fixture.zip"
$revision = $env:GITHUB_SHA
$stableBase = 'https://github.com/DovieW/kol/releases'
$api = 'https://api.github.com/repos/DovieW/kol/actions'
function Invoke-RestMethod {
    param([string]$Uri,[switch]$UseBasicParsing,[int]$TimeoutSec)
    if ($Uri -eq "$api/workflows/ci.yml/runs?branch=master&event=push&status=success&per_page=1") {
        return @{workflow_runs=@(@{head_repository=@{full_name='DovieW/kol'}; head_branch='master'
                    event='push'; conclusion='success'; path='.github/workflows/ci.yml'; head_sha=$revision; id=123})}
    }
    if ($Uri -eq "$api/runs/123/artifacts") {
        return @{artifacts=@(@{name='kol-windows-2025'; expired=$false; digest="sha256:$archiveHash"})}
    }
    if ($Uri -eq "https://raw.githubusercontent.com/DovieW/kol/$revision/package.json") {
        return @{version=$repoManifest.version}
    }
    if ($Uri -ne "$stableBase/latest/download/SHA256SUMS") { throw 'Unexpected metadata URL' }
    $script:stableChecks++
    return "$hash  $filename`n$hash  install.ps1`n"
}
function Invoke-WebRequest {
    param([string]$Uri,[switch]$UseBasicParsing,[int]$TimeoutSec,[string]$OutFile)
    if ($Uri -eq 'https://nightly.link/DovieW/kol/actions/runs/123/kol-windows-2025.zip') {
        $downloaded.Add($Uri)
        Copy-Item -LiteralPath $fixtureZip -Destination $OutFile
        return
    }
    if ($Uri -ne "$stableBase/download/v$($repoManifest.version)/$filename") {
        throw 'Unexpected installer URL'
    }
    $downloaded.Add($Uri)
    Copy-Item -LiteralPath $asset -Destination $OutFile
    if ($script:openDuringDownload) {
        & $testKolExe desktop | Out-Null
        $limit = [DateTime]::UtcNow.AddSeconds(15)
        do {
            Start-Sleep -Milliseconds 200
            $opened = (& $testKolExe recording status --json | ConvertFrom-Json).data.windowOpen
        } until ($opened -or [DateTime]::UtcNow -gt $limit)
        if (!$opened) { throw 'Failed to simulate a window opening during download' }
    }
}
function Assert-KolLauncher([int]$TrayPid, [bool]$ViaGit) {
    $process = Get-CimInstance Win32_Process -Filter "ProcessId=$TrayPid"
    if ($process.Name -ne 'kol-desktop.exe') { throw 'Expected the resident tray process' }
    $parent = Get-CimInstance Win32_Process -Filter "ProcessId=$($process.ParentProcessId)"
    Write-Host "Tray via Git Bash expected=$ViaGit, parent=$($parent.Name)"
    if (($parent.Name -in 'bash.exe','git-bash.exe') -ne $ViaGit) {
        throw 'Wrong launch chain for the running tray'
    }
}
# Real window and process lifetime, no microphone or third-party data.
function Start-KolbooFixture {
    $binary = Join-Path $old 'kolboo.exe'
    Add-Type -OutputAssembly $binary -OutputType WindowsApplication -ReferencedAssemblies System.Windows.Forms,System.Drawing -TypeDefinition @'
using System;
using System.Windows.Forms;
public static class TestResident {
    [STAThread] public static void Main() {
        var timer = new Timer { Interval = 90000 };
        timer.Tick += (s, e) => Application.Exit();
        timer.Start();
        Application.Run(new Form { Text = "Fixture", WindowState = FormWindowState.Minimized });
    }
}
'@
    $p = Start-Process $binary -PassThru
    if (!$p.WaitForInputIdle(8000)) { throw 'Kolboo fixture did not start' }
    $null = New-Item -ItemType Directory (Join-Path $old 'diagnostics')
    return $p
}
function Write-KolbooPhase([string]$Phase) {
    $record = @{pid=$resident.Id; phase=$Phase; clean_shutdown=$false
                started_ms=([DateTimeOffset]$resident.StartTime).ToUnixTimeMilliseconds()
                updated_ms=[DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()}
    Set-Content -LiteralPath (Join-Path $old 'diagnostics\state.json') -Encoding ASCII -Value ($record | ConvertTo-Json)
}
$resident = $null
$providerId = $null
try {
    Compress-Archive -LiteralPath $asset -DestinationPath $fixtureZip -CompressionLevel NoCompression
    $archiveHash = (Get-FileHash -LiteralPath $fixtureZip).Hash.ToLowerInvariant()
    $null = New-Item -ItemType Directory $old
    Set-Content -LiteralPath (Join-Path $old 'settings.json') -Encoding ASCII -Value @'
{"theme":"dark","stt_language":"yi","stt_vocabulary":{"entries":[{"term":"Hello"}]},
 "proxy_settings":{"mode":"manual","manual":{"proxy_url":"http://proxy.invalid:3128","no_proxy":"localhost,.example.invalid"}},
 "custom_providers":[{"id":"custom_old","name":"Old","base_url":"https://old.invalid","stt_models":["old-voice"]}],
 "openai_api_key":"old-secret-never-import","stt_provider":"groq","stt_model":"whisper-large-v3","stt_use_managed_inference":false}
'@
    Set-Content -LiteralPath (Join-Path $old 'history.json') -Encoding ASCII -Value @'
{"entries":[{"id":"1","text":"Fixture message","timestamp":"2025-06-01T12:34:56Z"}]}
'@
    Set-ItemProperty -Path $run -Name Kolboo -Value $login
    Set-ItemProperty -Path $run -Name KolbooOther -Value 'untouched'
    # Exercise the public default on a release tag and the preview archive on branches.
    $channel = @{}
    $expected = "$stableBase/download/v$($repoManifest.version)/$filename"
    if ($env:GITHUB_REF_TYPE -eq 'branch') {
        $channel.Preview = $true
        $expected = 'https://nightly.link/DovieW/kol/actions/runs/123/kol-windows-2025.zip'
    }
    Write-Host "Testing Windows installation from $expected with a disposable gateway key"
    $raw = & $bootstrap @flags @channel -Key $testKey -ShowWindow Tray
    $result = $raw | ConvertFrom-Json
    if (!$result.installed -or $result.revision -ne $revision -or !$result.setup.keySaved -or
        $result.setup.entries -ne 1 -or !$result.setup.kolbooDisabled -or
        !$result.setup.restarted -or !($result.setup.pid -gt 0) -or $downloaded.Count -ne 1 -or
        $downloaded[0] -cne $expected) { throw 'Incomplete initial install or incorrect distribution channel' }
    $first = $result.setup.pid
    $config = Get-Content -Raw -LiteralPath $settings
    $prefs = $config | ConvertFrom-Json
    $providerId = $prefs.provider
    if ($config.Contains($testKey) -or $config.Contains('old-secret-never-import') -or $raw.Contains($testKey) -or
        $raw.Contains('Fixture message') -or $config.Contains('old.invalid')) { throw 'Unexpected data in settings or report' }
    if ($prefs.showAtLogin -or !$prefs.closeToTray -or !$prefs.onboarded -or $prefs.language -ne 'yi' -or $prefs.theme -ne 'dark' -or !$prefs.startAtLogin -or
        $prefs.customProviders.Count -ne 1 -or $prefs.customProviders[0].litellm.identity -ne 'username' -or
        $prefs.customProviders[0].litellm.organization -ne 'Team A' -or $prefs.customProviders[0].name -ne 'Team Gateway' -or
        $prefs.model -ne 'team-voice' -or !$prefs.cleanup -or $prefs.cleanupModel -ne 'team-text' -or
        $prefs.networkProxy.url -ne 'http://proxy.invalid:3128' -or $prefs.networkProxy.bypass -ne 'localhost,.example.invalid' -or
        $providerId -ne $prefs.cleanupProvider) { throw 'Gateway settings did not win over imported preferences' }
    $startup = Get-ItemProperty $run
    if ($startup.Kolboo -or $startup.KolbooOther -ne 'untouched' -or
        $startup.Kol -ne ('"' + (Join-Path $installPath 'kol-desktop.exe') + '" desktop --tray')) { throw 'Unexpected login registration' }

    # Reject a corrupt package before touching the running desktop or registration.
    Set-ItemProperty -Path $run -Name Kolboo -Value $login
    $bad = $false
    try { & $bootstrap @flags -Installer $asset -Sha256 ('0' * 64) }
    catch { if ($_.Exception.Message -notmatch 'checksum') { throw }; $bad = $true }
    if (!$bad -or !(Get-Process -Id $first) -or !(Get-ItemProperty $run).Kolboo) { throw 'Checksum mismatch had side effects' }

    # No key supplied. Requires an actual read-back from Windows Credential Manager.
    Write-Host 'Checking a repeat run with the stored key'
    $stableBase = 'https://mirror.invalid/kol/releases'
    $again = & $bootstrap @flags -ReleaseUrl "$stableBase/" | ConvertFrom-Json
    if ($again.installed -or $downloaded.Count -ne 1 -or $again.setup.changed -or $again.setup.import -or
        !$again.setup.restarted -or $again.setup.pid -eq $first -or (Get-ItemProperty $run).Kolboo) { throw 'Repeat changed settings or failed to restart' }
    if ((Get-Content -Raw -LiteralPath $settings) -cne $config) { throw 'Repeat overwrote preferences' }
    $null = Get-Process -Id $again.setup.pid
    $updateState = & $testKolExe update status --json | ConvertFrom-Json
    if (!$updateState.ok -or $updateState.data.source.host -ne 'mirror.invalid' -or
        $updateState.data.source.stable) { throw 'The default status must show only the stable mirror hostname' }
    $reset = & $testKolExe update source --reset --apply --confirm --json | ConvertFrom-Json
    $mirror = & $testKolExe update source --url "$stableBase/" --apply --confirm --content --json | ConvertFrom-Json
    if (!$reset.ok -or $reset.data.host -ne 'github.com' -or $mirror.data.stable -cne $stableBase) {
        throw 'The CLI and the bundled updater must share the same Windows release source'
    }
    # Load the installed helper in a local scope. Exercise the real stable
    # lookup once at the current version, then simulate an older version
    # without substituting any of the download, stop or install code.
    function Test-TrayUpdate([bool]$ViaGit, [bool]$Restore=$false) {
        $helper = Join-Path $installPath 'install.ps1'
        if ((Get-FileHash $helper).Hash -ne (Get-FileHash ./install.ps1).Hash) { throw 'Wrong bundled helper' }
        $trayId = (Get-Process -Name kol-desktop).Id
        $config = Get-Content -Raw -LiteralPath $settings
        $startCount = $downloaded.Count
        $checks = $script:stableChecks
        . ([scriptblock]::Create((Get-Content -LiteralPath $helper -Raw))) -AutoUpdatePid $trayId
        if ($script:stableChecks -ne ($checks + 1) -or $downloaded.Count -ne $startCount -or !(Get-Process -Id $trayId)) {
            throw 'Current release should check once and leave the tray running'
        }
        $installed = Get-KolInstalled
        $receipt = Read-KolReceipt 'current'
        if (!$receipt -or $receipt.ExpectedRevision -cne $installed.Revision -or
            $receipt.Version -ne $installed.Version -or $receipt.Hash -ne $hash) {
            throw 'The installed package did not produce a verified restore receipt'
        }
        if ($Restore) {
            # Exercise the real local restore path with our own fixture and a simulated newer build.
            $root = Get-KolRestoreDirectory
            Copy-Item -LiteralPath "$root\current.json" -Destination "$root\previous.json" -Force
            $Rollback = $true
            $installed.Version = [version]'99.1.0'
        } else {
            $installed.Version = [version]'0.0.1'
        }
        if ([bool]$kolCliShell -ne $ViaGit) { throw 'Wrong CLI launcher for the saved method' }
        $cachedInstaller = Join-Path $env:LOCALAPPDATA "Kol\InstallerCache\$filename"
        if ($script:openDuringDownload) {
            # Force a cache miss to exercise the window-opening race.
            Remove-Item -LiteralPath $cachedInstaller
        }
        # A branch preview caches a ZIP, so its first stable EXE still needs a download.
        $expectedDownloads = $startCount + [int](!(Test-Path -LiteralPath $cachedInstaller))
        if ($Restore) { $expectedDownloads = $startCount }
        Update-KolInTray $installed
        if ($Restore) {
            if ($script:stableChecks -ne ($checks + 1) -or !(Read-KolReceipt 'current')) {
                throw 'Rollback must use the verified local copy and work offline'
            }
            Remove-Item -LiteralPath "$root\previous.json"
        }
        if ($script:openDuringDownload) {
            if ($downloaded.Count -ne ($startCount + 1) -or !(Get-Process -Id $trayId) -or
                !(& $testKolExe recording status --json | ConvertFrom-Json).data.windowOpen) {
                throw 'A window opened during download should defer the update without stopping Kol'
            }
            return
        }
        if ($downloaded.Count -ne $expectedDownloads -or (Get-Process -Id $trayId -ErrorAction SilentlyContinue)) {
            throw 'Tray did not replace the older installation'
        }
        $limit = [DateTime]::UtcNow.AddSeconds(15)
        do {
            Start-Sleep -Milliseconds 200
            $state = (& $testKolExe recording status --json | ConvertFrom-Json).data
        } until ($state.state -ne 'Offline' -or [DateTime]::UtcNow -gt $limit)
        if ($state.state -ne 'Idle' -or $state.windowOpen -or
            (Get-Content -Raw -LiteralPath $settings) -cne $config) {
            throw 'Automatic update did not restore the tray and preserve configuration'
        }
        Assert-KolLauncher (Get-Process -Name kol-desktop).Id $ViaGit
    }
    Test-TrayUpdate $false
    Test-TrayUpdate $false $true
    # Exercise the normal upgrade and key rotation paths even with an identical version.
    Write-Host 'Updating an open installation'
    $script:openDuringDownload = $true
    try { Test-TrayUpdate $false }
    finally { $script:openDuringDownload = $false }
    $currentTray = (Get-Process -Name kol-desktop).Id
    $upgrade = & $bootstrap @flags -Installer $asset -Sha256 $hash -Key ($testKey+'v2') | ConvertFrom-Json
    if (!$upgrade.installed -or !$upgrade.setup.keySaved -or !$upgrade.setup.restarted -or $upgrade.setup.pid -eq $currentTray) {
        throw 'Pinned upgrade did not restart or rotate its key'
    }
    if (!(& $testKolExe recording status --json | ConvertFrom-Json).data.windowOpen) { throw 'Update lost the open window' }
    $rows = & $testKolExe history list --json | ConvertFrom-Json
    if ($rows.data.Count -ne 1) { throw 'Repeated migration duplicated entries' }
    Set-ItemProperty -Path $run -Name Kolboo -Value $login
    Write-Host 'Checking explicit opt-out and forced shutdown during a Kolboo recording'
    $resident = Start-KolbooFixture
    Write-KolbooPhase recording
    $kept = & $bootstrap -KeepKolboo -Import None -Startup Off -NetworkProxy Direct -Json | ConvertFrom-Json
    if (!(Get-ItemProperty $run).Kolboo -or (Get-ItemProperty $run).Kol -or $kept.setup.startAtLogin -or
        $kept.setup.networkProxy -ne 'direct') {
        throw 'Explicit startup overrides were ignored'
    }
    if ($resident.HasExited) { throw '-KeepKolboo interrupted the running fixture' }
    $closed = & $bootstrap @flags | ConvertFrom-Json
    if (!$closed.setup.kolbooDisabled -or !$resident.WaitForExit(2000) -or
        $resident.ExitCode -ne 1 -or (Get-ItemProperty $run).Kolboo) {
        throw 'Setup did not force-stop recording Kolboo and disable its sign-in entry'
    }
    Write-Host 'Testing Native and Git Bash first launch, registration and manual shortcut migration'
    $startupDir = [Environment]::GetFolderPath('Startup')
    $null = New-Item -ItemType Directory -Path $startupDir -Force
    $manual = Join-Path $startupDir "Kol fixture $fixture.lnk"
    $unrelated = Join-Path $startupDir "Unrelated fixture $fixture.lnk"
    $relative = Join-Path $startupDir "Relative fixture $fixture.lnk"
    $elsewhere = Join-Path $startupDir "Other folder $fixture.lnk"
    $shell = New-Object -ComObject WScript.Shell
    $bash = Join-Path $env:ProgramFiles 'Git\bin\bash.exe'
    $launcher = Join-Path $env:ProgramFiles 'Git\git-bash.exe'
    if (!(Test-Path -LiteralPath $bash)) { throw 'Windows test requires Git for Windows' }
    foreach ($path in $manual,$unrelated,$relative,$elsewhere) {
        $link = $shell.CreateShortcut($path)
        $link.TargetPath = $bash
        $link.WorkingDirectory = if ($path -eq $elsewhere) { $env:RUNNER_TEMP } else { $installPath }
        $link.Arguments = if ($path -eq $manual) { '-lc "' + $testKolExe + ' desktop --tray"' }
                          elseif ($path -eq $unrelated) { '-lc "./kol-desktop.exe desktop --tray && pwd"' }
                          else { '-lc "exec ./kol-desktop.exe desktop --tray"' }
        $link.Save()
    }
    $refused = $false
    try { & $bootstrap -Startup On -StartupMethod GitBash -Import None -Json }
    catch { if ($_.Exception.Message -notmatch 'MigrateStartupShortcut') { throw }; $refused = $true }
    if (!$refused -or !(Test-Path $manual) -or !(Test-Path $relative) -or (Get-ItemProperty $run).Kol) {
        throw 'Shortcut replaced without confirmation'
    }
    $gitOptions = @{Startup='On'; StartupMethod='GitBash'; Import='None'; KeepKolboo=$true; Json=$true}
    $gitResult = & $bootstrap @gitOptions -MigrateStartupShortcut | ConvertFrom-Json
    $gitArgs = '--hide --no-needs-console --command=usr\bin\bash.exe --login -c "exec \"$@\"" kol "' +
               (Join-Path $installPath 'kol-desktop.exe') + '" desktop --tray'
    $gitEntry = '"' + $launcher + '" ' + $gitArgs
    $backups = @(Get-ChildItem -LiteralPath (Join-Path $env:LOCALAPPDATA 'Kol\Startup Backup') -File -Recurse -Filter "*$fixture.lnk")
    if ($gitResult.setup.startupMethod -ne 'gitbash' -or !(Get-Process -Id $gitResult.setup.pid) -or
        (Get-ItemProperty $run).Kol -ne $gitEntry -or (Test-Path $manual) -or !(Test-Path $unrelated) -or
        (Test-Path $relative) -or !(Test-Path $elsewhere) -or $backups.Count -ne 2) {
        throw 'Failed Git Bash launch, shortcut migration or registration'
    }
    Assert-KolLauncher $gitResult.setup.pid $true
    $repeat = & $bootstrap -Import None -KeepKolboo -Json | ConvertFrom-Json
    if ($repeat.setup.startupMethod -ne 'gitbash' -or (Get-ItemProperty $run).Kol -ne $gitEntry) {
        throw 'Rerun lost Git Bash'
    }
    & $testKolExe setup --stop --json | Out-Null
    Start-Process -FilePath $launcher -ArgumentList $gitArgs
    $limit = [DateTime]::UtcNow.AddSeconds(18)
    do {
        Start-Sleep -Milliseconds 250
        $state = (& $testKolExe recording status --json | ConvertFrom-Json).data
    } until ($state.state -ne 'Offline' -or [DateTime]::UtcNow -gt $limit)
    if ($state.state -ne 'Idle' -or $state.windowOpen -or @(Get-Process -Name kol-desktop).Count -ne 1) {
        throw 'Git Bash login did not produce a single tray'
    }
    Assert-KolLauncher (Get-Process -Name kol-desktop).Id $true
    $off = & $bootstrap -Startup Off -Import None -KeepKolboo -Json | ConvertFrom-Json
    if ($off.setup.startupMethod -ne 'gitbash' -or (Get-ItemProperty $run).Kol) { throw 'Disable lost the method' }
    Test-TrayUpdate $true
    if ((Get-ItemProperty $run).Kol) { throw 'Tray update turned startup back on' }
    $native = & $bootstrap -Startup On -StartupMethod Native -Import None -KeepKolboo -Json | ConvertFrom-Json
    if ($native.setup.startupMethod -ne 'native' -or (Get-ItemProperty $run).Kol -ne $startup.Kol) { throw 'Native switch failed' }
    & $testKolExe setup --stop --json | Out-Null
    if ($LASTEXITCODE) { throw 'Could not stop Kol for same-version startup test' }
    $visible = & $bootstrap -ShowWindow Always -UpdateOnStartup Off -CloseToTray Off -Import None -KeepKolboo -Json | ConvertFrom-Json
    if ($visible.installed -or !$visible.setup.restarted -or $visible.setup.updateOnStartup -or !$visible.setup.showAtLogin -or $visible.setup.closeToTray -or
        (Get-ItemProperty $run).Kol -ne ($startup.Kol -replace ' --tray$', '') -or
        !(& $testKolExe recording status --json | ConvertFrom-Json).data.windowOpen) { throw 'Visible startup failed' }
    Write-Host 'Checking work provider enrollment, isolated keys and a gateway move'
    $configRoot = Join-Path $env:KOL_HOME 'organization'
    $null = New-Item -ItemType Directory "$configRoot\v1" -Force
    $configFile = "$configRoot\v1\config"
    $config = @{version=1;features=@{featureCli=$true;featureMeetings=$false};name='Fixture';gateway=$flags.Gateway;speech=@('one','two');cleanup=@('clean')}
    $config | ConvertTo-Json -Compress | Set-Content -Encoding Ascii $configFile
    $service = Start-Job -ArgumentList $configRoot -ScriptBlock {
        param($directory)
        $listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
        $listener.Start()
        [IO.File]::WriteAllText("$directory\port", [string]$listener.LocalEndpoint.Port)
        try {
            while ($true) {
                $client = $listener.AcceptTcpClient()
                try {
                    $stream = $client.GetStream()
                    $reader = [IO.StreamReader]::new($stream)
                    if ($reader.ReadLine() -notmatch '^GET /v1/config HTTP/') { throw 'Wrong config request' }
                    while ($line = $reader.ReadLine()) {
                        if ($line -match '^(Authorization|Cookie|x-litellm-.*):') { throw 'Unexpected credential' }
                    }
                    $body = [IO.File]::ReadAllText("$directory\v1\config")
                    $response = [Text.Encoding]::ASCII.GetBytes("HTTP/1.1 200 OK`r`nContent-Type: application/json`r`nConnection: close`r`n`r`n$body")
                    if ($body -eq 'denied') {
                        $response = [Text.Encoding]::ASCII.GetBytes("HTTP/1.1 403 Forbidden`r`nConnection: close`r`n`r`n")
                    }
                    $stream.Write($response, 0, $response.Length)
                } finally { $client.Dispose() }
            }
        } finally { $listener.Stop() }
    }
    $limit = [DateTime]::UtcNow.AddSeconds(15)
    while (!(Test-Path "$configRoot\port") -and [DateTime]::UtcNow -lt $limit) { Start-Sleep -Milliseconds 100 }
    $configUrl = 'http://127.0.0.1:' + (Get-Content -Raw "$configRoot\port")
    $workOptions = @{Cli='On'; ConfigUrl=$configUrl;Org='staff';Import='None';KeepKolboo=$true;NetworkProxy='direct';Json=$true}
    Write-Host 'Checking denied first enrollment and retry from the saved wallet entry'
    [IO.File]::WriteAllText($configFile, 'denied')
    $beforeWork = Get-Content -Raw $settings | ConvertFrom-Json
    $queued = & $bootstrap @workOptions -Key ($testKey + 'work') | ConvertFrom-Json
    $waiting = Get-Content -Raw $settings | ConvertFrom-Json
    if (!$queued.setup.restarted -or !$queued.setup.pendingEnrollment -or
        $waiting.pendingEnrollment.url -ne "$configUrl/v1/config" -or
        $waiting.provider -ne $beforeWork.provider -or $waiting.model -ne $beforeWork.model -or
        $waiting.customProviders.Count -ne $beforeWork.customProviders.Count -or
        (Get-Content -Raw $settings).Contains($testKey)) { throw 'Pending work setup lost existing preferences' }
    $config | ConvertTo-Json -Compress | Set-Content -Encoding Ascii $configFile
    if ($waiting.featureCli) { throw 'The CLI must stay disabled while initial enrollment is pending' }
    $recovered = & $bootstrap @workOptions | ConvertFrom-Json
    $ready = Get-Content -Raw $settings | ConvertFrom-Json
    if (!$recovered.setup.organizationSync -or !$ready.featureCli -or
        $ready.pendingEnrollment -or $ready.model -ne 'one' -or $providerId -notin $ready.customProviders.id) {
        throw 'Work enrollment did not recover from the saved wallet entry'
    }
    $enrollment = & $bootstrap @workOptions -Key ($testKey + 'work') | ConvertFrom-Json
    $prefs = Get-Content -Raw $settings | ConvertFrom-Json
    $workId = $prefs.provider
    $work = @($prefs.customProviders | Where-Object id -eq $workId)
    if (!$enrollment.setup.organizationSync -or $workId -notmatch '^custom-work-[a-f0-9]{32}$' -or
        $work.Count -ne 1 -or $work[0].litellm.organization -ne 'staff' -or $prefs.model -ne 'one' -or
        $providerId -notin $prefs.customProviders.id -or (Get-Content -Raw $settings).Contains($testKey)) {
        throw 'Work enrollment failed'
    }
    $config.gateway = 'https://next.example.invalid/v1'
    $config.speech = @('next')
    $config | ConvertTo-Json -Compress | Set-Content -Encoding Ascii $configFile
    $repeat = & $bootstrap @workOptions | ConvertFrom-Json
    $prefs = Get-Content -Raw $settings | ConvertFrom-Json
    $workStatus = & $testKolExe organization status --json | ConvertFrom-Json
    if (!$repeat.setup.restarted -or !$workStatus.data.enabled -or $prefs.model -ne 'next' -or
        $prefs.provider -ne $workId -or ($prefs.customProviders | Where-Object id -eq $workId).base -ne $config.gateway) {
        throw 'Gateway move lost the managed provider or key'
    }
    [IO.File]::WriteAllText($configFile, 'denied')
    $offline = & $bootstrap @workOptions | ConvertFrom-Json
    $prefs = Get-Content -Raw $settings | ConvertFrom-Json
    if (!$offline.setup.restarted -or $offline.setup.configWarning -notlike 'Organization access denied*' -or
        $offline.setup.organizationSync -or $prefs.provider -ne $workId -or $prefs.model -ne 'next') {
        throw 'Denied config download must preserve the provider and finish local setup with a warning'
    }
    $config['gatewayKey'] = $testKey + 'managed'
    $config | ConvertTo-Json -Compress | Set-Content -Encoding Ascii $configFile
    $provision = & $bootstrap @workOptions | ConvertFrom-Json
    $prefs = Get-Content -Raw $settings | ConvertFrom-Json
    $work = $prefs.customProviders | Where-Object id -eq $workId
    if (!$provision.setup.managedKey -or !$provision.setup.restarted -or !$work.work.managedKey -or
        $work.litellm.organization -ne 'staff' -or $work.litellm.identity -ne 'username' -or
        (Get-Content -Raw $settings).Contains($testKey) -or ($provision | ConvertTo-Json -Depth 8).Contains($testKey)) {
        throw 'Managed key enrollment failed'
    }
    $config['gatewayKey'] = $testKey + 'rotated'
    $config | ConvertTo-Json -Compress | Set-Content -Encoding Ascii $configFile
    $sync = & $testKolExe organization refresh --json | ConvertFrom-Json
    if (!$sync.ok -or !$sync.data.managedKey -or (Get-Content -Raw $settings).Contains($testKey)) {
        throw 'Managed key refresh failed'
    }
    Write-Host 'Managed Windows installation, credentials, repeat, upgrade and startup overrides passed.'
} finally {
    if ($service) { Remove-Job -Job $service -Force }
    if ($workId -match '^custom-work-[0-9a-f]{32}$') {
        & cmdkey.exe "/delete:transcribe-cli/$workId" | Out-Null
    }
    if ($unrelated) { Remove-Item -LiteralPath $unrelated -ErrorAction SilentlyContinue }
    if ($manual) { Remove-Item -LiteralPath $manual -ErrorAction SilentlyContinue }
    if ($relative) { Remove-Item -LiteralPath $relative -ErrorAction SilentlyContinue }
    if ($elsewhere) { Remove-Item -LiteralPath $elsewhere -ErrorAction SilentlyContinue }
    if ($backups) { $backups | Remove-Item -ErrorAction SilentlyContinue }
    if ($resident -and !$resident.HasExited) {
        $null = $resident.CloseMainWindow()
        $null = $resident.WaitForExit(3000)
    }
    if (Test-Path -LiteralPath $testKolExe) {
        & $testKolExe setup --stop --json | Out-Null
        if ($LASTEXITCODE -ne 0) { throw 'Could not stop test Kol' }
    }
    if ($providerId -match '^custom-[0-9a-f]{32}$') {
        & cmdkey.exe "/delete:transcribe-cli/$providerId" | Out-Null
    }
    Remove-ItemProperty -Path $run -Name Kolboo,KolbooOther -ErrorAction SilentlyContinue
    $unins = Join-Path $installPath 'unins000.exe'
    if (Test-Path $unins) {
        $p = Start-Process -FilePath $unins -ArgumentList '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART' -Wait -PassThru
        if ($p.ExitCode -ne 0) { throw 'Could not remove test installation' }
    }
    Remove-Item -Recurse -Force -LiteralPath $old,$env:KOL_HOME,$fixtureZip -ErrorAction SilentlyContinue
}
