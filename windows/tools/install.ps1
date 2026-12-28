# Installs (or updates) momolay from the newest GitHub release, for the current Windows user. No admin rights.
#   - Downloads momolay-win64.zip and checks it against the release's SHA-256 before using it
#   - Puts the app in %LOCALAPPDATA%\Programs\momolay, adds a Start menu shortcut (and a desktop one unless -NoDesktop)
#   - Sessions and settings live in %APPDATA%\momolay and are never touched
# Run from PowerShell:
#   & ([scriptblock]::Create((irm https://raw.githubusercontent.com/hadesfromhell/mitroley/windows/windows/tools/install.ps1)))
# Options: -NoLaunch, -NoDesktop, -Uninstall, -Repo owner/name
param(
    [string]$Repo = "hadesfromhell/mitroley",
    [switch]$NoLaunch,
    [switch]$NoDesktop,
    [switch]$Uninstall
)
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"   # Invoke-WebRequest is many times slower with its progress bar
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$dest = Join-Path $env:LOCALAPPDATA "Programs\momolay"
$startMenu = Join-Path ([Environment]::GetFolderPath("Programs")) "momolay.lnk"
$desktop = Join-Path ([Environment]::GetFolderPath("Desktop")) "momolay.lnk"

if (Get-Process momolay -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($dest, [StringComparison]::OrdinalIgnoreCase) }) {
    throw "momolay is running. Close it and run this again."
}

if ($Uninstall) {
    foreach ($p in $dest, $startMenu, $desktop) { if (Test-Path $p) { Remove-Item $p -Recurse -Force } }
    "momolay is removed. Your sessions and settings in $env:APPDATA\momolay were left as they are."
    return
}

$headers = @{ "User-Agent" = "momolay-installer"; "Accept" = "application/vnd.github+json" }
$releases = Invoke-RestMethod -Headers $headers -Uri "https://api.github.com/repos/$Repo/releases?per_page=30"
$best = $null
foreach ($r in $releases) {
    if ($r.draft -or $r.prerelease -or -not $r.tag_name.StartsWith("momolay-v")) { continue }
    $zipAsset = $r.assets | Where-Object name -eq "momolay-win64.zip" | Select-Object -First 1
    $shaAsset = $r.assets | Where-Object name -eq "momolay-win64.zip.sha256" | Select-Object -First 1
    if (-not $zipAsset -or -not $shaAsset) { continue }
    $v = [version]($r.tag_name.Substring(9) -replace "-.*$", "")
    if (-not $best -or $v -gt $best.Version) { $best = [pscustomobject]@{ Version = $v; Tag = $r.tag_name; Zip = $zipAsset.browser_download_url; Sha = $shaAsset.browser_download_url } }
}
if (-not $best) { throw "No momolay release found in $Repo." }

$current = Join-Path $dest "momolay.exe"
"Installing momolay $($best.Version) into $dest"

$tmp = Join-Path $env:TEMP ("momolay-install-" + [guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Force $tmp | Out-Null
try {
    $zip = Join-Path $tmp "momolay-win64.zip"
    Invoke-WebRequest -UseBasicParsing -Headers $headers -Uri $best.Zip -OutFile $zip
    $shaFile = Join-Path $tmp "momolay-win64.zip.sha256"
    Invoke-WebRequest -UseBasicParsing -Headers $headers -Uri $best.Sha -OutFile $shaFile
    $want = ((Get-Content $shaFile -Raw) -split "\s+")[0].Trim().ToLower()
    $got = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
    if ($want.Length -ne 64 -or $got -ne $want) { throw "The download does not match its checksum ($got, expected $want). Nothing was installed." }
    $unpacked = Join-Path $tmp "app"
    Expand-Archive $zip $unpacked
    if (-not (Test-Path (Join-Path $unpacked "momolay.exe"))) { throw "The download has no momolay.exe in it. Nothing was installed." }
    New-Item -ItemType Directory -Force $dest | Out-Null
    Copy-Item (Join-Path $unpacked "*") $dest -Recurse -Force
} finally {
    Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
}

$shell = New-Object -ComObject WScript.Shell
$links = @($startMenu)
if (-not $NoDesktop) { $links += $desktop }
foreach ($l in $links) {
    $s = $shell.CreateShortcut($l)
    $s.TargetPath = $current
    $s.WorkingDirectory = $dest
    $s.Description = "momolay"
    $s.Save()
}

"momolay $($best.Version) is installed. It is in the Start menu$(if (-not $NoDesktop) { ' and on the desktop' }), and it updates itself from $Repo."
if (-not $NoLaunch) { Start-Process -FilePath $current -WorkingDirectory $dest }
