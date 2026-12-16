param(
    [string]$Version = "0.1.0"
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"

Write-Host "=== 1. Building C++ Audio Engine & Tests ===" -ForegroundColor Cyan
mingw32-make -j4 all
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$stageOut = "..\..\..\build\PackageOut\"
$stageAbs = Join-Path $PSScriptRoot "build\PackageOut"
if (Test-Path $stageAbs) {
    Remove-Item $stageAbs -Recurse -Force
}

Write-Host "=== 2. Building Refined WPF UI & C# Tests ===" -ForegroundColor Cyan
$msbuild = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319\MSBuild.exe'
& $msbuild src\Desktop\WaveBridge.UI\WaveBridge.UI.csproj /p:Configuration=Release /p:Platform=x64 "/p:OutputPath=$stageOut" /v:minimal
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $msbuild src\Desktop\WaveBridge.UI.Tests\WaveBridge.UI.Tests.csproj /p:Configuration=Release /p:Platform=x64 "/p:OutputPath=$stageOut" /v:minimal
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Copy-Item "build\WaveBridge.Engine.exe" (Join-Path $stageAbs "WaveBridge.Engine.exe") -Force

Write-Host "=== 3. Running C++ Unit & IPC Tests ===" -ForegroundColor Cyan
& .\build\WaveBridge.Tests.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "=== 4. Running C# UI & PipeClient Tests ===" -ForegroundColor Cyan
& (Join-Path $stageAbs "WaveBridge.UI.Tests.exe")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$bundleStage = Join-Path $PSScriptRoot "build\BundleStage"
$distDir = Join-Path $PSScriptRoot "dist"
$zipPath = Join-Path $distDir ("WaveBridge-v{0}-win64.zip" -f $Version)

Write-Host "=== 5. Assembling Self-Contained Bundle ===" -ForegroundColor Cyan
if (Test-Path $bundleStage) {
    Remove-Item $bundleStage -Recurse -Force
}
New-Item -ItemType Directory -Path $bundleStage -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $bundleStage "profiles") -Force | Out-Null
New-Item -ItemType Directory -Path $distDir -Force | Out-Null

Copy-Item (Join-Path $stageAbs "WaveBridge.UI.exe") $bundleStage -Force
Copy-Item "build\WaveBridge.Engine.exe" $bundleStage -Force
$cfg = Join-Path $stageAbs "WaveBridge.UI.exe.config"
if (Test-Path $cfg) {
    Copy-Item $cfg $bundleStage -Force
}
Copy-Item "profiles\*.json" (Join-Path $bundleStage "profiles") -Force
Copy-Item "README.md" $bundleStage -Force
Copy-Item "docs\USERGUIDE.md" $bundleStage -Force

Write-Host "=== 6. Creating Portable ZIP Archive ===" -ForegroundColor Cyan
if (Test-Path $zipPath) {
    Remove-Item $zipPath -Force
}
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory($bundleStage, $zipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)

Write-Host "=== 7. Building Double-Click Windows Installer (.exe) ===" -ForegroundColor Cyan
$setupPayload = Join-Path $PSScriptRoot "src\Desktop\WaveBridge.Setup\WaveBridgePayload.zip"
Copy-Item $zipPath $setupPayload -Force
& $msbuild src\Desktop\WaveBridge.Setup\WaveBridge.Setup.csproj /p:Configuration=Release /p:Platform=x64 /v:minimal
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Remove-Item $setupPayload -Force -ErrorAction SilentlyContinue

# Best-effort sync of unpacked dist\WaveBridge\ folder (skip if user currently has it open)
$bundleRoot = Join-Path $distDir "WaveBridge"
try {
    if (Test-Path $bundleRoot) {
        Remove-Item $bundleRoot -Recurse -Force -ErrorAction Stop
    }
    Copy-Item $bundleStage $bundleRoot -Recurse -Force -ErrorAction Stop
} catch {
    Write-Warning "Skipped updating unpacked dist\WaveBridge\ because files are currently in use. Run WaveBridgeSetup-v$Version-win64.exe to install the updated build."
}

Write-Host ""
Write-Host "Distribution artifacts ready:" -ForegroundColor Green
Get-ChildItem $distDir | Select-Object Name, Length | Format-Table -AutoSize
