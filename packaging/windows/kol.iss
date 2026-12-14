[Setup]
AppId=app.kol.dictation
AppName=Kol
AppVersion={#KolVersion}
AppPublisher=Dovie Weinstock
DefaultDirName={localappdata}\Programs\Kol
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
DisableProgramGroupPage=yes
DisableWelcomePage=no
WizardStyle=modern
UninstallDisplayIcon={app}\kol-desktop.exe
SetupIconFile={#KolIcon}
OutputDir={#KolOutput}
OutputBaseFilename=kol-{#KolVersion}-windows-x64
Compression=lzma2
SolidCompression=yes
CloseApplications=yes
RestartApplications=no

[Files]
Source: "{#KolStage}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\Kol"; Filename: "{app}\kol-desktop.exe"; AppUserModelID: "app.kol.dictation"

[Run]
Filename: "{app}\kol-desktop.exe"; Description: "Open Kol"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; Never touch private history, wallet entries or user configuration.
Type: dirifempty; Name: "{app}"

[Code]
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Entry: String;
begin
  if CurUninstallStep <> usUninstall then Exit;
  if RegQueryStringValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Kol', Entry)
    and (CompareText(Entry, '"' + ExpandConstant('{app}\kol-desktop.exe') + '" desktop --tray') = 0)
  then RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Kol');
end;
