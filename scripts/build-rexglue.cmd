@echo off
rem Builds and installs the ReXGlue SDK (third_party\rexglue-sdk) with LLVM Clang 20+.
rem Usage: scripts\build-rexglue.cmd [configure-only]
setlocal

set "VSROOT=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
set "LLVMBIN=C:\Program Files\LLVM\bin"

if not exist "%LLVMBIN%\clang++.exe" (
  echo error: LLVM not found at "%LLVMBIN%". Install it with: winget install --id LLVM.LLVM --version 22.1.8 --exact
  exit /b 1
)

rem MSVC STL, CRT and Windows SDK for clang's msvc target.
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

rem LLVM 22 must win over the Clang 19 that ships with VS 2022.
set "PATH=%LLVMBIN%;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"

cd /d "%~dp0..\third_party\rexglue-sdk" || exit /b 1

rem Apply our SDK patches (patches\rexglue\*.patch) unless they are already in.
for %%P in ("%~dp0..\patches\rexglue\*.patch") do (
  git apply --reverse --check "%%~fP" >nul 2>&1 || (
    echo Applying %%~nxP
    git apply "%%~fP" || exit /b 1
  )
)

cmake --preset win-amd64 || exit /b 1
if /i "%~1"=="configure-only" exit /b 0

cmake --build out/build/win-amd64 || exit /b 1

rem Install each config with retries: the network share sometimes reports a folder it just
rem created as missing, so cmake --install fails at a random path. Each pass gets further.
for %%C in (Debug Release RelWithDebInfo) do call :install %%C || exit /b 1

echo.
echo ReXGlue installed to %CD%\out\install\win-amd64
exit /b 0

:install
for /l %%N in (1,1,10) do (
  cmake --install out/build/win-amd64 --config %1 >nul 2>&1 && (echo [%1] installed on attempt %%N& exit /b 0)
)
echo error: installing %1 failed 10 times; run: cmake --install out/build/win-amd64 --config %1
exit /b 1
