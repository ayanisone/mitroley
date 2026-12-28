# Fetches the LGPL shared build of FFmpeg 8.1 into third_party\ffmpeg and checks it against its known SHA-256.
# Never point this at a "gpl" build: that would make momolay GPL. FFmpeg-Builds keeps dated builds for a limited
# time; when this one is gone, pick the newest n8.1 "win64-lgpl-shared" zip and its line in checksums.sha256.
param(
    [string]$Url = "https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/download/autobuild-2026-11-25-12-41/ffmpeg-n8.1.3-41-ga8029b6528-win64-lgpl-shared-8.1.zip",
    [string]$Sha256 = "03ebc42b7c3956d5397f1033f4caf56d453b99908d47b573ba6c87e4dd72dc43"
)
$ErrorActionPreference = "Stop"
if ($Url -notmatch "lgpl") { throw "Only LGPL builds of FFmpeg may be used." }
$root = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $root "third_party\ffmpeg"
$zip = Join-Path $env:TEMP ([IO.Path]::GetFileName($Url))
Invoke-WebRequest -Uri $Url -OutFile $zip
$got = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
if ($got -ne $Sha256.ToLower()) { Remove-Item $zip; throw "Checksum does not match: $got" }
$tmp = Join-Path $env:TEMP "ffmpeg-unpack"
if (Test-Path $tmp) { Remove-Item $tmp -Recurse -Force }
Expand-Archive $zip $tmp
if (Test-Path $dest) { Remove-Item $dest -Recurse -Force }
New-Item -ItemType Directory -Force (Split-Path $dest) | Out-Null
Move-Item (Get-ChildItem $tmp -Directory | Select-Object -First 1).FullName $dest
Remove-Item $zip
"FFmpeg is in $dest"
