@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
set "probeDir=%TEMP%\El1xr-TimestampProbe-%RANDOM%"
mkdir "%probeDir%"
if errorlevel 1 exit /b 1
pushd "%probeDir%"
cl /nologo /O2 /W4 /EHsc /std:c++17 /Fe:TimestampProbe.exe "%~dp0TimestampProbe.cpp" /link d3d12.lib dxgi.lib d3dcompiler.lib
if errorlevel 1 exit /b 1
for %%I in (1 2 3) do (
    TimestampProbe.exe >"%probeDir%\timestamp-probe-%%I.csv" 2>"%probeDir%\timestamp-probe-%%I.log"
    if errorlevel 1 exit /b 1
)
echo Probe outputs: %probeDir%
popd
exit /b 0
