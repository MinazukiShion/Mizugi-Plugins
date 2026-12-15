@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 exit /b 1
set ROOT=%~dp0..
set OUT=%~dp0bin
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /std:c++17 /EHsc /O2 /W3 /utf-8 /D "_WINDOWS" /D NOMINMAX ^
  /I "%~dp0mock" /I "%ROOT%" ^
  "%~dp0import_transform_regression.cpp" "%ROOT%\ufbx.c" ^
  /Fe"%OUT%\import_transform_regression.exe" /link /NOLOGO || exit /b 1
if "%~1"=="" (
  echo usage: build_and_run.bat path\to\file.fbx
  exit /b 2
)
"%OUT%\import_transform_regression.exe" "%~1"
exit /b %ERRORLEVEL%
