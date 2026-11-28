@echo off
setlocal EnableExtensions
rem ---------------------------------------------------------------------------
rem dsh-pet-ng: run the CTest suite of the already-built tree.
rem
rem Usage:  scripts\win-test.bat [Debug^|Release]
rem
rem From WSL:
rem   /mnt/c/Windows/System32/cmd.exe /c "D:/dsh-pet-standalone-cpp/scripts/win-test.bat"
rem
rem Environment overrides: DSH_CMAKE, VCPKG_ROOT.
rem ---------------------------------------------------------------------------
rem shift 会前移 %0，所以先保存脚本目录。
set "SCRIPT_DIR=%~dp0"
set "CFG=Debug"

:parse_args
if "%~1"=="" goto args_done
if /I "%~1"=="Debug" (
    set "CFG=Debug"
    shift
    goto parse_args
)
if /I "%~1"=="Release" (
    set "CFG=Release"
    shift
    goto parse_args
)
if /I "%~1"=="-h" goto usage
if /I "%~1"=="--help" goto usage
if /I "%~1"=="/?" goto usage
echo [win-test] ERROR: unknown argument "%~1"
goto usage_error

:usage
echo Usage: %~nx0 [Debug^|Release]
exit /b 0

:usage_error
echo Usage: %~nx0 [Debug^|Release]
exit /b 2

:args_done
pushd "%SCRIPT_DIR%.." >nul 2>nul
if errorlevel 1 (
    echo [win-test] ERROR: cannot enter the repository root from "%SCRIPT_DIR%"
    exit /b 1
)
set "ROOT=%CD%"
set "CPP_DIR=%ROOT%\cpp"
if not exist "%ROOT%\build\windows-x64\CMakeCache.txt" (
    echo [win-test] ERROR: build tree not found at "%ROOT%\build\windows-x64".
    echo            Run scripts\win-build.bat first.
    exit /b 1
)

set "CMAKE_EXE=%DSH_CMAKE%"
if defined CMAKE_EXE goto have_cmake
if exist "D:\Program Files\CMake\bin\cmake.exe" set "CMAKE_EXE=D:\Program Files\CMake\bin\cmake.exe"
if defined CMAKE_EXE goto have_cmake
for /f "delims=" %%I in ('where cmake 2^>nul') do if not defined CMAKE_EXE set "CMAKE_EXE=%%I"

:have_cmake
if not defined CMAKE_EXE goto no_cmake

for %%I in ("%CMAKE_EXE%") do set "CMAKE_BIN=%%~dpI"
set "CTEST_EXE=%CMAKE_BIN%ctest.exe"
if exist "%CTEST_EXE%" goto have_ctest
set "CTEST_EXE="
for /f "delims=" %%I in ('where ctest 2^>nul') do if not defined CTEST_EXE set "CTEST_EXE=%%I"

:have_ctest
if not defined CTEST_EXE goto no_ctest

if not defined VCPKG_ROOT if exist "D:\vcpkg\scripts\buildsystems\vcpkg.cmake" set "VCPKG_ROOT=D:\vcpkg"

set "TEST_PRESET=windows-x64"
if /I "%CFG%"=="Release" set "TEST_PRESET=windows-x64-release"
echo [win-test] ctest: preset %TEST_PRESET% configuration %CFG%
pushd "%CPP_DIR%" >nul || (
    echo [win-test] ERROR: cannot enter "%CPP_DIR%"
    exit /b 1
)
"%CTEST_EXE%" --preset %TEST_PRESET% --output-on-failure
set "TEST_EXIT=%ERRORLEVEL%"
popd
if not "%TEST_EXIT%"=="0" (
    echo [win-test] FAILED with exit code %TEST_EXIT%
    endlocal & exit /b %TEST_EXIT%
)
echo [win-test] OK: all tests passed
endlocal & exit /b 0

:no_cmake
echo [win-test] ERROR: cmake not found. Add cmake to PATH or set DSH_CMAKE to cmake.exe.
endlocal & exit /b 1

:no_ctest
echo [win-test] ERROR: ctest not found next to cmake and not on PATH.
endlocal & exit /b 1