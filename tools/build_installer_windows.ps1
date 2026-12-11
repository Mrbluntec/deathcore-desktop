# Deathcore Studio · instalador único (.exe) para Windows x64.
#
#   powershell -ExecutionPolicy Bypass -File tools/build_installer_windows.ps1 [-Version 1.1.0-beta.1] [-SkipPackage]
#   → dist/DeathcoreStudio-Setup-<versión>-x64.exe
#
# Necesita Inno Setup 6 (winget install JRSoftware.InnoSetup) y lo mismo que
# tools/package_windows.ps1 (BUILD apunta al directorio de compilación).
param(
    [string]$Version = "1.1.0-beta.1",
    [switch]$SkipPackage
)
$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
$Dist = if ($env:DIST) { $env:DIST } else { Join-Path $Root "dist" }
$Src = Join-Path $Dist "Deathcore Studio"

function Say($msg) { Write-Host "[instalador] $msg" }

# Versión numérica para el recurso del .exe: 1.1.0-beta.1 -> 1.1.0.1
if ($Version -notmatch '^(\d+)\.(\d+)\.(\d+)(?:-[A-Za-z]+\.(\d+))?$') {
    throw "Versión no válida: '$Version' (esperado 1.2.3 o 1.2.3-beta.4)."
}
$Num = "$($Matches[1]).$($Matches[2]).$($Matches[3]).$(if ($Matches[4]) { $Matches[4] } else { 0 })"

$Iscc = @(
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "$env:ProgramFiles\Inno Setup 6\ISCC.exe"
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $Iscc) { throw "No se encontró Inno Setup 6 (winget install JRSoftware.InnoSetup)." }

if (-not $SkipPackage) {
    Say "Empaquetando la app…"
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "package_windows.ps1")
    if ($LASTEXITCODE -ne 0) { throw "package_windows.ps1 falló ($LASTEXITCODE)." }
}
if (-not (Test-Path (Join-Path $Src "Deathcore Studio.exe"))) {
    throw "No hay paquete en '$Src': ejecuta sin -SkipPackage."
}

Say "Compilando el instalador $Version con $Iscc…"
& $Iscc "/DAppVersion=$Version" "/DNumVersion=$Num" "/DSourceDir=$Src" (Join-Path $PSScriptRoot "installer_windows.iss")
if ($LASTEXITCODE -ne 0) { throw "ISCC falló ($LASTEXITCODE)." }

$Out = Join-Path $Dist "DeathcoreStudio-Setup-$Version-x64.exe"
if (-not (Test-Path $Out)) { throw "No se generó $Out." }
$mb = [int]((Get-Item $Out).Length / 1MB)
Say "Listo: $Out ($mb MB)"
Say "SHA-256: $((Get-FileHash $Out -Algorithm SHA256).Hash)"
