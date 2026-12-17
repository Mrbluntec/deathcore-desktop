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

; SIN SignTool= y SIN SignedUninstaller: DELIBERADO. NO LO "ARREGLES" sin
; leer antes docs/firma-windows-signpath.md §8.
;
; Inno Setup ofrece dos vías para el desinstalador y para las copias
; temporales que Setup hace de sí mismo al arrancar:
;   · SignTool=<herramienta>: Inno firma en la propia compilación.
;   · SignedUninstaller=yes: Inno incrusta en el desinstalador la firma de un
;     fichero aparte (uninst-<hash>.exe) que hay que firmar A MANO.
;
; Aquí se firma DESPUÉS de compilar (SignPath Foundation firma el artefacto ya
; construido: la clave está en un HSM remoto y no se puede exportar), así que
; no hay SignTool= posible.
;
; Y SignedUninstaller=yes es INCOMPATIBLE con la CI: sin el fichero ya
; firmado, el compilador ABORTA (Projects/Src/Compiler.SetupCompiler.pas,
; SignSetupMemoryFile -> AbortCompileFmt(SCompilerSignatureNeeded): "Signed
; uninstaller mode is enabled. Using an external code-signing tool, please
; attach your digital signature to the following executable file: %s and
; compile again"). Como el nombre del fichero depende del SHA-256 del
; desinstalador, y ese SHA-256 cambia en cada release (VersionInfoVersion),
; la CI no podría compilar NUNCA sin una firma manual previa de cada versión;
; y la Fundación exige además aprobación manual de cada firma. Encadenar dos
; firmas manuales por release no es automatizable.
;
; COSTE ACEPTADO (topic_setup_signtool.htm): el desinstalador y las copias
; temporales de Setup salen SIN FIRMAR. La regla ASR de Defender "Block
; executable files from running unless they meet a prevalence, age, or trusted
; list criterion" puede bloquear esas copias en equipos corporativos con ASR
; estricto; en el caso general (Windows 10/11 de usuario final) el instalador
; arranca con normalidad. El repo lleva meses distribuyendo así: esta
; decisión sólo ACOTA el alcance de lo que cubre la firma de SignPath.
;
; Para distribución comercial con certificado propio, la salida es usar
; SignTool= (la clave en un token o un HSM local): entonces Inno firma en la
; compilación y el desinstalador sale firmado sin pasos manuales.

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
