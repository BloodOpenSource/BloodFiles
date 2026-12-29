#requires -Version 5.1
<#
.SYNOPSIS
Build the BloodFiles Windows release: console/CLI executable, GUI executable,
portable zip and Inno Setup installer.

.DESCRIPTION
Run from any directory after activating the Blood/LLVM environment
(source ~/.capy/work/blood-env.sh in Git Bash, or set BLOOD_CC / PATH).
Outputs:
  build\bloodfiles.exe              console executable (CLI + desktop UI)
  build\BloodFiles Desktop.exe  GUI-subsystem executable (no console window)
  dist\BloodFiles-<version>-win64.zip
  dist\BloodFiles-Setup-<version>.exe
#>
param(
    [string]$Version = "",
    [string]$Blood = "",
    [string]$Iscc = "",
    [switch]$SkipTests,
    [switch]$SkipLint,
    [switch]$SkipInstaller,
    [switch]$SkipPortable
)

$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $PSScriptRoot
Set-Location $ProjectRoot

function Find-Executable {
    param([string]$Name, [string[]]$Candidates)
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($candidate in $Candidates) {
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }
    return ""
}

if (-not $Blood) {
    $Blood = Find-Executable -Name "blood" -Candidates @(
        (Join-Path $env:LOCALAPPDATA "Programs\Blood\bin\blood.exe"),
        (Join-Path $env:LOCALAPPDATA "Programs\Blood\bin\blood")
    )
}
if (-not $Blood) {
    throw "blood was not found. Source ~/.capy/work/blood-env.sh (Git Bash) or add Blood to PATH."
}

if (-not $Iscc) {
    $Iscc = Find-Executable -Name "ISCC.exe" -Candidates @(
        "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
        "C:\Program Files\Inno Setup 6\ISCC.exe"
    )
}

if (-not $Version) {
    $manifest = Get-Content -Raw -LiteralPath (Join-Path $ProjectRoot "package.blood")
    $match = [regex]::Match($manifest, 'version\s*:\s*"([0-9]+\.[0-9]+\.[0-9]+)"')
    if (-not $match.Success) { throw "Could not read version from package.blood" }
    $Version = $match.Groups[1].Value
}
Write-Host "BloodFiles Windows build $Version"
Write-Host "  blood: $Blood"
if ($Iscc) { Write-Host "  ISCC:  $Iscc" }

if (-not $env:BLOOD_CC) {
    $clang = Find-Executable -Name "clang.exe" -Candidates @(
        (Join-Path $env:USERPROFILE ".capy\work\llvm\clang+llvm-21.1.8-x86_64-pc-windows-msvc\bin\clang.exe")
    )
    if ($clang) {
        $env:BLOOD_CC = $clang
    } else {
        Write-Warning "BLOOD_CC is not set and clang.exe was not found on PATH. Blood may fail to link."
    }
}

function Invoke-Blood {
    param([string[]]$Arguments)
    & $Blood @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "blood $($Arguments -join ' ') failed with exit code $LASTEXITCODE"
    }
}

Invoke-Blood @("check")
if (-not $SkipLint) { Invoke-Blood @("lint") }
if (-not $SkipTests) { Invoke-Blood @("test") }

$buildDir = Join-Path $ProjectRoot "build"
$distDir = Join-Path $ProjectRoot "dist"
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
New-Item -ItemType Directory -Force -Path $distDir | Out-Null

$cliExe = Join-Path $buildDir "bloodfiles.exe"
$guiExe = Join-Path $buildDir "BloodFiles Desktop.exe"
if (Test-Path -LiteralPath $cliExe) { Remove-Item -Force -LiteralPath $cliExe }
if (Test-Path -LiteralPath $guiExe) { Remove-Item -Force -LiteralPath $guiExe }
Invoke-Blood @("build", "bloodfiles.app.main", "--release", "-o", $cliExe)
if (-not (Test-Path -LiteralPath $cliExe)) { throw "Build did not produce $cliExe" }

Copy-Item -Force -LiteralPath $cliExe -Destination $guiExe

# Patch the GUI copy's PE optional header subsystem from CUI (3) to WINDOWS_GUI (2)
# so launching BloodFiles Desktop.exe from Explorer does not open a console window.
function Set-PeSubsystem {
    param([string]$Path, [UInt16]$Subsystem)
    $bytes = [System.IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -lt 0x100) { throw "$Path is too small to be a PE executable" }
    $peOffset = [BitConverter]::ToInt32($bytes, 0x3C)
    if ($peOffset -lt 0 -or $peOffset + 24 -gt $bytes.Length) { throw "$Path has an invalid PE header offset" }
    if ($bytes[$peOffset] -ne 0x50 -or $bytes[$peOffset + 1] -ne 0x45) { throw "$Path is not a PE executable" }
    $optionalOffset = $peOffset + 24
    $magic = [BitConverter]::ToUInt16($bytes, $optionalOffset)
    if ($magic -ne 0x10B -and $magic -ne 0x20B) { throw "$Path has an unsupported PE optional header magic" }
    $subsystemOffset = $optionalOffset + 68
    $bytes[$subsystemOffset] = [byte]($Subsystem -band 0xFF)
    $bytes[$subsystemOffset + 1] = [byte](($Subsystem -shr 8) -band 0xFF)
    for ($i = 0; $i -lt 4; $i++) { $bytes[$optionalOffset + 64 + $i] = 0 }
    [System.IO.File]::WriteAllBytes($Path, $bytes)
}
Set-PeSubsystem -Path $guiExe -Subsystem 2

$cliInfo = Get-Item -LiteralPath $cliExe
$guiInfo = Get-Item -LiteralPath $guiExe
Write-Host ("Built {0} ({1:N0} bytes, console subsystem)" -f $cliInfo.Name, $cliInfo.Length)
Write-Host ("Built {0} ({1:N0} bytes, Windows GUI subsystem)" -f $guiInfo.Name, $guiInfo.Length)

if (-not $SkipPortable) {
    $zipPath = Join-Path $distDir "BloodFiles-$Version-win64.zip"
    if (Test-Path -LiteralPath $zipPath) { Remove-Item -Force -LiteralPath $zipPath }
    $stage = Join-Path $buildDir "portable"
    if (Test-Path -LiteralPath $stage) { Remove-Item -Recurse -Force -LiteralPath $stage }
    New-Item -ItemType Directory -Force -Path $stage | Out-Null
    Copy-Item -LiteralPath $guiExe -Destination (Join-Path $stage "BloodFiles Desktop.exe")
    Copy-Item -LiteralPath $cliExe -Destination (Join-Path $stage "bloodfiles.exe")
    Copy-Item -LiteralPath (Join-Path $ProjectRoot "readme.md") -Destination (Join-Path $stage "readme.md")
    $stageAssets = Join-Path $stage "assets"
    New-Item -ItemType Directory -Force -Path $stageAssets | Out-Null
    Copy-Item -LiteralPath (Join-Path $ProjectRoot "assets\bloodfiles.ico") -Destination (Join-Path $stageAssets "bloodfiles.ico")
    Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zipPath -Force
    Write-Host "Built portable archive: $zipPath"
}

if (-not $SkipInstaller) {
    if (-not $Iscc) {
        throw "ISCC.exe (Inno Setup 6) was not found. Install Inno Setup 6 or pass -Iscc <path>."
    }
    $iss = Join-Path $ProjectRoot "installer\bloodfiles.iss"
    & $Iscc "/DMyAppVersion=$Version" $iss
    if ($LASTEXITCODE -ne 0) { throw "ISCC failed with exit code $LASTEXITCODE" }
    $setup = Join-Path $distDir "BloodFiles-Setup-$Version.exe"
    if (-not (Test-Path -LiteralPath $setup)) { throw "Installer was not created at $setup" }
    $setupInfo = Get-Item -LiteralPath $setup
    Write-Host ("Built installer: {0} ({1:N0} bytes)" -f $setupInfo.FullName, $setupInfo.Length)
}

Write-Host "Windows build complete."
