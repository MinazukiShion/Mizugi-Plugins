@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 exit /b 1
if "%MQSDK%"=="" set "MQSDK=D:\Mizuho\mqsdk\mqsdk491a\mqsdk"
set SDK=%MQSDK%
cl /nologo /std:c++17 /EHsc /O2 /W3 /utf-8 /D "_WINDOWS" /LD ^
  /I "%SDK%" /I "%~dp0." ^
  "%~dp0ImportFBX.cpp" ^
  "%~dp0ufbx.c" ^
  "%~dp0..\ExportFBXNative\third_party\miniz\miniz.c" ^
  "%~dp0..\ExportFBXNative\third_party\miniz\miniz_tdef.c" ^
  "%~dp0..\ExportFBXNative\third_party\miniz\miniz_tinfl.c" ^
  "%SDK%\MQPlugin.cpp" ^
  "%SDK%\MQInit.cpp" ^
  "%SDK%\MQBasePlugin.cpp" ^
  "%SDK%\MQWidget.cpp" ^
  "%SDK%\MQSetting.cpp" ^
  /Fe"%~dp0ImportFBX.dll" ^
  /link /NOLOGO
set BUILD_EXIT=%ERRORLEVEL%
echo EXITCODE=%BUILD_EXIT%
exit /b %BUILD_EXIT%
