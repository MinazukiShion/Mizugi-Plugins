@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if not defined SDK set SDK=D:\Mizuho\mqsdk\mqsdk491a\mqsdk
set ROOT=%~dp0..
cl /nologo /std:c++17 /EHsc /O2 /W4 /utf-8 /D "_WINDOWS" /LD /I "%SDK%" /I "%ROOT%\common" "%~dp0MizugiUV.cpp" "%~dp0UVAlgorithms.cpp" "%SDK%\MQPlugin.cpp" "%SDK%\MQInit.cpp" "%SDK%\MQBasePlugin.cpp" "%SDK%\MQWidget.cpp" "%SDK%\MQSetting.cpp" "%SDK%\MQ3DLib.cpp" "%SDK%\MQSelectOperation.cpp" /Fe"%~dp0MizugiUV.dll" /link /NOLOGO
exit /b %ERRORLEVEL%
