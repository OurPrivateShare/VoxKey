param(
    [Parameter(Mandatory=$true)][string]$GccBin,
    [string]$Bash = "$env:ProgramFiles\Git\bin\bash.exe",
    [string]$Gpg = "$env:ProgramFiles\Git\usr\bin\gpg.exe",
    [ValidateRange(1,8)][int]$Jobs = 3
)
$ErrorActionPreference='Stop'
if (!(Test-Path -LiteralPath (Join-Path $GccBin 'gcc.exe'))) {throw "Provide the x64 MinGW compiler bin directory."}
$env:PYTHONDONTWRITEBYTECODE='1'
Push-Location -LiteralPath $PSScriptRoot
try {
    & python ./fetch_source.py $Gpg
    if ($LASTEXITCODE) {throw 'Official FFmpeg source verification failed.'}
    & python ./fetch_make.py
    if ($LASTEXITCODE) {throw 'MSYS make verification failed.'}
    $env:VOXKEY_GCC_BIN=(Resolve-Path -LiteralPath $GccBin).Path
    $env:JOBS=[string]$Jobs
    & $Bash --noprofile --norc -c 'set -eu; export PATH="$(cygpath -u "$VOXKEY_GCC_BIN"):/usr/bin:$PATH"; export MAKE="$PWD/.work/make.exe" TMPDIR="$PWD/.work" LC_ALL=C; bash ./build-native.sh'
    if ($LASTEXITCODE) {throw 'Local media helper build failed.'}
} finally {Pop-Location}
