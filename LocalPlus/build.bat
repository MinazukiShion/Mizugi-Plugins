@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 exit /b 1
if not defined SDK set SDK=D:\Mizuho\mqsdk\mqsdk491a\mqsdk
cl /nologo /std:c++17 /EHsc /O2 /W4 /utf-8 /D "_WINDOWS" /LD /I "%SDK%" "%~dp0LocalPlus.cpp" "%SDK%\MQPlugin.cpp" "%SDK%\MQInit.cpp" "%SDK%\MQBasePlugin.cpp" "%SDK%\MQWidget.cpp" "%SDK%\MQSetting.cpp" /Fe"%~dp0LocalPlus.dll" /link /NOLOGO user32.lib gdi32.lib
exit /b %ERRORLEVEL%
