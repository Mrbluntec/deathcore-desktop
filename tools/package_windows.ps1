# Deathcore Studio · paquete autónomo para Windows (x64 MSVC).
#
#   powershell -ExecutionPolicy Bypass -File tools/package_windows.ps1
#   → dist/windows/Deathcore Studio/  (carpeta autónoma comprimible en .zip)
#
# Variables opcionales: BUILD (por defecto ./build-win si existe) y DIST
# (por defecto ./dist/windows).
#
# DIST SEPARADO POR PLATAFORMA: el volumen del repo es exFAT y lo comparten el
# Mac y el Windows. Si los dos escribieran en dist/, el paquete de uno pisaría
# (o borraría) el del otro sin que nadie se entere. Por eso Windows escribe en
# dist/windows/ y macOS en dist/macos/ (tools/package_macos.sh). Quien tenga
# que recoger un paquete sabe de antemano en qué cajón está.
$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
# El árbol de compilación de Windows es "build-win"; "build" es el nombre que
# usa el Mac. Si se deja BUILD sin valor se elige el que exista.
if ($env:BUILD) {
    $Build = $env:BUILD
} elseif (Test-Path (Join-Path $Root "build-win")) {
    $Build = Join-Path $Root "build-win"
} else {
    $Build = Join-Path $Root "build"
}
$Dist = if ($env:DIST) { $env:DIST } else { Join-Path $Root "dist\windows" }
$OutDir = Join-Path $Dist "Deathcore Studio"
$Exe = Join-Path $Build "app\studio\Deathcore Studio.exe"

function Say($msg) { Write-Host "[package] $msg" }

Say "Compilando dcore_studio en $Build…"
cmake --build $Build --target dcore_studio --config Release
if ($LASTEXITCODE -ne 0) { throw "La compilación falló." }

if (-not (Test-Path $Exe)) {
    $alt = Join-Path $Build "app\studio\Release\Deathcore Studio.exe"
    if (Test-Path $alt) { $Exe = $alt }
}
if (-not (Test-Path $Exe)) {
    $alt = Join-Path $Build "app\studio\RelWithDebInfo\Deathcore Studio.exe"
    if (Test-Path $alt) { $Exe = $alt }
}
if (-not (Test-Path $Exe)) { throw "No se encontró 'Deathcore Studio.exe' en $Build." }

Say "Copiando a $OutDir…"
if (Test-Path $OutDir) { Remove-Item -Recurse -Force $OutDir }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
Copy-Item -Recurse -Force (Join-Path (Split-Path -Parent $Exe) "*") $OutDir

# DLLs de FFmpeg LGPL si no vinieron copiadas ya en el directorio de compilación.
$ffBin = Join-Path $Root "third_party\ffmpeg-lgpl\bin"
if (Test-Path $ffBin) {
    Get-ChildItem $ffBin -Filter *.dll | ForEach-Object {
        Copy-Item $_.FullName (Join-Path $OutDir $_.Name) -Force
    }
    Say "FFmpeg LGPL DLLs copiadas desde third_party\ffmpeg-lgpl\bin"
}

# Shaders SPIR-V: preferir los compilados en $Build; si no, los versionados en assets/shaders.
$ShadersSrc = Join-Path $Root "assets\shaders"
$Built = Join-Path $Build "assets\shaders"
if ((Test-Path $Built) -and (Get-ChildItem $Built -Filter *.spv -ErrorAction SilentlyContinue)) {
    $ShadersSrc = $Built
}
$ShadersOut = Join-Path $OutDir "assets\shaders"
New-Item -ItemType Directory -Force -Path $ShadersOut | Out-Null
Get-ChildItem $ShadersSrc -Filter *.spv | Where-Object { -not $_.Name.StartsWith("._") } | ForEach-Object {
    Copy-Item $_.FullName (Join-Path $ShadersOut $_.Name) -Force
}
Say "shaders: $((Get-ChildItem $ShadersOut -Filter *.spv).Count) archivos SPIR-V"

# Licencia AGPL-3.0 propia y avisos de terceros (LGPL FFmpeg / Qt, Apache MoltenVK/Vosk, MIT).
$RootLicense = Join-Path $Root "LICENSE"
if (Test-Path $RootLicense) {
    Copy-Item $RootLicense (Join-Path $OutDir "LICENSE") -Force
}
$Licenses = Join-Path $OutDir "licenses"
New-Item -ItemType Directory -Force -Path $Licenses | Out-Null
Get-ChildItem (Join-Path $Root "licenses") | Where-Object { -not $_.Name.StartsWith("._") } | ForEach-Object {
    Copy-Item $_.FullName (Join-Path $Licenses $_.Name) -Force
}
Say "licencias incluidas: $((Get-ChildItem $Licenses).Count)"

# windeployqt: Qt, plugins QML y runtime.
$Qt = (Get-Command windeployqt -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -ErrorAction SilentlyContinue)
if (-not $Qt -and $env:CMAKE_PREFIX_PATH) {
    $cand = Join-Path $env:CMAKE_PREFIX_PATH "bin\windeployqt.exe"
    if (Test-Path $cand) { $Qt = $cand }
}
if (-not $Qt) {
    $Qt = Get-ChildItem "C:\Qt\*\msvc2022_64\bin\windeployqt.exe" -ErrorAction SilentlyContinue |
          Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $Qt) {
    throw "No se encontró windeployqt.exe: configura CMAKE_PREFIX_PATH o Qt MSVC."
}
Say "windeployqt: $Qt"
& $Qt --qmldir (Join-Path $Root "app\studio") --no-translations --no-system-d3d-compiler `
      --no-opengl-sw --release --dir $OutDir (Join-Path $OutDir "Deathcore Studio.exe")
if ($LASTEXITCODE -ne 0) { throw "windeployqt devolvió $LASTEXITCODE." }

# Cargador de Vulkan: sin él, la app no encuentra la GPU si el equipo destino no tiene drivers completos.
$vulkan = $null
if ($env:VULKAN_SDK -and (Test-Path (Join-Path $env:VULKAN_SDK "Bin\vulkan-1.dll"))) {
    $vulkan = Join-Path $env:VULKAN_SDK "Bin\vulkan-1.dll"
}
if (-not $vulkan) {
    $vulkan = Get-ChildItem "C:\VulkanSDK\*\Bin\vulkan-1.dll" -ErrorAction SilentlyContinue |
              Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
}
if ($vulkan) {
    Copy-Item $vulkan (Join-Path $OutDir "vulkan-1.dll") -Force
    Say "cargador de Vulkan: $vulkan"
} else {
    Say "AVISO: no se encontró vulkan-1.dll en VULKAN_SDK (se usará el del sistema Windows en el equipo destino)."
}

# Runtime de C++ (MSVC) junto al .exe (despliegue «app-local»): un Windows
# limpio sin «Visual C++ Redistributable» no arrancaría sin estas DLL.
$crtDirs = @()
if ($env:VCToolsRedistDir) { $crtDirs += Join-Path $env:VCToolsRedistDir "x64\Microsoft.VC143.CRT" }
foreach ($root in @("${env:ProgramFiles(x86)}\Microsoft Visual Studio", "$env:ProgramFiles\Microsoft Visual Studio")) {
    $crtDirs += Get-ChildItem "$root\*\*\VC\Redist\MSVC\*\x64\Microsoft.VC14*.CRT" -Directory -ErrorAction SilentlyContinue |
                Sort-Object { [version]$_.Parent.Parent.Name } -Descending | Select-Object -ExpandProperty FullName
}
$crt = $crtDirs | Where-Object { $_ -and (Test-Path (Join-Path $_ "vcruntime140.dll")) } | Select-Object -First 1
if ($crt) {
    Get-ChildItem $crt -Filter *.dll | ForEach-Object { Copy-Item $_.FullName (Join-Path $OutDir $_.Name) -Force }
    Say "runtime de C++ (app-local): $crt"
} else {
    Say "AVISO: no se encontró el runtime de MSVC (Microsoft.VC143.CRT); el equipo destino necesitará el Redistributable."
}

# Restos de compilación que se cuelan al copiar el directorio del ejecutable
# (objetos, metadatos de CMake/Qt, bibliotecas de importación): no hacen falta
# para ejecutar y pesan unos 200 MB.
foreach ($junk in @("CMakeFiles", "meta_types", ".qt", ".rcc", "qmltypes", "dcore_studio_autogen",
                    "dcore_studio_qmltyperegistrations.cpp", "Deathcore Studio.exp", "Deathcore Studio.lib",
                    "cmake_install.cmake", "CTestTestfile.cmake")) {
    $p = Join-Path $OutDir $junk
    if (Test-Path $p) { Remove-Item -Recurse -Force $p }
}
# El instalador del runtime de C++ que deja windeployqt sobra: las DLL ya van junto al .exe.
if ($crt) {
    Remove-Item (Join-Path $OutDir "vc_redist.x64.exe") -Force -ErrorAction SilentlyContinue
}

# Validación estructural mínima del paquete autónomo.
foreach ($req in @("Deathcore Studio.exe", "Qt6Core.dll", "Qt6Quick.dll", "LICENSE", "licenses\THIRD_PARTY_NOTICES.md", "assets\shaders\mesh3d.vert.spv")) {
    if (-not (Test-Path (Join-Path $OutDir $req))) {
        throw "Falta archivo obligatorio en el paquete Windows: $req"
    }
}

$stray = @()
foreach ($dll in Get-ChildItem $OutDir -Filter *.dll -Recurse) {
    $bytes = [System.IO.File]::ReadAllBytes($dll.FullName)
    $text = [System.Text.Encoding]::ASCII.GetString($bytes[0..([Math]::Min(600000, $bytes.Length - 1))])
    if ($text -match "C:\\Program Files" -or $text -match "vcpkg") { $stray += $dll.Name }
}
if ($stray.Count -gt 0) {
    Say "AVISO: posibles rutas absolutas en DLL: $($stray -join ', ')"
}

Say "Listo: $OutDir"
