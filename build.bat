@echo off
setlocal
set "VSDEV="
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set "VSDEV=%%i"
if not defined VSDEV ( echo Visual Studio introuvable & exit /b 1 )
call "%VSDEV%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
rc /nologo /fo build\app.res src\app.rc || exit /b 1
cl /nologo /std:c++17 /utf-8 /O2 /GL /MT /EHsc /W3 /DUNICODE /D_UNICODE /Fobuild\ /Febuild\ZerkoCleaner.exe ^
   src\main.cpp src\engine.cpp build\app.res ^
   /link /LTCG /SUBSYSTEM:WINDOWS /MANIFEST:NO /OPT:REF /OPT:ICF || exit /b 1
copy /y build\ZerkoCleaner.exe ZerkoCleaner.exe >nul
echo OK : %~dp0ZerkoCleaner.exe
