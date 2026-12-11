# Deathcore Studio - copia con AddressSanitizer para Windows (MSVC).
#
# Para que sirve: cazar corrupciones de memoria (p. ej. el cierre 0xc0000374 de
# la app) que el build normal solo delata como "se cerro". ASan para en la
# primera escritura/lectura invalida e imprime la linea exacta.
#
# Requisitos (una sola vez, con administrador):
#   - Visual Studio Build Tools con el componente "C++ AddressSanitizer"
#       setup.exe modify --installPath <BuildTools> --add Microsoft.VisualStudio.Component.VC.ASAN
#   - Qt 6.10.x (msvc2022_64), Vulkan SDK y FFmpeg LGPL (tools/setup_windows_deps.ps1)
#
# Uso:
#   powershell -File tools\asan_windows.ps1 -Build          # configura y compila build-win-asan
#   powershell -File tools\asan_windows.ps1                 # lanza la app con ASan (ventana normal)
#   powershell -File tools\asan_windows.ps1 --action magicpopover:antigravity --capture x.png --capture-after 3000
#
# El informe de ASan queda en build-win-asan\asan.log (la salida de error de la app).
# La carpeta build-win-asan es propia de Windows y no toca build-win ni la app instalada.
# Sin [CmdletBinding()] a proposito: asi lo que no sea un parametro de este
# script (--action, --capture...) llega en $args y se le pasa tal cual a la app.
param(
    [switch]$Build,
    [string]$Profile = 'ASan',
    [string]$Qt = $(if ($env:DCORE_QT) { $env:DCORE_QT } else { 'C:\Qt\6.10.3\msvc2022_64' }),
    [string]$FFmpeg = $(if ($env:DCORE_FFMPEG_DIR) { $env:DCORE_FFMPEG_DIR } else { 'C:\ffmpeg-win' })
)
$ErrorActionPreference = 'Stop'
$AppArgs = @($args)
$root = Split-Path -Parent $PSScriptRoot
$bdir = Join-Path $root 'build-win-asan'
$exe  = Join-Path $bdir 'app\studio\Deathcore Studio.exe'

# --- Visual Studio y su runtime de ASan -------------------------------------
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { throw 'No encuentro vswhere.exe: instala Visual Studio Build Tools.' }
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) { throw 'No hay Visual Studio con las herramientas de C++ (x64).' }
$asanDir = Get-ChildItem (Join-Path $vsPath 'VC\Tools\MSVC') -Directory |
    Sort-Object { [version]$_.Name } -Descending |
    ForEach-Object { Join-Path $_.FullName 'bin\Hostx64\x64' } |
    Where-Object { Test-Path (Join-Path $_ 'clang_rt.asan_dynamic-x86_64.dll') } |
    Select-Object -First 1
if (-not $asanDir) {
    throw 'Falta el componente "C++ AddressSanitizer" (Microsoft.VisualStudio.Component.VC.ASAN). Instalalo con el Visual Studio Installer.'
}

# --- Vulkan SDK ---------------------------------------------------------------
$vk = $env:VULKAN_SDK
if (-not $vk) {
    $vk = (Get-ChildItem 'C:\VulkanSDK' -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1 -ExpandProperty FullName)
}
if (-not $vk) { throw 'No encuentro el Vulkan SDK (VULKAN_SDK).' }
$env:VULKAN_SDK = $vk

if ($Build) {
    # Entorno de MSVC (cl, link, ninja de VS) en esta sesion.
    $vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
    cmd /c "`"$vcvars`" >nul 2>&1 && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($matches[1], $matches[2]) }
    }
    $env:Path = "$env:Path;$FFmpeg\bin;$Qt\bin;$vk\Bin"
    Push-Location $root
    try {
        # RelWithDebInfo: /RTC1 (Debug) no se puede combinar con /fsanitize=address.
        cmake -S . -B $bdir -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo `
            -DCMAKE_PREFIX_PATH="$Qt" -DDCORE_FFMPEG_DIR="$FFmpeg" `
            -DDCORE_SANITIZE=address -DDCORE_BUILD_TESTS=OFF
        if ($LASTEXITCODE -ne 0) { throw 'cmake (configurar) fallo' }
        cmake --build $bdir --target dcore_studio dcore_shaders -j 8
        if ($LASTEXITCODE -ne 0) { throw 'cmake (compilar) fallo' }
    } finally { Pop-Location }
    Write-Host "[asan] Listo: $exe"
    if ($AppArgs.Count -eq 0) { return }
}

if (-not (Test-Path $exe)) { throw "No esta $exe : ejecuta primero con -Build." }

# --- Lanzar con el entorno justo (PATH con el runtime de ASan, Qt, FFmpeg, Vulkan) ----
$env:Path = "$asanDir;$FFmpeg\bin;$Qt\bin;$vk\Bin;$env:SystemRoot\System32;$env:SystemRoot"
$env:QML_IMPORT_PATH = "$Qt\qml"
$env:QT_PLUGIN_PATH  = "$Qt\plugins"
$log = Join-Path $bdir 'asan.log'
Remove-Item $log, "$log.out" -ErrorAction SilentlyContinue
$argsFinal = @('--profile', $Profile) + $AppArgs
Write-Host "[asan] Lanzando: $exe $($argsFinal -join ' ')"
Write-Host "[asan] Informe de errores en: $log"
$p = Start-Process $exe -ArgumentList $argsFinal -RedirectStandardError $log -RedirectStandardOutput "$log.out" -PassThru
$p.WaitForExit()
$p.Refresh()
$code = if ($null -eq $p.ExitCode) { 0 } else { [int]$p.ExitCode }
$err = if (Test-Path $log) { Get-Content $log -Raw } else { '' }
if ($err -match 'AddressSanitizer') {
    Write-Host "[asan] ERROR DE MEMORIA detectado (codigo 0x$('{0:X}' -f $code)). Primeras lineas:" -ForegroundColor Red
    ($err -split "`r?`n" | Where-Object { $_ -match 'ERROR: AddressSanitizer|#\d+ |SUMMARY' } | Select-Object -First 25) | ForEach-Object { Write-Host "  $_" }
    exit 1
}
Write-Host "[asan] Termino sin informe de ASan (codigo 0x$('{0:X}' -f $code))."
exit $code
