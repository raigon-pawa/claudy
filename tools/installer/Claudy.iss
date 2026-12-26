; The installer. tools\Build-ClaudyInstaller.ps1 compiles it and passes in the defines below.
;
; It installs for the current user only and needs no administrator rights. Settings are in
; %LOCALAPPDATA%\Claudy, so neither an update nor an uninstall touches them.

#ifndef AppDir
  #error Run tools\Build-ClaudyInstaller.ps1 instead of compiling this file directly.
#endif

#define AppExe "Claudy.exe"
#define Repository "https://github.com/raigon-pawa/claudy"

[Setup]
; Identifies the installed app to later versions. Never change it.
AppId={{6E0B8C57-0F0C-4B0E-9E0B-5B4F7E6C1D29}
AppName=Claudy
AppVersion={#Version}
AppVerName=Claudy {#Version}
AppPublisher=Claudy contributors
AppPublisherURL={#Repository}
AppSupportURL={#Repository}/issues
AppUpdatesURL={#Repository}/releases
VersionInfoVersion={#Version}
VersionInfoDescription=Claudy Setup
MinVersion=10.0.19041
#if Platform == "ARM64"
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
#else
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
#endif
PrivilegesRequired=lowest
DefaultDirName={autopf}\Claudy
DisableProgramGroupPage=yes
ChangesEnvironment=yes
; Closing a terminal ends what runs in it, so Setup never does that. See PrepareToInstall.
CloseApplications=no
RestartApplications=no
; The same pictures in light and dark mode.
WizardImageFile=wizard.png
WizardImageFileDynamicDark=wizard.png
WizardSmallImageFile={#Root}\res\terminal\images-Dev\Square44x44Logo.targetsize-256_altform-unplated.png
WizardSmallImageFileDynamicDark={#Root}\res\terminal\images-Dev\Square44x44Logo.targetsize-256_altform-unplated.png
SetupIconFile={#Root}\res\terminal\images-Dev\terminal.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName=Claudy
WizardStyle=modern dynamic
Compression=lzma2/max
SolidCompression=yes
OutputDir={#OutputDir}
OutputBaseFilename=Claudy-Setup-{#Platform}

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "path"; Description: "Add the ""claudy"" command to PATH"
Name: "contextmenu"; Description: "Add ""Open in Claudy"" to the right-click menu of folders"
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
; Without the .portable file, settings go to the user's profile instead of the app's folder.
Source: "{#AppDir}\*"; DestDir: "{app}"; Excludes: "\.portable"; Flags: ignoreversion recursesubdirs

[InstallDelete]
Type: files; Name: "{autodesktop}\Claudy.lnk"; Tasks: not desktopicon

[Icons]
; The ID is the one that the app sets for itself. It keeps a pinned icon and its windows together.
Name: "{autoprograms}\Claudy"; Filename: "{app}\{#AppExe}"; WorkingDir: "{%USERPROFILE}"; AppUserModelID: "Claudy.Terminal"
Name: "{autodesktop}\Claudy"; Filename: "{app}\{#AppExe}"; WorkingDir: "{%USERPROFILE}"; AppUserModelID: "Claudy.Terminal"; Tasks: desktopicon

[Registry]
; Win+R, claudy
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\claudy.exe"; ValueType: string; ValueData: "{app}\{#AppExe}"; Flags: uninsdeletekey
; Explorer's menus: on a folder, on the background of an open folder, and on a drive.
#sub ContextMenu
  #define Key "Software\Classes\" + Parent + "\shell\Claudy"
Root: HKCU; Subkey: "{#Key}"; Flags: deletekey; Tasks: not contextmenu
Root: HKCU; Subkey: "{#Key}"; ValueType: string; ValueData: "Open in Claud&y"; Flags: uninsdeletekey; Tasks: contextmenu
Root: HKCU; Subkey: "{#Key}"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\{#AppExe}"; Tasks: contextmenu
Root: HKCU; Subkey: "{#Key}\command"; ValueType: string; ValueData: """{app}\bin\claudy.exe"" --here ""%V"""; Tasks: contextmenu
#endsub
#define Parent "Directory"
#expr ContextMenu
#define Parent "Directory\Background"
#expr ContextMenu
#define Parent "Drive"
#expr ContextMenu
; The app creates this one if Windows notifications are turned on.
Root: HKCU; Subkey: "Software\Classes\AppUserModelId\Claudy.Terminal"; Flags: dontcreatekey uninsdeletekey

[Run]
Filename: "{app}\{#AppExe}"; WorkingDir: "{%USERPROFILE}"; Description: "{cm:LaunchProgram,Claudy}"; Flags: nowait postinstall skipifsilent

[Code]
const
  EnvironmentKey = 'Environment';

// Windows doesn't let anyone write to a program that is running.
function IsInUse(const FileName: String): Boolean;
var
  Stream: TFileStream;
begin
  Result := False;
  if FileExists(FileName) then
    try
      Stream := TFileStream.Create(FileName, fmOpenReadWrite);
      Stream.Free;
    except
      Result := True;
    end;
end;

function IsClaudyRunning: Boolean;
begin
  Result := IsInUse(ExpandConstant('{app}\{#AppExe}')) or IsInUse(ExpandConstant('{app}\OpenConsole.exe'));
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if IsClaudyRunning then
    Result := 'Claudy is running. Finish what you are doing in it and close all of its windows. Then go back and try again.';
end;

function InitializeUninstall: Boolean;
begin
  Result := True;
  while Result and IsClaudyRunning do
    Result := SuppressibleMsgBox('Claudy is running. Finish what you are doing in it and close all of its windows, then click Retry.',
      mbError, MB_RETRYCANCEL, IDCANCEL) = IDRETRY;
end;

// Adds our bin folder to the user's PATH or removes it. The other entries stay exactly as they are.
procedure UpdatePath(const Add: Boolean);
var
  Old, New, Entry, Rest, Bin: String;
  P: Integer;
begin
  Bin := ExpandConstant('{app}\bin');
  Old := '';
  if RegValueExists(HKCU, EnvironmentKey, 'Path') and not RegQueryStringValue(HKCU, EnvironmentKey, 'Path', Old) then
    Exit;  // Something is there that we can't read, so we'd better not replace it.

  New := '';
  Rest := Old;
  while Rest <> '' do
  begin
    P := Pos(';', Rest);
    if P = 0 then
      P := Length(Rest) + 1;
    Entry := Copy(Rest, 1, P - 1);
    if CompareText(RemoveBackslashUnlessRoot(Entry), Bin) <> 0 then
      New := New + Copy(Rest, 1, P)
    else if Add then
      Exit;  // It's there already.
    Delete(Rest, 1, P);
  end;

  if Add then
  begin
    if (New <> '') and (New[Length(New)] <> ';') then
      New := New + ';';
    New := New + Bin;
  end;
  if New <> Old then
    RegWriteExpandStringValue(HKCU, EnvironmentKey, 'Path', New);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    UpdatePath(WizardIsTaskSelected('path'));
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    UpdatePath(False);
end;
