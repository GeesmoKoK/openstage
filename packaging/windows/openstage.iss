; iscc /DAppVer=0.1.0 /DTree=<installed tree> /DOut=<output dir> openstage.iss
[Setup]
AppId={{A8055827-B1F7-4D78-8142-07994D1D957D}
AppName=OpenStage
AppVersion={#AppVer}
AppPublisherURL=https://github.com/GeesmoKoK/openstage
DefaultDirName={autopf}\OpenStage
DefaultGroupName=OpenStage
UninstallFilesDir={app}\bin
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
LicenseFile=..\..\LICENSE
SetupIconFile=openstage.ico
UninstallDisplayIcon={app}\bin\openstage.exe
Compression=lzma2
SolidCompression=yes
OutputDir={#Out}
OutputBaseFilename=OpenStage-{#AppVer}-x64-setup

[Files]
Source: "{#Tree}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion; Excludes: "vc_redist*.exe,\plugins\qmltooling,\plugins\generic"
Source: "..\..\LICENSE"; DestDir: "{app}"
Source: "..\..\THIRD-PARTY.md"; DestDir: "{app}"

[Tasks]
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Icons]
Name: "{group}\OpenStage"; Filename: "{app}\bin\openstage.exe"
Name: "{autodesktop}\OpenStage"; Filename: "{app}\bin\openstage.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\bin\openstage.exe"; Description: "{cm:LaunchProgram,OpenStage}"; Flags: nowait postinstall
