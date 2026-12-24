[CmdletBinding()]
param([string]$QtPrefix,[string]$TranscribeSource,[string]$BuildDir,[int]$Jobs=4,[switch]$NoTests)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot\..").Path
if (!$BuildDir) {$BuildDir="$root\.build-tools\windows-build"}
if (!$QtPrefix) {$QtPrefix="$root\.build-tools\qt\5.15.2\msvc2019_64"}
$vswhere=Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) {throw 'MSVC x64 compiler not found.'}
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64'
if (!(Test-Path "$QtPrefix\lib\cmake\Qt5Multimedia\Qt5MultimediaConfig.cmake")) {throw 'Qt SDK unavailable. Run tools\fetch-qt5.ps1 first.'}
$env:Path="$QtPrefix\bin;$env:Path"
$argsCmake=@('-S',$root,'-B',$BuildDir,'-G','Ninja',"-DCMAKE_PREFIX_PATH=$QtPrefix",'-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER=cl','-DCMAKE_CXX_COMPILER=cl','-DVOXKEY_WITH_ENGINE=ON')
if ($TranscribeSource) {$argsCmake+="-DVOXKEY_TRANSCRIBE_SOURCE=$TranscribeSource"}
& cmake @argsCmake
if($LASTEXITCODE){throw 'CMake configuration failed'}
& cmake --build $BuildDir --parallel $Jobs
if($LASTEXITCODE){throw 'Native build failed'}
if (!$NoTests) {
  $env:QT_QPA_PLATFORM='offscreen'
  Push-Location $BuildDir
  try { & ctest --output-on-failure; if ($LASTEXITCODE) {throw 'CTest failed'} }
  finally {Pop-Location}
}
