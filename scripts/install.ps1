param(
  [string]$Version = "",
  [string]$Prefix = "",
  [string]$Archive = "",
  [string]$Project = "",
  [switch]$Skills,
  [switch]$SkillsProject,
  [switch]$NoPlugin,
  [switch]$SkipChecksum,
  [switch]$DryRun
)

$ErrorActionPreference = "Stop"
$GithubBase = if ($env:GDA_GITHUB_BASE) { $env:GDA_GITHUB_BASE.TrimEnd("/") } else { "https://github.com/jesspig/Godot-Autopilot/releases" }
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RootDir = Split-Path -Parent $ScriptDir
$NoPlugin = [bool]$NoPlugin
$SkipChecksum = [bool]$SkipChecksum

if ($Skills -and $SkillsProject) {
  throw "--skills and --skills-project are mutually exclusive"
}

function Find-ProjectRoot([string]$Start) {
  $dir = (Get-Item -LiteralPath $Start -ErrorAction Stop).FullName
  while ($true) {
    if (Test-Path (Join-Path $dir "project.godot") -PathType Leaf) { return $dir }
    $parent = Split-Path $dir -Parent
    if ([string]::IsNullOrEmpty($parent) -or $parent -eq $dir) { return $null }
    $dir = $parent
  }
}

function Get-Platform {
  $arch = $env:PROCESSOR_ARCHITECTURE
  if ($arch -eq "AMD64" -or $arch -eq "x86_64") { return "windows-x64" }
  throw "unsupported Windows architecture: $arch"
}

function Invoke-Process([string]$Executable, [string[]]$Arguments) {
  & $Executable @Arguments
  if ($LASTEXITCODE -ne 0) {
    throw "command failed ($LASTEXITCODE): $Executable $($Arguments -join ' ')"
  }
}

function Assert-NoEscape([string]$Root, [string]$Path) {
  $rootFull = [IO.Path]::GetFullPath($Root).TrimEnd([char[]]@("\", "/"))
  $targetFull = [IO.Path]::GetFullPath($Path).TrimEnd([char[]]@("\", "/"))
  if (-not $targetFull.StartsWith($rootFull + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
    throw "unsafe path outside destination: $Path"
  }
}

function Expand-VerifiedArchive([string]$ArchivePath, [string]$Destination) {
  $root = [IO.Path]::GetFullPath($Destination).TrimEnd([char[]]@("\", "/"))
  New-Item -ItemType Directory -Force -Path $root | Out-Null
  Add-Type -AssemblyName System.IO.Compression.FileSystem
  $zip = [IO.Compression.ZipFile]::OpenRead($ArchivePath)
  try {
    foreach ($entry in $zip.Entries) {
      $relative = $entry.FullName
      if ($relative -eq "" -or $relative.EndsWith("/") -or $relative.EndsWith("\")) { continue }
      if ($relative.Contains("..") -or $relative.StartsWith("/") -or $relative.StartsWith("\")) {
        throw "unsafe path in archive: $relative"
      }
      if ($relative -match "^[A-Za-z]:") { throw "unsafe path in archive: $relative" }
      $target = Join-Path $root $relative
      Assert-NoEscape $root $target
      $parent = Split-Path $target -Parent
      New-Item -ItemType Directory -Force -Path $parent | Out-Null
      $stream = $entry.Open()
      try {
        $output = [IO.File]::Create($target)
        try { $stream.CopyTo($output) } finally { $output.Dispose() }
      } finally { $stream.Dispose() }
    }
  } finally { $zip.Dispose() }
}

if ([string]::IsNullOrEmpty($Project) -and $env:GDA_PROJECT) { $Project = $env:GDA_PROJECT }
if (-not [string]::IsNullOrEmpty($Project)) {
  $resolved = Get-Item -LiteralPath $Project -ErrorAction Stop
  if (-not (Test-Path (Join-Path $resolved.FullName "project.godot") -PathType Leaf)) {
    throw "not a Godot project (project.godot missing): $Project"
  }
  $Project = $resolved.FullName
} elseif (-not $NoPlugin -or $SkillsProject) {
  $Project = Find-ProjectRoot (Get-Location).Path
}
if ($SkillsProject -and [string]::IsNullOrEmpty($Project)) {
  throw "-SkillsProject requires a Godot project; pass -Project <dir>"
}

if ($Version -eq "") { $Version = $env:GDA_VERSION }
if ($Version -eq "") { throw "a release version is required; pass -Version <version> or set GDA_VERSION" }
$Version = $Version.Trim() -replace '^v', ''

$platform = Get-Platform
$asset = "gda-$Version-$platform.zip"
if ($Prefix -eq "") { $Prefix = Join-Path $HOME ".godot-autopilot\bin" }
$cacheDir = Join-Path $HOME ".godot-autopilot\cache\cli\$Version\$platform"
$target = Join-Path $Prefix "gda.exe"
New-Item -ItemType Directory -Force -Path $cacheDir | Out-Null

if ($DryRun) {
  Write-Output "[dry-run] bootstrap gda $Version to $target"
  if ($Archive -ne "") { Write-Output "[dry-run] local archive: $Archive" } else { Write-Output "[dry-run] signed release asset: $asset" }
  Write-Output "[dry-run] verify signature and checksum for $asset"
  if (-not [string]::IsNullOrEmpty($Project) -and -not $NoPlugin) {
    Write-Output "[dry-run] $target install plugin --project $Project"
  } else { Write-Output "[dry-run] plugin skipped" }
  if ($Skills) { Write-Output "[dry-run] $target install skills --force" }
  elseif ($SkillsProject) { Write-Output "[dry-run] $target install skills --path $Project\.agents\skills --force" }
  else { Write-Output "[dry-run] skills skipped" }
  exit 0
}

if ($Archive -ne "") {
  if (Test-Path $Archive -PathType Container) {
    $assetSource = Join-Path $Archive $asset
    $sumsSource = Join-Path $Archive "sha256sums.txt"
    $sigSource = Join-Path $Archive "sha256sums.txt.sig"
  } else {
    $assetSource = $Archive
    $archiveDir = Split-Path $Archive -Parent
    $sumsSource = Join-Path $archiveDir "sha256sums.txt"
    $sigSource = Join-Path $archiveDir "sha256sums.txt.sig"
  }
  if (-not (Test-Path $assetSource)) { throw "archive not found: $assetSource" }
  $Sums = $sumsSource
  if (-not (Test-Path $Sums)) {
    throw "checksum file missing: $Sums"
  }
  if (-not (Test-Path $sigSource)) { throw "detached signature missing: $sigSource" }
  Copy-Item -Force $assetSource (Join-Path $cacheDir $asset)
  Copy-Item -Force $sumsSource (Join-Path $cacheDir "sha256sums.txt")
  Copy-Item -Force $sigSource (Join-Path $cacheDir "sha256sums.txt.sig")
} else {
  $assetTag = ""
  foreach ($tag in @("v$Version", "$Version")) {
    try {
      Invoke-WebRequest -Uri "$GithubBase/download/$tag/sha256sums.txt" -OutFile (Join-Path $cacheDir "sha256sums.txt") -UseBasicParsing -TimeoutSec 30
      $assetTag = $tag
      break
    } catch { Write-Warning "signed manifest download failed: $tag" }
  }
  if ($assetTag -eq "") { throw "cannot download signed manifest for gda $Version" }
  try {
    Invoke-WebRequest -Uri "$GithubBase/download/$assetTag/sha256sums.txt.sig" -OutFile (Join-Path $cacheDir "sha256sums.txt.sig") -UseBasicParsing -TimeoutSec 30
  } catch { throw "detached signature is required for gda $Version" }
  try {
    Invoke-WebRequest -Uri "$GithubBase/download/$assetTag/$asset" -OutFile (Join-Path $cacheDir $asset) -UseBasicParsing -TimeoutSec 60
  } catch { throw "download failed for gda $Version (windows-x64)" }
}

if (-not (Get-Command bun -ErrorAction SilentlyContinue)) { throw "bun is required to verify the signed release manifest" }
& bun (Join-Path $ScriptDir "verify_release.ts") (Join-Path $cacheDir "sha256sums.txt") (Join-Path $cacheDir "sha256sums.txt.sig") (Join-Path $cacheDir $asset) $asset
if ($LASTEXITCODE -ne 0) { throw "signed release verification failed ($LASTEXITCODE)" }

$unpack = Join-Path $cacheDir "unpacked"
if (Test-Path $unpack) { Remove-Item -Recurse -Force $unpack }
Expand-VerifiedArchive (Join-Path $cacheDir $asset) $unpack
$bin = Get-ChildItem $unpack -Recurse -File | Where-Object { $_.Name -eq "gda.exe" -or $_.Name -eq "gda" } | Select-Object -First 1
if (-not $bin) { throw "no gda binary in $unpack" }

New-Item -ItemType Directory -Force -Path $Prefix | Out-Null
$tmp = "$target.new-$PID"
$old = ""
Copy-Item -Force $bin.FullName $tmp
if (Test-Path $target) {
  $old = "$target.old-$(Get-Date -UFormat %s)"
  Move-Item -Force $target $old
}
try {
  Move-Item -Force $tmp $target -ErrorAction Stop
} catch {
  if ($old -ne "" -and (Test-Path $old)) { Move-Item -Force $old $target -ErrorAction SilentlyContinue }
  Remove-Item -Force $tmp -ErrorAction SilentlyContinue
  throw "failed to install new binary; previous version was restored"
}

if (-not ($env:GDA_NO_PATH -eq "1")) {
  $userPath = [Environment]::GetEnvironmentVariable("Path", "User")
  $parts = @($userPath -split ";" | Where-Object { $_ -ne "" })
  $prefixKey = $Prefix.TrimEnd([char[]]@("\", "/")).ToLowerInvariant()
  $alreadyPresent = @($parts | Where-Object { $_.TrimEnd([char[]]@("\", "/")).ToLowerInvariant() -eq $prefixKey }).Count -gt 0
  if (-not $alreadyPresent) {
    $newPath = (($parts + $Prefix) -join ";")
    [Environment]::SetEnvironmentVariable("Path", $newPath, "User")
    Write-Output "updated user Path: $newPath"
  }
}

Write-Output "verified and installed gda $Version to $target"

if (-not [string]::IsNullOrEmpty($Project) -and -not $NoPlugin) {
  Invoke-Process $target @("install", "plugin", "--project", $Project)
  if (-not (Test-Path (Join-Path $Project "addons\godot-autopilot\godot-autopilot.gdextension"))) {
    throw "plugin install did not produce addons/godot-autopilot/godot-autopilot.gdextension"
  }
} else { Write-Output "plugin: skipped" }

if ($Skills) {
  Invoke-Process $target @("install", "skills", "--force")
} elseif ($SkillsProject) {
  Invoke-Process $target @("install", "skills", "--force", "--path", (Join-Path $Project ".agents\skills"))
} else { Write-Output "skills: skipped" }

Write-Output "next: $target --version"
