# Builds a fully portable ZIP in dist\: the executable, an empty portable.txt
# marker (data stays inside the folder) and the README. The result can be sent to
# any Windows 10/11 x64 PC and started without installation.
param(
    [string]$Exe = "",
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

if (-not $Exe) { $Exe = Join-Path $root "dist\RustOptimizer.exe" }
if (-not $OutDir) { $OutDir = Join-Path $root "dist" }
if (-not (Test-Path $Exe)) { throw "Executable not found: $Exe" }

$versionFile = Get-Content (Join-Path $root "include\ro\version.hpp") -Raw
if ($versionFile -match 'RO_VERSION\s+"([^"]+)"') { $version = $Matches[1] } else { $version = "dev" }

$stage = Join-Path $OutDir "RustOptimizer-$version-portable"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Path $stage | Out-Null

Copy-Item $Exe (Join-Path $stage "RustOptimizer.exe")
Set-Content -Path (Join-Path $stage "portable.txt") -Value "Portable mode: settings, logs and backups stay in the data folder next to the exe." -Encoding ASCII
$readme = Join-Path $root "README.md"
if (Test-Path $readme) { Copy-Item $readme (Join-Path $stage "README.md") }

$zip = Join-Path $OutDir "RustOptimizer-$version-portable.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip -CompressionLevel Optimal

Write-Host "Portable build: $zip"
Write-Host ("Size: {0:N0} bytes" -f (Get-Item $zip).Length)
