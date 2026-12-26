# Builds build\test.exe, which it runs, and build\fakedrive.exe.
#Requires -Version 7
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

$software = 'HKLM:\SOFTWARE\WOW6432Node'
$winfsp = (Get-ItemProperty "$software\WinFsp" -ErrorAction SilentlyContinue)?.InstallDir
if (-not $winfsp -or -not (Test-Path (Join-Path $winfsp 'inc\winfsp\winfsp.h'))) {
    throw 'WinFsp with its Developer part is not installed. Get it from https://winfsp.dev'
}
$studio = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest `
    -products * -property installationPath -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64
if (-not $studio) { throw 'Visual Studio has no C++ compiler.' }

# Only the paths that are needed. Visual Studio's own vcvars64.bat takes longer
# than the compiler.
$version = (Get-Content "$studio\VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt").Trim()
$tools = "$studio\VC\Tools\MSVC\$version"
$kit = Get-ItemProperty "$software\Microsoft\Microsoft SDKs\Windows\v10.0"
$include = Join-Path $kit.InstallationFolder "Include\$($kit.ProductVersion).0"
$library = Join-Path $kit.InstallationFolder "Lib\$($kit.ProductVersion).0"
$env:INCLUDE = "$tools\include;$include\ucrt;$include\um;$include\shared"
$env:LIB = "$tools\lib\x64;$library\ucrt\x64;$library\um\x64;$(Join-Path $winfsp 'lib')"
$env:PATH = "$tools\bin\Hostx64\x64;$env:PATH"

function Invoke-Tool([string]$Tool, [string[]]$Arguments) {
    & $Tool $Arguments
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

New-Item -ItemType Directory -Force build | Out-Null
# Only what changed. A changed header can reach every file, so it compiles all.
$shared = (Get-ChildItem src\*.h, build.ps1 | Measure-Object LastWriteTime -Maximum).Maximum
$changed = Get-ChildItem src\*.cpp, test\*.cpp | Where-Object {
    $object = Get-Item "build\$($_.BaseName).obj" -ErrorAction SilentlyContinue
    -not $object -or $object.LastWriteTime -lt $_.LastWriteTime -or $object.LastWriteTime -lt $shared
}
if ($changed) {
    Invoke-Tool cl (@('/nologo', '/c', '/std:c++20', '/utf-8', '/permissive-', '/EHsc', '/O2', '/W4', '/WX',
            '/MP', '/DUNICODE', '/D_UNICODE', '/external:W0', '/external:I', (Join-Path $winfsp 'inc'),
            '/Fobuild\') + $changed.FullName)
}
Invoke-Tool link ('/nologo', '/OUT:build\test.exe', 'build\test.obj', 'build\content.obj', 'build\ranges.obj')
Invoke-Tool build\test.exe
Invoke-Tool link (@('/nologo', '/OUT:build\fakedrive.exe', '/DELAYLOAD:winfsp-x64.dll', 'delayimp.lib',
        'advapi32.lib', 'winfsp-x64.lib') + ((Get-ChildItem src\*.cpp).BaseName | ForEach-Object { "build\$_.obj" }))
