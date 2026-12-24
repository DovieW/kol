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

[InstallDelete]
; Retire only named components from previous Kol installations.
Type: files; Name: "{app}\icuuc.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\vc_redist.x64.exe"; Check: IsKolUpgrade
Type: files; Name: "{app}\sqldrivers\qsqlibase.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\sqldrivers\qsqlmimer.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\sqldrivers\qsqloci.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\sqldrivers\qsqlodbc.dll"; Check: IsKolUpgrade
Type: files; Name: "{app}\sqldrivers\qsqlpsql.dll"; Check: IsKolUpgrade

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
