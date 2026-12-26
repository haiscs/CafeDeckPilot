# Builds CafeDeckPilot.exe and leaves it in the main folder. Close the window first if it is open.
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
# The compiler embeds the source paths in the .exe: shorten them so it does not reveal the user name
$home_ = [Environment]::GetFolderPath('UserProfile')
$cargo = if ($env:CARGO_HOME) { $env:CARGO_HOME } else { "$home_\.cargo" }
$sep = [char]0x1f
$env:CARGO_ENCODED_RUSTFLAGS = @("--remap-path-prefix=$home_=home", "--remap-path-prefix=$cargo=cargo", "--remap-path-prefix=$PSScriptRoot=app") -join $sep
# The GNU toolchain brings its own linker, so Visual Studio isn't needed
$toolchain = 'stable-x86_64-pc-windows-gnu'
if (-not ((rustup toolchain list) -match $toolchain)) { rustup toolchain install $toolchain --profile minimal }
cargo "+$toolchain" build --release
if ($LASTEXITCODE) { exit 1 }
$tmp = Join-Path $PSScriptRoot 'target\CafeDeckPilot.exe'
Copy-Item target\release\CafeDeckPilot.exe $tmp -Force
python resources.py $tmp
if ($LASTEXITCODE) { exit 1 }
$text = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes($tmp))
if ($text.Contains($home_)) { Write-Error 'The .exe contains the path of the user folder'; exit 1 }
Copy-Item $tmp ..\CafeDeckPilot.exe -Force
'Done: CafeDeckPilot.exe'
