[CmdletBinding()]
param()
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$dest=Join-Path $root '.build-tools\qt-sources'
New-Item -Force -ItemType Directory $dest | Out-Null
$pins=@{
  qtbase='909fad2591ee367993a75d7e2ea50ad4db332f05e1c38dd7a5a274e156a4e0f8'
  qttranslations='d5788e86257b21d5323f1efd94376a213e091d1e5e03b45a95dd052b5f570db8'
  qtmultimedia='0c3758810e5131aabcf76e4965e4c18b8911af54d9edd9305d2a8278d8346df5'
}
foreach ($key in $pins.Keys) {
  $name="$key-everywhere-src-5.15.2.tar.xz"
  $path=Join-Path $dest $name
  if ((Test-Path -LiteralPath $path) -and (Get-FileHash $path -Algorithm SHA256).Hash -eq $pins[$key]) {continue}
  & curl.exe --fail --silent --show-error --location --retry 2 --connect-timeout 20 --max-time 300 --output "$path.pending" "https://download.qt.io/archive/qt/5.15/5.15.2/submodules/$name"
  if ($LASTEXITCODE -or (Get-FileHash "$path.pending" -Algorithm SHA256).Hash -ne $pins[$key]) {throw "Unverified Qt source: $name"}
  Move-Item -LiteralPath "$path.pending" -Destination $path -Force
}
