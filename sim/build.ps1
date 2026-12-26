# Builds the simulator with Visual Studio (C++ build tools) and runs every test. Usage: .\build.ps1 [-NoTests]
param([switch]$NoTests)
$ErrorActionPreference = 'Stop'
$where = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $where -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { Write-Error 'The Visual Studio C++ build tools were not found'; exit 1 }
$out = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$src = Join-Path $PSScriptRoot '..\plugin\src'
$files = @("$PSScriptRoot\sim.cpp") + ('session', 'crypto', 'logfile', 'paths' | ForEach-Object { "$src\$_.cpp" })
$list = ($files | ForEach-Object { "`"$_`"" }) -join ' '
# A clean PATH: vcvars64.bat fails when the one of the system has stray quotes
$bat = Join-Path $out 'build.bat'
"@set `"PATH=$env:SystemRoot\System32;$env:SystemRoot`"`r`n@call `"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul 2>nul`r`n@cd /d `"$out`"`r`n@cl /nologo /std:c++20 /EHsc /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /D_SILENCE_ALL_CXX20_DEPRECATION_WARNINGS /Fe:sim.exe $list ws2_32.lib" | Set-Content $bat -Encoding Default
& cmd /c "`"$bat`""
if ($LASTEXITCODE) { exit 1 }
if ($NoTests) { exit 0 }
$env:PYTHONIOENCODING = 'utf-8'
python "$PSScriptRoot\test_protocol.py" "$out\sim.exe"
if ($LASTEXITCODE) { exit 1 }
python "$PSScriptRoot\test_app.py" "$out\sim.exe" "$PSScriptRoot\..\CafeDeckPilot.exe"
exit $LASTEXITCODE
