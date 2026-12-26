# Builds CafeDeckPilot.wps with devkitPro (default folder: C:\devkitPro).
# If yours is somewhere else: .\build.ps1 -DevkitPro D:\devkitPro
param([string]$DevkitPro = 'C:\devkitPro')
$bash = Join-Path $DevkitPro 'msys2\usr\bin\bash.exe'
if (-not (Test-Path $bash)) { Write-Error "devkitPro was not found in $DevkitPro"; exit 1 }
$src = ($PSScriptRoot -replace '\\', '/')
$env:MSYSTEM = 'MSYS'; $env:CHERE_INVOKING = '1'
# make does not support spaces in paths: it is built in a temporary copy
& $bash --login -c "export DEVKITPRO=/opt/devkitpro DEVKITPPC=/opt/devkitpro/devkitPPC PATH=/opt/devkitpro/tools/bin:/opt/devkitpro/devkitPPC/bin:/usr/bin; T=/tmp/cafedeckpilot; mkdir -p `$T && rm -rf `$T/src `$T/lib && cp -r '$src/src' '$src/lib' '$src/Makefile' `$T/ && make -C `$T -j4 && cp `$T/CafeDeckPilot.wps '$src/'"
exit $LASTEXITCODE
