; Deathcore Studio · instalador único para Windows x64 (Inno Setup 6).
;
; No se llama a mano: lo hace tools/build_installer_windows.ps1, que empaqueta
; la app (tools/package_windows.ps1) y compila este script con ISCC.
;   ISCC /DAppVersion=1.1.0-beta.1 /DNumVersion=1.1.0.1 /DSourceDir=<dist\Deathcore Studio> tools\installer_windows.iss

#ifndef AppVersion
  #define AppVersion "1.1.0-beta.1"
#endif
#ifndef NumVersion
  #define NumVersion "1.1.0.1"
#endif
#ifndef SourceDir
  #define SourceDir "..\dist\windows\Deathcore Studio"
#endif
; La carpeta del instalador se pasa desde build_installer_windows.ps1. Antes
; estaba fija en ..\dist: el Windows escribía en dist/ (el cajón que NO es
; suyo) y el Mac podía borrarlo al empaquetar. Por defecto, dist\windows.
#ifndef OutputDir
  #define OutputDir "..\dist\windows"
#endif

[Setup]
; Identificador fijo: permite que una versión nueva actualice a la anterior.
AppId={{B7E3C5D2-6A41-4F0B-9C58-3D2E1A7F4B90}
AppName=Deathcore Studio
AppVersion={#AppVersion}
AppVerName=Deathcore Studio {#AppVersion}
AppPublisher=Deathcore
AppPublisherURL=https://github.com/Mrbluntec/deathcore-desktop
AppSupportURL=https://github.com/Mrbluntec/deathcore-desktop/issues
DefaultDirName={autopf}\Deathcore Studio
DefaultGroupName=Deathcore Studio
DisableProgramGroupPage=yes
; Por defecto en «Archivos de programa» (pide administrador); el asistente deja
; elegir «solo para mí» (carpeta del usuario, sin administrador).
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
LicenseFile={#SourceDir}\LICENSE
SetupIconFile=..\app\studio\icons\DeathcoreStudio.ico
UninstallDisplayIcon={app}\DeathcoreStudio.ico
UninstallDisplayName=Deathcore Studio
OutputDir={#OutputDir}
OutputBaseFilename=DeathcoreStudio-Setup-{#AppVersion}-x64
Compression=lzma2/max
SolidCompression=yes
LZMANumBlockThreads=4
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
VersionInfoVersion={#NumVersion}
VersionInfoProductName=Deathcore Studio
VersionInfoDescription=Instalador de Deathcore Studio
MinVersion=10.0

[Languages]
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[InstallDelete]
; Al actualizar, fuera las DLL y los plugins de la versión anterior: si una DLL
; cambia de nombre (p. ej. avcodec-61 -> -63) la vieja se quedaría para siempre.
Type: files; Name: "{app}\*.dll"
Type: filesandordirs; Name: "{app}\qml"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion
Source: "..\app\studio\icons\DeathcoreStudio.ico"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\Deathcore Studio"; Filename: "{app}\Deathcore Studio.exe"; IconFilename: "{app}\DeathcoreStudio.ico"; WorkingDir: "{app}"
Name: "{autodesktop}\Deathcore Studio"; Filename: "{app}\Deathcore Studio.exe"; IconFilename: "{app}\DeathcoreStudio.ico"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\Deathcore Studio.exe"; Description: "{cm:LaunchProgram,Deathcore Studio}"; Flags: nowait postinstall skipifsilent
