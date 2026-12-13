@echo off
setlocal
cd /d "%~dp0"
call "%~dp0setup_msvc.bat" || exit /b 1
set "VIS_MSBUILD=%VSINSTALLDIR%MSBuild\Current\Bin\MSBuild.exe"
if not exist "%VIS_MSBUILD%" set "VIS_MSBUILD=MSBuild.exe"
if not exist "build" mkdir "build"
if not exist "build\temp" mkdir "build\temp"
set "TEMP=%~dp0build\temp"
set "TMP=%~dp0build\temp"
"%VIS_MSBUILD%" "%~dp0FMLVisualizer.vcxproj" /nologo /m:2 /p:Configuration=Release /p:Platform=x64 /v:minimal %*
exit /b %errorlevel%
