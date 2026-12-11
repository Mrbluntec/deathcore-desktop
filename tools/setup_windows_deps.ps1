# Instala las dependencias de compilación en Windows. Ejecutar en PowerShell COMO ADMINISTRADOR.
$ErrorActionPreference = "Continue"
$opt = '--silent', '--accept-package-agreements', '--accept-source-agreements'
winget install -e --id Git.Git @opt
winget install -e --id Microsoft.VisualStudio.2022.BuildTools @opt --override "--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
winget install -e --id KhronosGroup.VulkanSDK @opt
Write-Host "Listo. Cierra y reabre la terminal."
