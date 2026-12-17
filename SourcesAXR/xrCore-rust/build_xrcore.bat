@echo off
setlocal

set CFG=%~1
if "%CFG%"=="" set CFG=Release

set ROOT=%~dp0
set PROFILE=debug
set EXTRA=
set BINDIR=%ROOT%..\..\OutputDirectory\Binaries\%CFG%\
set LIBDIR=%ROOT%..\..\OutputDirectory\Libraries\%CFG%\

if /I "%CFG%"=="Release" (
  set PROFILE=release
  set EXTRA=--release
  set BINDIR=%ROOT%..\..\..\game\bin\
)
if /I "%CFG%"=="Debug" set BINDIR=%ROOT%..\..\OutputDirectory\Binaries\Debug\
if /I "%CFG%"=="Mixed" set BINDIR=%ROOT%..\..\OutputDirectory\Binaries\Mixed\

if not exist "%LIBDIR%" mkdir "%LIBDIR%"
if not exist "%BINDIR%" mkdir "%BINDIR%"

set XR_XRCORE_CONFIG=%CFG%
"%USERPROFILE%\.cargo\bin\cargo.exe" build -p xr-core-cxx --manifest-path "%ROOT%Cargo.toml" %EXTRA%
if errorlevel 1 exit /b 1

copy /Y "%ROOT%target\%PROFILE%\xrCore.dll" "%BINDIR%xrCore.dll" >nul
if errorlevel 1 exit /b 1
copy /Y "%ROOT%target\%PROFILE%\xrCore.pdb" "%BINDIR%xrCore.pdb" >nul
if errorlevel 1 exit /b 1

exit /b 0

