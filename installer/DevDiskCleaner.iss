; DevDiskCleaner installer (Inno Setup 6.3 or newer).
; Build it with installer\build_installer.ps1: it builds Release first and passes the version.
; The result goes to dist\DevDiskCleaner-<version>-setup.exe.

#ifndef AppVersion
  #define AppVersion "0.2.0"
#endif
#ifndef BuildDir
  #define BuildDir "..\build\gui\Release"
#endif

#define AppName "DevDiskCleaner"
#define AppExe "DevDiskCleaner.exe"

[Setup]
; Keep this AppId forever: upgrades and the uninstaller find the installed copy by it.
AppId={{7C3E2A1D-5B84-4F6A-9E21-D0C4B8A6F3E7}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Taras Pavlyk
VersionInfoVersion={#AppVersion}
VersionInfoDescription={#AppName} setup
; Per user by default (no administrator rights needed, goes to %LOCALAPPDATA%\Programs);
; the first page lets the user install for all users into Program Files instead.
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
WizardStyle=modern
SetupIconFile=..\gui\res\DevDiskCleaner.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName} {#AppVersion}
OutputDir=..\dist
OutputBaseFilename={#AppName}-{#AppVersion}-setup
Compression=lzma2/max
SolidCompression=yes
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "uk"; MessagesFile: "compiler:Languages\Ukrainian.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
uk.DeleteUserData=Видалити також налаштування DevDiskCleaner (папки проєктів), журнали та збережені результати сканування?%n%n%1%n%nЯкщо збираєшся встановити програму знову, натисни «Ні».
en.DeleteUserData=Also delete the DevDiskCleaner settings (project folders), logs and saved scan results?%n%n%1%n%nChoose No if you are going to install the program again.

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#BuildDir}\DevDiskCleaner.exe"; DestDir: "{app}"; Flags: ignoreversion
; The window runs the console tool with administrator rights for the items that need them.
Source: "{#BuildDir}\DevDiskCleanerCli.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildDir}\rules.json"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{group}\{cm:UninstallProgram,{#AppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent

[Code]
// Settings, logs, scans and elevated-run plans live in %LOCALAPPDATA%\DevDiskCleaner.
// They are kept on uninstall unless the user says otherwise (never asked in silent mode).
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  DataDir: String;
begin
  if CurUninstallStep <> usPostUninstall then
    Exit;
  DataDir := ExpandConstant('{localappdata}\DevDiskCleaner');
  if not DirExists(DataDir) then
    Exit;
  if UninstallSilent then
    Exit;
  if MsgBox(FmtMessage(CustomMessage('DeleteUserData'), [DataDir]), mbConfirmation,
            MB_YESNO or MB_DEFBUTTON2) = IDYES then
    DelTree(DataDir, True, True, True);
end;
