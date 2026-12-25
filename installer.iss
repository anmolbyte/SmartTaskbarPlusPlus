; Inno Setup Script for SmartTaskbar++
; This script is optimized for GitHub Actions automation.

#ifndef MyAppVersion
  #define MyAppVersion "0.0.0.0"
#endif

[Setup]
; Use a unique GUID for the AppId
AppId={{959D3545-AA5C-42A8-A327-6E2C079DAA94}
AppName=SmartTaskbar++
AppVersion={#MyAppVersion}
AppPublisher=anmolbyte
AppSupportURL=https://github.com/anmolbyte/SmartTaskbarPlusPlus
AppUpdatesURL=https://github.com/anmolbyte/SmartTaskbarPlusPlus/releases
; Default to Program Files
DefaultDirName={autopf}\SmartTaskbar++
DefaultGroupName=SmartTaskbar++
AllowNoIcons=yes
; Ensure the user can choose the installation directory
DisableDirPage=no
; Output the setup file to the root for the GitHub Action
OutputDir=.
OutputBaseFilename=SmartTaskbar_{#MyAppVersion}_Setup
Compression=lzma
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
CloseApplicationsFilter=SmartTaskbar*.exe
AppMutex=SmartTaskbar_Daemon_Mutex
; Request admin privileges so it shows up correctly in Control Panel for all users
PrivilegesRequired=admin
SetupIconFile=Sources\SmartTaskbarDaemon\Resources\Logo-White.ico
UninstallDisplayIcon={app}\SmartTaskbarDaemon.exe

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "publish_lite\SmartTaskbarDaemon.exe"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\SmartTaskbar++"; Filename: "{app}\SmartTaskbarDaemon.exe"
Name: "{commondesktop}\SmartTaskbar++"; Filename: "{app}\SmartTaskbarDaemon.exe"; Tasks: desktopicon

[InstallDelete]
Type: files; Name: "{app}\SmartTaskbarSettings.exe"
Type: files; Name: "{group}\SmartTaskbar++.lnk"
Type: files; Name: "{group}\SmartTaskbar++ Settings.lnk"
Type: dirifempty; Name: "{group}"
Type: files; Name: "{commonprograms}\SmartTaskbar++\SmartTaskbar++.lnk"
Type: files; Name: "{commonprograms}\SmartTaskbar++\SmartTaskbar++ Settings.lnk"
Type: dirifempty; Name: "{commonprograms}\SmartTaskbar++"

[Run]
Filename: "{app}\SmartTaskbarDaemon.exe"; Description: "{cm:LaunchProgram,SmartTaskbar++}"; Flags: nowait postinstall skipifsilent runasoriginaluser
Filename: "{app}\SmartTaskbarDaemon.exe"; Parameters: "--silent --after-update"; Flags: nowait runasoriginaluser; Check: ShouldRelaunchAfterSilent

[UninstallDelete]
Type: files; Name: "{userstartup}\SmartTaskbar++.lnk"
Type: files; Name: "{commonstartup}\SmartTaskbar++.lnk"

[Code]
function ShouldRelaunchAfterSilent(): Boolean;
var
  I: Integer;
begin
  Result := False;
  if not WizardSilent then Exit;
  for I := 1 to ParamCount do
  begin
    if CompareText(ParamStr(I), '/RELAUNCH=1') = 0 then
    begin
      Result := True;
      Exit;
    end;
  end;
end;
