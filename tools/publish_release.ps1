# Publishes a GitHub release with everything the built-in updater needs.
#
# Assets uploaded (order matters: the updater picks the FIRST .zip):
#   1. RustOptimizer-win64.zip          - contains only RustOptimizer.exe (auto-updater)
#   2. RustOptimizer-<ver>-portable.zip - full portable folder (exe + portable.txt + README)
#   3. SHA256SUMS                       - checksums for both archives
#
# The token is read from $env:GITHUB_TOKEN/$env:GH_TOKEN or from git's credential
# helper (the same credentials that `git push` uses). It is never written to disk.
param(
    [string]$Version = "",
    [string]$Exe = "",
    [string]$Repo = "proot9078-ux/Rust-Optimizer"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

if (-not $Version) {
    $vf = Get-Content (Join-Path $root "include\ro\version.hpp") -Raw
    if ($vf -match 'RO_VERSION\s+"([^"]+)"') { $Version = $Matches[1] } else { throw "cannot read version" }
}
if (-not $Exe) { $Exe = Join-Path $root "dist\RustOptimizer.exe" }
if (-not (Test-Path $Exe)) { throw "Executable not found: $Exe (build first)" }

$tag = "v$Version"
$work = Join-Path $root "dist\release-$Version"
if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Path $work | Out-Null

# --- updater archive: only the exe -----------------------------------------
$updDir = Join-Path $work "updater"
New-Item -ItemType Directory -Path $updDir | Out-Null
Copy-Item $Exe (Join-Path $updDir "RustOptimizer.exe")
$updZip = Join-Path $work "RustOptimizer-win64.zip"
Compress-Archive -Path (Join-Path $updDir "RustOptimizer.exe") -DestinationPath $updZip -CompressionLevel Optimal

# --- full portable archive --------------------------------------------------
$portDir = Join-Path $work "portable"
New-Item -ItemType Directory -Path $portDir | Out-Null
Copy-Item $Exe (Join-Path $portDir "RustOptimizer.exe")
Set-Content -Path (Join-Path $portDir "portable.txt") -Value "Portable mode: settings, logs and backups stay in the data folder next to the exe." -Encoding ASCII
if (Test-Path (Join-Path $root "README.md")) { Copy-Item (Join-Path $root "README.md") (Join-Path $portDir "README.md") }
$portZip = Join-Path $work "RustOptimizer-$Version-portable.zip"
Compress-Archive -Path (Join-Path $portDir "*") -DestinationPath $portZip -CompressionLevel Optimal

# --- checksums (names must match the assets exactly) -----------------------
$sums = Join-Path $work "SHA256SUMS.txt"
$lines = foreach ($f in @($updZip, $portZip)) {
    $hash = (Get-FileHash -Algorithm SHA256 -Path $f).Hash.ToLowerInvariant()
    "$hash  $(Split-Path -Leaf $f)"
}
Set-Content -Path $sums -Value $lines -Encoding ASCII

# --- release notes: first section of CHANGELOG -----------------------------
$notes = "Rust Optimizer $Version"
$changelog = Join-Path $root "CHANGELOG.md"
if (Test-Path $changelog) {
    $text = Get-Content $changelog -Raw -Encoding UTF8
    $pattern = "(?ms)^##\s+$([regex]::Escape($Version)).*?(?=^##\s|\z)"
    if ($text -match $pattern) { $notes = $Matches[0].Trim() }
}

# --- auth -------------------------------------------------------------------
$token = $env:GITHUB_TOKEN
if (-not $token) { $token = $env:GH_TOKEN }
if (-not $token) {
    $cred = cmd /c "echo protocol=https&echo host=github.com&echo.&" | git credential fill
    $token = ($cred | Where-Object { $_ -like 'password=*' }) -replace '^password=', ''
}
if (-not $token) { throw "no GitHub token (set GITHUB_TOKEN or sign in through git)" }

$headers = @{
    Authorization          = "token $token"
    "User-Agent"           = "RustOptimizer-Release"
    Accept                 = "application/vnd.github+json"
}
$api = "https://api.github.com/repos/$Repo"

function Upload-Asset($releaseId, $path, $type) {
    $name = Split-Path -Leaf $path
    $uri = "https://uploads.github.com/repos/$Repo/releases/$releaseId/assets?name=$([uri]::EscapeDataString($name))"
    $bytes = [System.IO.File]::ReadAllBytes($path)
    Invoke-RestMethod -Method Post -Uri $uri -Headers $headers -ContentType $type -Body $bytes -TimeoutSec 300 | Out-Null
    Write-Host "  uploaded $name"
}

# --- create or reuse the release -------------------------------------------
$release = $null
try {
    $release = Invoke-RestMethod -Uri "$api/releases/tags/$tag" -Headers $headers -TimeoutSec 30
    Write-Host "Release $tag already exists (id $($release.id)) - adding missing assets"
} catch {
    $body = @{ tag_name = $tag; name = "Rust Optimizer $Version"; body = $notes; draft = $false; prerelease = $false } | ConvertTo-Json
    $bodyBytes = [System.Text.Encoding]::UTF8.GetBytes($body)
    $release = Invoke-RestMethod -Method Post -Uri "$api/releases" -Headers $headers -ContentType "application/json; charset=utf-8" -Body $bodyBytes -TimeoutSec 60
    Write-Host "Created release $tag (id $($release.id))"
}

$existing = @{}
foreach ($a in $release.assets) { $existing[$a.name] = $true }

# Refresh the notes on every run so re-published releases never keep stale text.
$patch = @{ name = "Rust Optimizer $Version"; body = $notes } | ConvertTo-Json
$patchBytes = [System.Text.Encoding]::UTF8.GetBytes($patch)
Invoke-RestMethod -Method Patch -Uri "$api/releases/$($release.id)" -Headers $headers -ContentType "application/json; charset=utf-8" -Body $patchBytes -TimeoutSec 60 | Out-Null

foreach ($asset in @(
        @($updZip, "application/zip"),
        @($portZip, "application/zip"))) {
    $path = $asset[0]
    $name = Split-Path -Leaf $path
    if ($existing.ContainsKey($name)) {
        Write-Host "  $name already attached"
        continue
    }
    Upload-Asset $release.id $path $asset[1]
}

# Checksums must cover every downloadable file that is actually attached (CI may
# add the installer and its own archives), so hash the release assets themselves.
$release = Invoke-RestMethod -Uri "$api/releases/tags/$tag" -Headers $headers -TimeoutSec 30
$hashLines = @()
foreach ($a in $release.assets) {
    if ($a.name -match '^SHA256SUMS(\.txt)?$') { continue }
    $tmp = Join-Path $work ("hash_" + $a.name)
    Invoke-WebRequest -Uri $a.browser_download_url -OutFile $tmp -UseBasicParsing
    $hash = (Get-FileHash -Algorithm SHA256 -Path $tmp).Hash.ToLowerInvariant()
    Remove-Item $tmp -Force
    $hashLines += "$hash  $($a.name)"
}
Set-Content -Path $sums -Value $hashLines -Encoding ASCII
Write-Host "Checksums:"; $hashLines | ForEach-Object { Write-Host "  $_" }

# Replace any previous checksum file: two copies confuse the updater.
foreach ($a in @($release.assets)) {
    if ($a.name -match '^SHA256SUMS(\.txt)?$') {
        Invoke-RestMethod -Method Delete -Uri "$api/releases/assets/$($a.id)" -Headers $headers -TimeoutSec 30 | Out-Null
        Write-Host "  removed old $($a.name)"
    }
}
Upload-Asset $release.id $sums "text/plain"

Write-Host "Done: https://github.com/$Repo/releases/tag/$tag"
