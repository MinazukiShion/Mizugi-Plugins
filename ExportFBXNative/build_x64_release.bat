
@echo off
setlocal

echo ==========================================
echo ExportFBXNative v2.7 - MSVC Build
echo ==========================================

REM Visual Studio 18 Community
set "VSROOT=C:\Program Files\Microsoft Visual Studio\18\Community"
set "VCVARS=%VSROOT%\VC\Auxiliary\Build\vcvars64.bat"

REM Metasequoia SDK
set "SDK=D:\Mizuho\mqsdk\mqsdk491a\mqsdk"

REM Source and output
set "SRC=%~dp0ExportFBXNative.cpp"
set "OUT=%~dp0x64\Release"

if not exist "%VCVARS%" (
    echo ERROR: vcvars64.bat not found.
    echo Check Visual Studio installation path.
    pause
    exit /b 1
)

if not exist "%SDK%\MQBasePlugin.h" (
    echo ERROR: Metasequoia SDK not found.
    echo SDK=%SDK%
    pause
    exit /b 1
)

if not exist "%SRC%" (
    echo ERROR: ExportFBXNative.cpp not found.
    echo SRC=%SRC%
    pause
    exit /b 1
)

call "%VCVARS%"
if errorlevel 1 (
    echo ERROR: MSVC environment initialization failed.
    pause
    exit /b 1
)

where cl
if errorlevel 1 (
    echo ERROR: cl.exe not found.
    pause
    exit /b 1
)

if not exist "%OUT%" mkdir "%OUT%"

echo.
echo Compiling ExportFBXNative v2.10...

cl /nologo /std:c++17 /EHsc /O2 /W3 /utf-8 /D "_WINDOWS" /LD ^
  /I "%SDK%" ^
  "%SRC%" ^
  "%~dp0third_party\miniz\miniz.c" ^
  "%~dp0third_party\miniz\miniz_tdef.c" ^
  "%~dp0third_party\miniz\miniz_tinfl.c" ^
  "%SDK%\MQPlugin.cpp" ^
  "%SDK%\MQInit.cpp" ^
  "%SDK%\MQBasePlugin.cpp" ^
  "%SDK%\MQWidget.cpp" ^
  "%SDK%\MQSetting.cpp" ^
  "%SDK%\MQ3DLib.cpp" ^
  /Fe"%OUT%\ExportFBXNative.dll" ^
  /link /NOLOGO shlwapi.lib

set "BUILD_RESULT=%ERRORLEVEL%"

echo.
if "%BUILD_RESULT%"=="0" (
    echo ==========================================
    echo BUILD SUCCESS
    echo Output: %OUT%\ExportFBXNative.dll
    echo ==========================================
) else (
    echo ==========================================
    echo BUILD FAILED
    echo Error code: %BUILD_RESULT%
    echo ==========================================
)

pause
exit /b %BUILD_RESULT%
