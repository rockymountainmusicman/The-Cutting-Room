; The Cutting Room by Umberfield Audio: the Windows installer (Inno Setup 6), made by .github/workflows/build.yml.
;   app   C:\Program Files\Umberfield Audio\The Cutting Room, with a Desktop shortcut you can untick
#ifndef MyVersion
  #define MyVersion "0.1.0"
#endif
#define MyApp "The Cutting Room"
#define MyExe "The Cutting Room.exe"

[Setup]
AppId={{EFEB4D33-20AF-42FE-A6CE-81C885466BBF}
AppName={#MyApp}
AppVersion={#MyVersion}
AppPublisher=Umberfield Audio
DefaultDirName={autopf}\Umberfield Audio\The Cutting Room
DisableDirPage=yes
UsePreviousAppDir=no
DisableProgramGroupPage=yes
SourceDir=..
OutputDir=installer\Output
OutputBaseFilename=TheCuttingRoom-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SetupIconFile=installer\TheCuttingRoom.ico
WizardSmallImageFile=installer\wizard.bmp,installer\wizard-2x.bmp
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
UninstallDisplayName={#MyApp} (Umberfield Audio)
UninstallDisplayIcon={app}\{#MyExe}

[Tasks]
Name: "desktopicon"; Description: "Put a {#MyApp} shortcut on the Desktop"; GroupDescription: "Shortcuts:"

[Files]
Source: "dist\{#MyExe}"; DestDir: "{app}"; Flags: ignoreversion

; "Open with" on sound files offers the app; nothing is taken over from the program that opens them now
[Registry]
Root: HKA; Subkey: "Software\Classes\Applications\{#MyExe}\shell\open\command"; ValueType: string; ValueData: """{app}\{#MyExe}"" ""%1"""; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Applications\{#MyExe}"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "{#MyApp}"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Applications\{#MyExe}\SupportedTypes"; ValueType: string; ValueName: ".wav"; ValueData: ""
Root: HKA; Subkey: "Software\Classes\Applications\{#MyExe}\SupportedTypes"; ValueType: string; ValueName: ".aif"; ValueData: ""
Root: HKA; Subkey: "Software\Classes\Applications\{#MyExe}\SupportedTypes"; ValueType: string; ValueName: ".aiff"; ValueData: ""
Root: HKA; Subkey: "Software\Classes\Applications\{#MyExe}\SupportedTypes"; ValueType: string; ValueName: ".flac"; ValueData: ""
Root: HKA; Subkey: "Software\Classes\Applications\{#MyExe}\SupportedTypes"; ValueType: string; ValueName: ".mp3"; ValueData: ""

[Icons]
Name: "{autoprograms}\Umberfield Audio\{#MyApp}"; Filename: "{app}\{#MyExe}"
Name: "{autodesktop}\{#MyApp}"; Filename: "{app}\{#MyExe}"; Tasks: desktopicon
