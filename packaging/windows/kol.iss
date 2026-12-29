[Setup]
AppId=app.kol.dictation
AppName=Kol
AppVersion={#KolVersion}
AppPublisher=Dovie Weinstock
VersionInfoVersion={#KolVersion}.0
DefaultDirName={autopf}\Kol
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog commandline
UsePreviousPrivileges=yes
DisableDirPage=auto
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
DisableProgramGroupPage=yes
DisableWelcomePage=no
WizardStyle=modern
UninstallDisplayIcon={app}\kol-desktop.exe
SetupIconFile={#KolIcon}
#ifdef KolSign
SignTool=kol
SignedUninstaller=yes
#endif
OutputDir={#KolOutput}
OutputBaseFilename=kol-{#KolVersion}-windows-x64
Compression=lzma2
SolidCompression=yes
CloseApplications=yes
RestartApplications=no

[InstallDelete]
; Retire only named components from previous Kol installations.
Type: files; Name: "{app}\transcribe.exe"; Check: IsKolUpgrade
Type: files; Name: "{app}\avcodec-61.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\avformat-61.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\avutil-59.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\swresample-5.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\swscale-8.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\D3Dcompiler_47.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\Qt6LabsQmlModels.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qml\Qt\labs\qmlmodels\labsmodelsplugin.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qml\Qt\labs\qmlmodels\plugins.qmltypes"; Check: IsKolUpgrade
Type: files; Name: "{app}\qml\Qt\labs\qmlmodels\qmldir"; Check: IsKolUpgrade
Type: files; Name: "{app}\qml\QtQuick\Controls\Windows\plugins.qmltypes"; Check: IsKolUpgrade
Type: files; Name: "{app}\qml\QtQuick\NativeStyle\qtquickcontrols2nativestyleplugin.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\generic\qtuiotouchplugin.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qmltooling\qmldbg_debugger.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qmltooling\qmldbg_inspector.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qmltooling\qmldbg_local.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qmltooling\qmldbg_messages.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qmltooling\qmldbg_native.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qmltooling\qmldbg_nativedebugger.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qmltooling\qmldbg_preview.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qmltooling\qmldbg_profiler.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qmltooling\qmldbg_quickeventreplay.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qmltooling\qmldbg_quickprofiler.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qmltooling\qmldbg_server.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\qmltooling\qmldbg_tcp.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\notices\Bun.md"; Check: IsKolUpgrade
Type: files; Name: "{app}\icuuc.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\vc_redist.x64.exe"; Check: IsKolUpgrade
Type: files; Name: "{app}\sqldrivers\qsqlibase.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\sqldrivers\qsqlmimer.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\sqldrivers\qsqloci.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\sqldrivers\qsqlodbc.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\sqldrivers\qsqlpsql.dll"; Check: IsKolUpgrade

[Tasks]
Name: "browserhost"; Description: "Register the native host for the optional Kol Chrome extension"; Flags: unchecked; Check: IsAdminInstallMode

[Files]
Source: "{#KolStage}\app.kol.rules.json"; DestDir: "{app}"; Flags: ignoreversion; Tasks: browserhost; Check: IsAdminInstallMode
Source: "{#KolStage}\*"; Excludes: "managed-update.ps1,app.kol.rules.json"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#KolStage}\managed-update.ps1"; DestDir: "{app}"; Flags: ignoreversion; Check: IsAdminInstallMode

[Registry]
Root: HKLM; Subkey: "Software\Google\Chrome\NativeMessagingHosts\app.kol.rules"; ValueType: string; ValueName: ""; ValueData: "{app}\app.kol.rules.json"; Flags: uninsdeletevalue uninsdeletekeyifempty; Tasks: browserhost; Check: IsAdminInstallMode
Root: HKLM; Subkey: "Software\Kol"; ValueType: string; ValueName: "InstallDir"; ValueData: "{app}"; Flags: uninsdeletevalue uninsdeletekeyifempty; Check: IsAdminInstallMode
Root: HKLM; Subkey: "Software\Kol"; ValueType: string; ValueName: "ConfigUrl"; ValueData: "{param:CONFIGURL|}"; Flags: uninsdeletevalue; Check: SetMachineConfig

[Icons]
Name: "{autoprograms}\Kol"; Filename: "{app}\kol-desktop.exe"; AppUserModelID: "app.kol.dictation"

[Run]
Filename: "{app}\kol-desktop.exe"; Description: "Open Kol"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; Never touch private history, wallet entries or user configuration.
Type: dirifempty; Name: "{app}"

[Code]
function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := IsAdminInstallMode and (PageID = wpSelectDir);
end;

function SetMachineConfig: Boolean;
begin
  Result := IsAdminInstallMode and (ExpandConstant('{param:CONFIGURL|}') <> '');
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Url: String;
begin
  Result := '';
  if IsAdminInstallMode and (CompareText(RemoveBackslashUnlessRoot(ExpandConstant('{app}')),
      ExpandConstant('{commonpf64}\Kol')) <> 0) then
    Result := 'Install Kol for all users in Program Files\Kol.';
  Url := ExpandConstant('{param:CONFIGURL|}');
  if (Url <> '') and ((not IsAdminInstallMode) or (Lowercase(Copy(Url, 1, 8)) <> 'https://')
     or (Length(Url) <= 8) or (Pos('@', Url) > 0) or (Pos('?', Url) > 0)
     or (Pos('#', Url) > 0) or (Pos(' ', Url) > 0)) then
    Result := 'CONFIGURL requires an all-users install and an HTTPS organization URL without credentials, query or fragment.';
end;

function IsKolUpgrade: Boolean;
begin
  Result := FileExists(ExpandConstant('{app}\kol-desktop.exe'))
    and FileExists(ExpandConstant('{app}\unins000.exe'));
end;

function IsKolGitLogin(Entry: String): Boolean;
var
  Delimiter: Integer;
  Arguments: String;
begin
  Delimiter := Pos('" ', Entry);
  Arguments := ' --hide --no-needs-console --command=usr\bin\bash.exe --login -c "exec \"$@\"" kol "'
    + ExpandConstant('{app}\kol-desktop.exe') + '" desktop';
  Result := (Delimiter > 2) and (Copy(Entry, 1, 1) = '"')
    and (CompareText(ExtractFileName(Copy(Entry, 2, Delimiter - 2)), 'git-bash.exe') = 0)
    and ((CompareText(Copy(Entry, Delimiter + 1, Length(Entry)), Arguments) = 0)
      or (CompareText(Copy(Entry, Delimiter + 1, Length(Entry)), Arguments + ' --tray') = 0));
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Entry: String;
begin
  if CurUninstallStep <> usUninstall then Exit;
  if RegQueryStringValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Kol', Entry)
    and (IsKolGitLogin(Entry)
      or (CompareText(Entry, '"' + ExpandConstant('{app}\kol-desktop.exe') + '" desktop') = 0)
      or (CompareText(Entry, '"' + ExpandConstant('{app}\kol-desktop.exe') + '" desktop --tray') = 0)
      or (CompareText(Entry, '"' + ExpandConstant('{app}\kol-desktop.exe') + '" desktop --tray --git-bash') = 0))
  then RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Kol');
end;
