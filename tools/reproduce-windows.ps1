[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$Tag,[Parameter(Mandatory=$true)][string]$MinGWBin,
      [Parameter(Mandatory=$true)][string]$TranscribeSource,[string]$QtPrefix,[int]$Jobs=3,
      [string]$VCRedist,[string]$UCRedist,[string]$MediaBundle,[string]$MediaSha256)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot\..").Path
if(!$QtPrefix){$QtPrefix="$root\.build-tools\qt\5.15.2\msvc2019_64"}
$native="$root\.build-tools\replica-engine";$gui="$root\.build-tools\replica-gui";$probe="$root\.build-tools\replica-probe"
function Run([string]$Command,[string[]]$Arguments) {
  & $Command @Arguments
  if($LASTEXITCODE){throw "Failed ($LASTEXITCODE): $Command"}
}
# No destructive cleanup: CMake caches are separated by ABI and we never reuse a package name.
if (Test-Path "$root\dist\VoxKey-$Tag-windows-x64.zip") {throw 'Tag already used. Pick a new candidate tag.'}
foreach ($f in "$MinGWBin\gcc.exe","$MinGWBin\g++.exe","$QtPrefix\bin\Qt5Core.dll","$TranscribeSource\CMakeLists.txt"){
  if (!(Test-Path -LiteralPath $f)) {throw "Missing build input: $f"}
}
if ((& "$MinGWBin\g++.exe" -dumpmachine) -notlike 'x86_64-*-mingw32'){throw 'A MinGW x86_64 toolchain is required.'}
$vswhere=Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs){throw 'Visual Studio C++ Build Tools missing'}
if(!$VCRedist){
 $d=Get-ChildItem "$vs\VC\Redist\MSVC" -Directory | Where-Object {$_.Name -match '^\d+(\.\d+)+$'} | Sort-Object {[Version]$_.Name} -Descending | Select-Object -First 1
 $VCRedist=(Get-ChildItem "$($d.FullName)\x64" -Directory -Filter 'Microsoft.VC*.CRT' | Select-Object -First 1).FullName
}
if(!$UCRedist){
 $sdk=Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Windows Kits\10\Redist'
 $d=Get-ChildItem $sdk -Directory | Where-Object {$_.Name -match '^\d+(\.\d+)+$' -and (Test-Path "$($_.FullName)\ucrt\DLLs\x64\ucrtbase.dll")} | Sort-Object {[Version]$_.Name} -Descending | Select-Object -First 1
 $UCRedist="$($d.FullName)\ucrt\DLLs\x64"
}
$env:Path="$QtPrefix\bin;$MinGWBin;$env:Path";$env:QT_QPA_PLATFORM='offscreen'
$py=(Get-Command python.exe).Source;$cm=(Get-Command cmake.exe).Source;$ct=(Get-Command ctest.exe).Source
Run $py @("$root\tools\fetch_auxiliary.py",'earshot','silero')
Run $cm @('-S',"$root\engine",'-B',$native,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',"-DCMAKE_C_COMPILER=$MinGWBin\gcc.exe","-DCMAKE_CXX_COMPILER=$MinGWBin\g++.exe","-DVOXKEY_TRANSCRIBE_SOURCE=$TranscribeSource",'-DBUILD_TESTING=ON')
Run $cm @('--build',$native,'--parallel',"$Jobs")
Run $ct @('--test-dir',$native,'--output-on-failure')
$worker="$native\bin\VoxKeyEngine.exe"
Run $worker @('--version')
Run $worker @('--devices','--json')
$workerSha=(Get-FileHash -LiteralPath $worker -Algorithm SHA256).Hash
Run $cm @('-S',$root,'-B',$gui,'-G','Visual Studio 17 2022','-A','x64',"-DCMAKE_PREFIX_PATH=$QtPrefix",'-DVOXKEY_WITH_ENGINE=OFF','-DBUILD_TESTING=ON')
Run $cm @('--build',$gui,'--config','Release','--parallel',"$Jobs")
Run $ct @('--test-dir',$gui,'-C','Release','--output-on-failure')
Run $cm @('-S',"$root\tools\qt_probe",'-B',$probe,'-G','Visual Studio 17 2022','-A','x64',"-DCMAKE_PREFIX_PATH=$QtPrefix")
Run $cm @('--build',$probe,'--config','Release','--parallel',"$Jobs")
$env:PYTHONDONTWRITEBYTECODE='1'
$pack=@("$root\tools\package_windows.py",'--gui',"$gui\bin\Release\VoxKey.exe",'--worker',$worker,'--worker-sha256',$workerSha,'--qt',$QtPrefix,'--vc-crt',$VCRedist,'--ucrt',$UCRedist,'--asr-source',$TranscribeSource,'--mingw-bin',$MinGWBin,'--tag',$Tag)
if($MediaBundle -or $MediaSha256){
 if(!$MediaBundle -or !$MediaSha256){throw 'Pass both MediaBundle and the digest of the verified project-built helper'}
 $pack+=@('--media-bundle',$MediaBundle,'--media-sha256',$MediaSha256)
}
Run $py $pack
Run $py @("$root\tools\verify_windows.py","$root\dist\VoxKey-$Tag-windows-x64",'--report',"$root\.build-tools\$Tag-verification.json",'--qt-probe',"$probe\Release\qt-package-probe.exe")
