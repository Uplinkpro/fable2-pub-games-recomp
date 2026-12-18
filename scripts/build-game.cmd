@echo off
rem Configures and builds the recompiled game (fablepub) against the installed ReXGlue SDK.
rem Usage: scripts\build-game.cmd [Debug|Release|RelWithDebInfo] [configure-only|player]
rem "player" builds without the testing hooks (src\diag_hooks.cpp: scripted input, the fixed random
rem seed, fscommand logging) into its own tree, out\build\win-amd64-player; package-release.ps1 uses it.
rem The build runs `rexglue codegen` first when the manifest or XEX changed.
setlocal

set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=Debug"

set "ROOT=%~dp0.."
set "VSROOT=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
set "LLVMBIN=C:\Program Files\LLVM\bin"
set "REXSDK=%ROOT%\third_party\rexglue-sdk\out\install\win-amd64"

if not exist "%LLVMBIN%\clang++.exe" (
  echo error: LLVM not found at "%LLVMBIN%". Install it with: winget install --id LLVM.LLVM --version 22.1.8 --exact
  exit /b 1
)
if not exist "%REXSDK%\bin\rexglue.exe" (
  echo error: ReXGlue SDK not installed. Run scripts\build-rexglue.cmd first.
  exit /b 1
)

call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=%LLVMBIN%;%REXSDK%\bin;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"

cd /d "%ROOT%" || exit /b 1

set "BUILD=out\build\win-amd64"
set "DIAG=ON"
if /i "%~2"=="player" (set "BUILD=out\build\win-amd64-player"& set "DIAG=OFF")

cmake --preset win-amd64 -B "%BUILD%" "-DCMAKE_PREFIX_PATH=%REXSDK%" "-DFABLEPUB_DIAG_HOOKS=%DIAG%" || exit /b 1
if /i "%~2"=="configure-only" exit /b 0

cmake --build "%BUILD%" --config %CONFIG% || exit /b 1

echo.
echo Built %BUILD%\%CONFIG%\fablepub.exe
