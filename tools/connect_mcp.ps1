<#
.SYNOPSIS
    Conecta Deathcore Studio con un agente por MCP (Windows). Equivale a
    tools/connect_mcp.sh.

.DESCRIPTION
    Deathcore Studio habla MCP por la entrada/salida estándar (--mcp), así que
    cualquier cliente MCP puede manejar el editor: las mismas órdenes que tiene
    la interfaz, más la percepción del material.

    Registra el servidor en Claude Code (claude mcp add) y, con -Desktop,
    también en Claude Desktop (%APPDATA%\Claude\claude_desktop_config.json).
    La configuración de Claude Desktop se edita con cuidado:
      · se lee y se valida el JSON antes de tocar nada (si no es válido, no se
        escribe y se dice por qué);
      · se hace una copia de seguridad con fecha al lado del archivo;
      · solo se cambia la entrada mcpServers.<Name>: las demás se conservan;
      · se escribe en un temporal, se vuelve a validar y se sustituye de golpe
        (UTF-8 sin BOM, que es lo que espera Claude Desktop).

    -WhatIf no cambia nada: muestra la orden de Claude Code que se ejecutaría y
    el JSON que quedaría en la configuración.

.PARAMETER AppPath
    Ruta del ejecutable. Si se omite, el más RECIENTE de build*\app\studio
    (un build viejo conectaría al agente con un binario anterior al código).

.PARAMETER Desktop
    Además de Claude Code, registra el servidor en Claude Desktop.

.PARAMETER Remove
    Quita el registro (de Claude Code y, con -Desktop, de Claude Desktop).

.PARAMETER Bridge
    Usa el puente (--mcp --bridge --from <cliente>): el agente maneja la
    ventana ABIERTA de Deathcore Studio (servidor HTTP 127.0.0.1:47930) en
    lugar de una instancia propia. Es lo que escribe el panel Magic de la app.

.PARAMETER ConfigPath
    Configuración de Claude Desktop. Por defecto
    %APPDATA%\Claude\claude_desktop_config.json. Útil para probar con una
    copia.

.PARAMETER Name
    Nombre del servidor MCP. Por defecto «deathcore».

.PARAMETER SkipClaudeCode
    No toca Claude Code (solo Claude Desktop, con -Desktop).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tools\connect_mcp.ps1
.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tools\connect_mcp.ps1 -Desktop -WhatIf
.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tools\connect_mcp.ps1 -Desktop -Remove
#>
[CmdletBinding(SupportsShouldProcess = $true)]
param(
    [string]$AppPath,
    [switch]$Desktop,
    [switch]$Remove,
    [switch]$Bridge,
    [string]$ConfigPath,
    [ValidatePattern('^[A-Za-z0-9_-]+$')]
    [string]$Name = 'deathcore',
    [switch]$SkipClaudeCode
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSScriptRoot

# ── El binario ──────────────────────────────────────────────────────────────
function Find-StudioBinary {
    param([string]$RepoRoot)
    $candidates = @()
    foreach ($build in Get-ChildItem -LiteralPath $RepoRoot -Directory -Filter 'build*' -ErrorAction SilentlyContinue) {
        $studioDir = Join-Path $build.FullName 'app\studio'
        if (-not (Test-Path -LiteralPath $studioDir)) { continue }
        $candidates += Get-ChildItem -LiteralPath $studioDir -Recurse -Depth 1 -File -Filter 'Deathcore Studio.exe' -ErrorAction SilentlyContinue
    }
    if ($candidates.Count -eq 0) { return $null }
    return ($candidates | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
}

if (-not $Remove) {
    if ([string]::IsNullOrWhiteSpace($AppPath)) { $AppPath = Find-StudioBinary -RepoRoot $Root }
    if ([string]::IsNullOrWhiteSpace($AppPath) -or -not (Test-Path -LiteralPath $AppPath -PathType Leaf)) {
        Write-Host ("No se encontró el ejecutable. Compila primero y pásalo con -AppPath:`n" +
                    "  powershell -File tools\connect_mcp.ps1 -AppPath ""C:\ruta\Deathcore Studio.exe""") -ForegroundColor Red
        exit 2
    }
    $AppPath = (Resolve-Path -LiteralPath $AppPath).ProviderPath
}

# Los argumentos del servidor: los mismos en Claude Code y en Claude Desktop.
function Get-ServerArgs {
    param([string]$Client)
    if ($Bridge) { return @('--mcp', '--bridge', '--from', $Client) }
    return @('--mcp')
}

# Una orden legible (para -WhatIf y para el registro manual): cita lo que
# lleva espacios o comillas.
function Format-CommandLine {
    param([string[]]$Parts)
    ($Parts | ForEach-Object {
        if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ }
    }) -join ' '
}

# ── Claude Code ─────────────────────────────────────────────────────────────
function Invoke-ClaudeCode {
    # La lista se pasa como array: Windows PowerShell 5.1 se come un «--»
    # literal al llamar a un ejecutable, y aquí separa las opciones de claude
    # de la orden del servidor.
    if ($Remove) {
        $cliArgs = @('mcp', 'remove', $Name)
    } else {
        $cliArgs = @('mcp', 'add', '--transport', 'stdio', $Name, '--', $AppPath) + (Get-ServerArgs -Client 'claude-code')
    }
    $shown = Format-CommandLine (@('claude') + $cliArgs)
    if (-not $PSCmdlet.ShouldProcess('Claude Code', $shown)) {
        Write-Host "Claude Code (sin ejecutar): $shown"
        return
    }
    $claude = Get-Command claude -ErrorAction SilentlyContinue
    if (-not $claude) {
        Write-Warning "No se encontró «claude» en el PATH. El registro manual es:`n  $shown"
        return
    }
    # Volver a registrar un servidor que ya existe hace fallar a «claude mcp add»:
    # si está, se quita antes (la ruta de la app pudo cambiar).
    if (-not $Remove) {
        & $claude.Source mcp get $Name *> $null
        if ($LASTEXITCODE -eq 0) {
            Write-Host "«$Name» ya estaba registrado en Claude Code: se actualiza."
            & $claude.Source mcp remove $Name *> $null
        }
    }
    & $claude.Source @cliArgs
    if ($LASTEXITCODE -ne 0) {
        throw "claude terminó con código $LASTEXITCODE. El registro manual es:`n  $shown"
    }
    if ($Remove) { Write-Host "Registro «$Name» quitado de Claude Code." }
    else { Write-Host "Listo. En Claude Code, el editor aparece como el servidor «$Name»." }
}

# ── Claude Desktop ──────────────────────────────────────────────────────────
# ¿El objeto leído del JSON tiene esa clave? (Con StrictMode, enumerar los
# nombres de un objeto vacío es un error: se pregunta por la clave.)
function Test-JsonProperty {
    param([psobject]$Object, [string]$Key)
    return $null -ne $Object.PSObject.Properties[$Key]
}

function Read-JsonConfig {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return [pscustomobject]@{} }
    $text = [System.IO.File]::ReadAllText($Path)
    if ([string]::IsNullOrWhiteSpace($text)) { return [pscustomobject]@{} }
    try {
        $cfg = $text | ConvertFrom-Json
    } catch {
        throw "La configuración «$Path» no es un JSON válido; no se toca. Detalle: $($_.Exception.Message)"
    }
    if ($cfg -isnot [System.Management.Automation.PSCustomObject]) {
        throw "La configuración «$Path» no es un objeto JSON; no se toca."
    }
    return $cfg
}

function Write-JsonConfigAtomic {
    param([string]$Path, [string]$Json)
    $dir = Split-Path -Parent $Path
    if (-not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
    $tmp = Join-Path $dir ('.{0}.{1}.tmp' -f (Split-Path -Leaf $Path), [guid]::NewGuid().ToString('N'))
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($tmp, $Json, $utf8NoBom)
    try {
        # Lo escrito tiene que volver a leerse igual de bien antes de sustituir.
        $null = [System.IO.File]::ReadAllText($tmp) | ConvertFrom-Json
        if (Test-Path -LiteralPath $Path) {
            [System.IO.File]::Replace($tmp, $Path, [NullString]::Value)
        } else {
            [System.IO.File]::Move($tmp, $Path)
        }
    } finally {
        if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Force }
    }
}

function Update-ClaudeDesktop {
    if ([string]::IsNullOrWhiteSpace($ConfigPath)) {
        if ([string]::IsNullOrWhiteSpace($env:APPDATA)) { throw 'No está definida %APPDATA%: pasa -ConfigPath.' }
        $script:ConfigPath = Join-Path $env:APPDATA 'Claude\claude_desktop_config.json'
        $explicit = $false
    } else {
        $script:ConfigPath = [System.IO.Path]::GetFullPath($ConfigPath)
        $explicit = $true
    }
    $exists = Test-Path -LiteralPath $ConfigPath -PathType Leaf
    $dirExists = Test-Path -LiteralPath (Split-Path -Parent $ConfigPath)
    if (-not $exists -and -not $explicit -and -not $dirExists) {
        $entry = [ordered]@{ command = $AppPath; args = @(Get-ServerArgs -Client 'claude-app') } | ConvertTo-Json -Compress
        Write-Warning ("No se encontró la configuración de Claude Desktop ($ConfigPath): ¿está instalado?`n" +
                       "Añade a mano esta entrada en mcpServers:`n  ""$Name"": $entry")
        return
    }
    if ($Remove -and -not $exists) {
        Write-Host "Claude Desktop: no hay configuración en $ConfigPath; nada que quitar."
        return
    }

    $cfg = Read-JsonConfig -Path $ConfigPath
    $servers = $null
    if (Test-JsonProperty $cfg 'mcpServers') {
        $servers = $cfg.mcpServers
        if ($servers -isnot [System.Management.Automation.PSCustomObject]) {
            throw "«mcpServers» de $ConfigPath no es un objeto; no se toca."
        }
    }

    if ($Remove) {
        if (-not $servers -or -not (Test-JsonProperty $servers $Name)) {
            Write-Host "Claude Desktop: «$Name» no estaba registrado; nada que quitar."
            return
        }
        $servers.PSObject.Properties.Remove($Name)
    } else {
        if (-not $servers) {
            $servers = [pscustomobject]@{}
            $cfg | Add-Member -NotePropertyName 'mcpServers' -NotePropertyValue $servers
        }
        $entry = [pscustomobject][ordered]@{
            command = $AppPath
            args    = [object[]](Get-ServerArgs -Client 'claude-app')
        }
        if (Test-JsonProperty $servers $Name) { $servers.PSObject.Properties.Remove($Name) }
        $servers | Add-Member -NotePropertyName $Name -NotePropertyValue $entry
    }

    $json = $cfg | ConvertTo-Json -Depth 64
    $action = if ($Remove) { "quitar «$Name» de" } else { "registrar «$Name» en" }
    if (-not $PSCmdlet.ShouldProcess($ConfigPath, "Claude Desktop: $action la configuración")) {
        Write-Host "Claude Desktop (sin escribir): así quedaría $ConfigPath"
        Write-Host $json
        return
    }
    if ($exists) {
        $backup = '{0}.bak-{1}' -f $ConfigPath, (Get-Date -Format 'yyyyMMdd-HHmmss')
        Copy-Item -LiteralPath $ConfigPath -Destination $backup
        Write-Host "Copia de seguridad: $backup"
    }
    Write-JsonConfigAtomic -Path $ConfigPath -Json $json
    if ($Remove) { Write-Host "Quitado de la configuración de Claude Desktop: $ConfigPath" }
    else { Write-Host "Añadido a la configuración de Claude Desktop: $ConfigPath (reinicia Claude Desktop)." }
}

# ── Orden de ejecución ──────────────────────────────────────────────────────
try {
    if (-not $Remove) {
        Write-Host "Ejecutable: $AppPath"
    }
    if (-not $SkipClaudeCode) { Invoke-ClaudeCode }
    if ($Desktop) { Update-ClaudeDesktop }
} catch {
    Write-Host "Error: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}
