# Packs a Release build into dist\momolay-win64.zip and writes its SHA-256 beside it (momolay-win64.zip.sha256),
# the two files a GitHub release carries and the in-app updater and tools\install.ps1 look for.
# The zip holds momolay.exe, momolay-mcp.exe, FFmpeg's LGPL DLLs, the Visual C++ runtime DLLs (so nothing else needs
# installing), the licences and the install notes.
param([string]$Build = "b\Release")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$from = Join-Path $root $Build
if (-not (Test-Path (Join-Path $from "momolay.exe"))) { throw "No momolay.exe in ${from}: build first" }
$dist = Join-Path $root "dist"
$stage = Join-Path $dist "momolay"
if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
New-Item -ItemType Directory -Force $stage, (Join-Path $stage "licenses") | Out-Null

Copy-Item (Join-Path $from "momolay.exe"), (Join-Path $from "momolay-mcp.exe") $stage
Copy-Item (Join-Path $from "*.dll") $stage
Copy-Item (Join-Path $from "licenses\*") (Join-Path $stage "licenses")
Copy-Item (Join-Path $root "docs\THIRD_PARTY.md"), (Join-Path $root "INSTALL.md") $stage

# The Visual C++ runtime, deployed beside the app as Microsoft allows for these DLLs.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$crt = Get-ChildItem (Join-Path $vs "VC\Redist\MSVC\*\x64\Microsoft.VC14*.CRT") -Directory | Sort-Object FullName -Descending | Select-Object -First 1
if (-not $crt) { throw "Visual C++ runtime DLLs not found under $vs" }
foreach ($dll in "msvcp140.dll", "msvcp140_atomic_wait.dll", "vcruntime140.dll", "vcruntime140_1.dll") {
    Copy-Item (Join-Path $crt.FullName $dll) $stage
}

$zip = Join-Path $dist "momolay-win64.zip"
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip -CompressionLevel Optimal
$sha = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
[IO.File]::WriteAllText("$zip.sha256", "$sha  momolay-win64.zip`n")
"$zip ($([math]::Round((Get-Item $zip).Length / 1MB, 1)) MB) sha256 $sha"
