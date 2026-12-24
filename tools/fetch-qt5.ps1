[CmdletBinding()]
param([ValidateSet('qtbase','qtmultimedia','qttranslations','qttools')][string[]]$Modules=@('qtbase','qtmultimedia','qttranslations'))
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$cache = Join-Path $root '.build-tools\qt'
New-Item -ItemType Directory -Force $cache | Out-Null
$seven = (Get-Command 7z.exe -ErrorAction SilentlyContinue).Source
if (-not $seven) { $seven = "$env:ProgramFiles\7-Zip\7z.exe" }
if (-not (Test-Path -LiteralPath $seven)) { throw '7-Zip is required for the SDK archives.' }
$base = 'https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt5_5152/qt.qt5.5152.win64_msvc2019_64/'
$hashes = [ordered]@{
    qtbase = 'e563de40230295841c2eece26e347de709edc4bf035515cc239cae3c994c9af6'
    qtmultimedia = 'f07053981afe77d4bfba8841470a685b1abd4545c18168d14656fbb4db1aeffe'
    qttranslations = 'f039471d3afb4cbd245d98be0051c59c74bb53e894ee46c2b2c70deddf5b6e69'
    qttools = 'babb583bbbac0e946ad25a2a687b4a3349779d750b1f3de1c4dadbf1c343c3ea'
}
foreach ($entry in $hashes.GetEnumerator()) {
    if ($entry.Key -notin $Modules) { continue }
    $name = "5.15.2-0-202011130602$($entry.Key)-Windows-Windows_10-MSVC2019-Windows-Windows_10-X86_64.7z"
    $file = Join-Path $cache $name
    if (!(Test-Path -LiteralPath $file) -or (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $entry.Value) {
        Write-Host "Retrieving $($entry.Key) from Qt's repository"
        & curl.exe --fail --silent --show-error --location --retry 2 --connect-timeout 20 --max-time 300 --output "$file.pending" "$base$name"
        if ($LASTEXITCODE) { throw "Download failed: $name" }
        if ((Get-FileHash -LiteralPath "$file.pending" -Algorithm SHA256).Hash -ne $entry.Value) { throw "Incorrect SHA-256: $name" }
        Move-Item -LiteralPath "$file.pending" -Destination $file -Force
    }
    & $seven x -y "-o$cache" $file | Out-Null
    if ($LASTEXITCODE) { throw "Could not unpack $name" }
}
$prefix = Join-Path $cache '5.15.2\msvc2019_64'
if (!(Test-Path (Join-Path $prefix 'lib\cmake\Qt5\Qt5Config.cmake'))) { throw "Missing Qt headers/CMake metadata under $prefix" }
@('[Paths]', 'Prefix=..') | Set-Content (Join-Path $prefix 'bin\qt.conf') -Encoding ASCII
Write-Host "Qt5 SDK: $prefix"
