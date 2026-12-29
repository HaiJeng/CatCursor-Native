$ErrorActionPreference = 'Stop'
$projDir = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $projDir 'build\tests'
$tmpDir = Join-Path $buildDir 'tmp'
New-Item -ItemType Directory -Force -Path $buildDir, $tmpDir | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
if (!(Test-Path $vcvars)) { throw "Could not find vcvars64.bat at $vcvars" }

$bat = Join-Path $buildDir 'compile-cursor-safety.bat'
@"
@echo off
set TEMP=$tmpDir
set TMP=$tmpDir
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cl.exe /nologo /std:c++20 /EHsc /MT /utf-8 /W4 /DUNICODE /D_UNICODE /DNDEBUG ^
  /Fo"$buildDir\cursor_safety_test.obj" /Fe"$buildDir\cursor_safety_test.exe" ^
  "$projDir\tests\cursor_safety_test.cpp" ^
  /link /SUBSYSTEM:CONSOLE
"@ | Set-Content -Path $bat -Encoding ASCII

cmd /c "`"$bat`""
if ($LASTEXITCODE -ne 0) { throw "Test build failed with exit code $LASTEXITCODE" }
& (Join-Path $buildDir 'cursor_safety_test.exe')
exit $LASTEXITCODE
