# Deathcore Studio · paquete autónomo para Windows.
#
#   powershell -ExecutionPolicy Bypass -File tools/package_windows.ps1
#   → dist/Deathcore Studio/  (una carpeta que se puede comprimir en .zip)
#
# Es el equivalente de tools/package_macos.sh: mete en la carpeta TODO lo que
# la app necesita fuera del sistema (Qt y sus plugins QML con windeployqt, las
# DLL de FFmpeg, el cargador de Vulkan y los shaders SPIR-V). Una carpeta
# copiada a otro equipo tiene que funcionar sin instalar nada.
#
# Lo que NO se puede hacer aquí (y hay que hacer a mano en Windows):
#   · firmar el ejecutable (Authenticode): sin firma, Windows SmartScreen
#     avisa al usuario la primera vez;
#   · el instalador (WiX/MSIX): esto deja la carpeta, no un instalador.
$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
$Build = Join-Path $Root "build"
$Dist = Join-Path $Root "dist"
$OutDir = Join-Path $Dist "Deathcore Studio"
$Exe = Join-Path $Build "app\studio\Deathcore Studio.exe"

function Say($msg) { Write-Host "[package] $msg" }

Say "Compilando dcore_studio…"
cmake --build $Build --target dcore_studio --config Release
if ($LASTEXITCODE -ne 0) { throw "La compilación falló." }

# El ejecutable puede estar en build/app/studio (Ninja) o en
# build/app/studio/Release (Visual Studio).
if (-not (Test-Path $Exe)) {
    $alt = Join-Path $Build "app\studio\Release\Deathcore Studio.exe"
    if (Test-Path $alt) { $Exe = $alt }
}
if (-not (Test-Path $Exe)) { throw "No se encontró 'Deathcore Studio.exe' en $Build." }

Say "Copiando a $OutDir…"
if (Test-Path $OutDir) { Remove-Item -Recurse -Force $OutDir }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
Copy-Item -Recurse -Force (Split-Path -Parent $Exe) (Join-Path $OutDir "app")
# La carpeta se llama igual que la app: se aplana el nivel "app/studio".
$Inner = Join-Path $OutDir "app"
Get-ChildItem $Inner | ForEach-Object {
    Move-Item $_.FullName (Join-Path $OutDir $_.Name) -Force
}
Remove-Item -Recurse -Force $Inner

# Los shaders: los recién compilados por CMake; si no, los versionados.
$ShadersSrc = Join-Path $Root "assets\shaders"
$Built = Join-Path $Build "assets\shaders"
if ((Test-Path $Built) -and (Get-ChildItem $Built -Filter *.spv -ErrorAction SilentlyContinue)) {
    $ShadersSrc = $Built
}
$ShadersOut = Join-Path $OutDir "assets\shaders"
New-Item -ItemType Directory -Force -Path $ShadersOut | Out-Null
Copy-Item "$ShadersSrc\*.spv" $ShadersOut -Force
Say "shaders: $((Get-ChildItem $ShadersOut -Filter *.spv).Count) archivos SPIR-V"

# Las licencias de terceros (obligatorias: LGPL de FFmpeg, LGPLv3 de Qt).
$Licenses = Join-Path $OutDir "licenses"
New-Item -ItemType Directory -Force -Path $Licenses | Out-Null
Copy-Item -Recurse -Force (Join-Path $Root "licenses\*") $Licenses
Say "licencias incluidas: $((Get-ChildItem $Licenses).Count)"

# windeployqt: Qt, los plugins QML y el cargador de Vulkan.
$Qt = (Get-Command windeployqt -ErrorAction SilentlyContinue)
if (-not $Qt) {
    $candidates = @(
        "C:\Qt\6.8.0\msvc2022_64\bin\windeployqt.exe",
        "C:\Qt\6.7.0\msvc2022_64\bin\windeployqt.exe",
        "C:\Qt\6.6.0\msvc2022_64\bin\windeployqt.exe"
    )
    $Qt = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $Qt) {
    Say "AVISO: no se encontró windeployqt; la carpeta NO será autónoma (falta Qt)."
} else {
    Say "windeployqt…"
    & $Qt --qmldir (Join-Path $Root "app\studio") --no-translations --no-system-d3d-compiler `
          --no-opengl-sw --no-quick-import --no-quick-import --release --dir $OutDir (Join-Path $OutDir "Deathcore Studio.exe")
    if ($LASTEXITCODE -ne 0) { Say "AVISO: windeployqt devolvió $LASTEXITCODE." }
}

# El cargador de Vulkan: sin él, la app no encuentra la GPU.
$vulkan = Get-ChildItem "C:\VulkanSDK\*\Bin\vulkan-1.dll" -ErrorAction SilentlyContinue |
          Sort-Object FullName -Descending | Select-Object -First 1
if ($vulkan) {
    Copy-Item $vulkan.FullName (Join-Path $OutDir "vulkan-1.dll") -Force
    Say "cargador de Vulkan: $($vulkan.FullName)"
} else {
    Say "AVISO: no se encontró vulkan-1.dll (instala el Vulkan SDK o copia el cargador a mano)."
}

# Comprobación: ninguna DLL debe venir de fuera del paquete. Si el equipo de
# entrega tiene el mismo Visual Studio y FFmpeg, la app arranca igual, pero el
# paquete ya no es autónomo.
$stray = @()
foreach ($dll in Get-ChildItem $OutDir -Filter *.dll -Recurse) {
    $bytes = [System.IO.File]::ReadAllBytes($dll.FullName)
    $text = [System.Text.Encoding]::ASCII.GetString($bytes[0..([Math]::Min(600000, $bytes.Length - 1))])
    if ($text -match "C:\\Program Files" -or $text -match "vcpkg") { $stray += $dll.Name }
}
if ($stray.Count -gt 0) {
    Say "AVISO: estas DLL parecen venir de fuera: $($stray -join ', ')"
}

Say "Listo: $OutDir"
Say "Para entregarlo: comprime esa carpeta en .zip (sin firma: SmartScreen avisará la primera vez)."
