param(
    [switch]$RunTests
)

$ErrorActionPreference = 'Stop'
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"

Write-Host "=== Building C++ Audio Engine & Tests ===" -ForegroundColor Cyan
mingw32-make -j4 all
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "=== Building WPF UI & C# Tests ===" -ForegroundColor Cyan
$msbuild = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319\MSBuild.exe'
& $msbuild src\Desktop\WaveBridge.UI\WaveBridge.UI.csproj /p:Configuration=Release /p:Platform=x64 /v:minimal
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $msbuild src\Desktop\WaveBridge.UI.Tests\WaveBridge.UI.Tests.csproj /p:Configuration=Release /p:Platform=x64 /v:minimal
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Copy-Item build\WaveBridge.Engine.exe build\Desktop\WaveBridge.Engine.exe -Force

if ($RunTests) {
    Write-Host "=== Running C++ Unit & IPC Tests ===" -ForegroundColor Cyan
    & .\build\WaveBridge.Tests.exe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    Write-Host "=== Running C# UI & PipeClient Tests ===" -ForegroundColor Cyan
    & .\build\Desktop\WaveBridge.UI.Tests.exe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

Write-Host "Build complete: build\Desktop\WaveBridge.UI.exe" -ForegroundColor Green
