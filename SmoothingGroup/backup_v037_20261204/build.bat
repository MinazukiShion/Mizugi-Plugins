@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
set SDK=D:\Mizuho\mqsdk\mqsdk491a\mqsdk
cl /nologo /std:c++17 /EHsc /O2 /W3 /utf-8 /D "_WINDOWS" /LD ^
  /I "%SDK%" /I "D:\Mizuho\common" ^
  D:\Mizuho\sg_plugin\SmoothingGroup.cpp ^
  "%SDK%\MQPlugin.cpp" ^
  "%SDK%\MQInit.cpp" ^
  "%SDK%\MQBasePlugin.cpp" ^
  "%SDK%\MQWidget.cpp" ^
  "%SDK%\MQSetting.cpp" ^
  "%SDK%\MQ3DLib.cpp" ^
  "%SDK%\MQSelectOperation.cpp" ^
  /FeD:\Mizuho\sg_plugin\SmoothingGroup.dll ^
  /link /NOLOGO comdlg32.lib
echo EXITCODE=%ERRORLEVEL%
