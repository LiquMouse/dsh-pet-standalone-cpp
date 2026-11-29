@echo off
setlocal EnableExtensions
rem ---------------------------------------------------------------------------
rem dsh-pet-ng: configure + build through MSVC 2022 and the vcpkg manifest.
rem
rem Usage:  scripts\win-build.bat [Debug^|Release] [clean^|fresh]
rem   Debug    build configuration (default Debug)
rem   clean    delete build\windows-x64 before configuring
rem   fresh    pass --fresh to cmake configure (drop cached variables)
rem
rem Can be invoked from WSL:
rem   /mnt/c/Windows/System32/cmd.exe /c "D:/dsh-pet-standalone-cpp/scripts/win-build.bat"
rem
rem Environment overrides: DSH_VCVARS, DSH_CMAKE, VCPKG_ROOT, DSH_SKIP_MODULES.
rem ---------------------------------------------------------------------------
rem 必须在任何 shift 之前保存脚本目录：shift 会把 %0 一起前移，之后再取 %~dp0 就变成当前目录。
set "SCRIPT_DIR=%~dp0"
set "CFG=Debug"
set "CLEAN="
set "RECONFIGURE="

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
if /I "%~1"=="clean" (
    set "CLEAN=1"
    shift
    goto parse_args
)
if /I "%~1"=="fresh" (
    set "RECONFIGURE=--fresh"
    shift
    goto parse_args
)
if /I "%~1"=="-h" goto usage
if /I "%~1"=="--help" goto usage
if /I "%~1"=="/?" goto usage
echo [win-build] ERROR: unknown argument "%~1"
goto usage_error

:usage
echo Usage: %~nx0 [Debug^|Release] [clean^|fresh]
exit /b 0

:usage_error
echo Usage: %~nx0 [Debug^|Release] [clean^|fresh]
exit /b 2

:args_done
rem %~dp0 在 "cmd /c D:/path/script.bat" 这类前斜杠调用下不保证是反斜杠形式，
rem 所以先 pushd "%~dp0.." 让 cmd 归一化，再用 %CD% 取仓库根。
pushd "%SCRIPT_DIR%.." >nul 2>nul
if errorlevel 1 (
    echo [win-build] ERROR: cannot enter the repository root from "%SCRIPT_DIR%"
    exit /b 1
)
set "ROOT=%CD%"
set "CPP_DIR=%ROOT%\cpp"

rem ----------------------------- MSVC environment ----------------------------
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
rem vcvars64.bat 会覆盖 VCPKG_ROOT（VS 自带 vcpkg）。CI 里我们显式给了 C:\vcpkg，
rem 所以先把调用方的值存下来，vcvars 之后再恢复，否则会用到要求 baseline 的 VS 实例。
set "CALLER_VCPKG_ROOT=%VCPKG_ROOT%"
set "VCVARS=%DSH_VCVARS%"
if defined VCVARS goto have_vcvars
if exist "%ProgramFiles%\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%ProgramFiles%\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if defined VCVARS goto have_vcvars
if exist "%ProgramFiles%\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%ProgramFiles%\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat"
if defined VCVARS goto have_vcvars
if exist "%ProgramFiles%\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%ProgramFiles%\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
if defined VCVARS goto have_vcvars
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto no_vs
for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VCVARS=%%I\VC\Auxiliary\Build\vcvars64.bat"

:have_vcvars
if not exist "%VCVARS%" goto no_vs
echo [win-build] MSVC environment: "%VCVARS%"
call "%VCVARS%" >nul
if errorlevel 1 (
    echo [win-build] ERROR: vcvars64.bat failed
    goto fail
)

if defined CALLER_VCPKG_ROOT (
    set "VCPKG_ROOT=%CALLER_VCPKG_ROOT%"
    echo [win-build] VCPKG_ROOT restored to caller value: "%VCPKG_ROOT%"
)

rem ------------------------------- generator ---------------------------------
rem 预设里写死过 "Visual Studio 17 2022"，而 CI runner 只有 VS 18，导致
rem "could not find any instance of Visual Studio"。
rem 注意：cmake --help 里带 "*" 的是 CMake **编译期默认**生成器（永远是 17 2022），
rem 不代表本机装了 VS 17，所以不能拿它判断；这里按实际存在的安装目录挑生成器。
set "GEN=%DSH_CMAKE_GENERATOR%"
if defined GEN goto have_gen
rem 注意：if exist 不展开中间段的通配符，必须用 for /d 枚举安装目录。
rem 三个版本按从旧到新排列，后面覆盖前面，于是"装了的最高版本"胜出。
for /d %%D in ("%ProgramFiles%\Microsoft Visual Studio\2019\*") do if exist "%%D\VC\Auxiliary\Build\vcvars64.bat" set "GEN=Visual Studio 16 2019"
for /d %%D in ("%ProgramFiles%\Microsoft Visual Studio\2022\*") do if exist "%%D\VC\Auxiliary\Build\vcvars64.bat" set "GEN=Visual Studio 17 2022"
for /d %%D in ("%ProgramFiles%\Microsoft Visual Studio\18\*") do if exist "%%D\VC\Auxiliary\Build\vcvars64.bat" set "GEN=Visual Studio 18 2026"

:have_gen
rem ------------------------------- cmake -------------------------------------
set "CMAKE_EXE=%DSH_CMAKE%"
if defined CMAKE_EXE goto have_cmake
if exist "D:\Program Files\CMake\bin\cmake.exe" set "CMAKE_EXE=D:\Program Files\CMake\bin\cmake.exe"
if defined CMAKE_EXE goto have_cmake
for /f "delims=" %%I in ('where cmake 2^>nul') do if not defined CMAKE_EXE set "CMAKE_EXE=%%I"

:have_cmake
if not defined CMAKE_EXE goto no_cmake

rem ------------------------------- vcpkg -------------------------------------
if not defined VCPKG_ROOT if exist "D:\vcpkg\scripts\buildsystems\vcpkg.cmake" set "VCPKG_ROOT=D:\vcpkg"
if not defined VCPKG_ROOT goto no_vcpkg

rem ------------------------------- configure ---------------------------------
if defined CLEAN (
    if exist "%ROOT%\build\windows-x64" (
        echo [win-build] cleaning "%ROOT%\build\windows-x64"
        rmdir /s /q "%ROOT%\build\windows-x64"
    )
)

pushd "%CPP_DIR%" >nul || (
    echo [win-build] ERROR: cannot enter "%CPP_DIR%"
    goto fail
)
echo [win-build] cmake: "%CMAKE_EXE%"
echo [win-build] VCPKG_ROOT: "%VCPKG_ROOT%"
set "SKIP_ARG="
if defined DSH_SKIP_MODULES set "SKIP_ARG=-DDSH_SKIP_MODULES=%DSH_SKIP_MODULES%"
if defined DSH_SKIP_MODULES echo [win-build] DSH_SKIP_MODULES: "%DSH_SKIP_MODULES%"
echo [win-build] configure: preset windows-x64 %RECONFIGURE% %SKIP_ARG% generator="%GEN%"
if defined GEN (
    "%CMAKE_EXE%" --preset windows-x64 %RECONFIGURE% %SKIP_ARG% -G "%GEN%"
) else (
    "%CMAKE_EXE%" --preset windows-x64 %RECONFIGURE% %SKIP_ARG%
)
if errorlevel 1 goto configure_failed

set "BUILD_PRESET=windows-x64"
if /I "%CFG%"=="Release" set "BUILD_PRESET=windows-x64-release"
set "BUILD_LOG=%ROOT%\build\windows-x64\build-%CFG%.log"
echo [win-build] build: preset %BUILD_PRESET% configuration %CFG%
echo [win-build] build log: "%BUILD_LOG%"
rem 把 MSBuild 输出落到日志再回显：既保留控制台可读性，又能在日志里复核错误。
"%CMAKE_EXE%" --build --preset %BUILD_PRESET% --parallel > "%BUILD_LOG%" 2>&1
set "BUILD_RC=%ERRORLEVEL%"
type "%BUILD_LOG%"
if not "%BUILD_RC%"=="0" (
    echo [win-build] ERROR: build failed with exit code %BUILD_RC%
    goto configure_failed
)
rem MSBuild 在 /m 并行下偶发"先报错、最后返回 0"；日志里出现明确错误也判失败。
findstr /C:": error " /C:": fatal error " /C:"error MSB" "%BUILD_LOG%" >nul 2>nul
if not errorlevel 1 (
    echo [win-build] ERROR: build log contains errors although MSBuild returned 0
    goto configure_failed
)

set "EXE=%ROOT%\build\windows-x64\dsh-pet-ng.exe"
if not exist "%EXE%" (
    echo [win-build] ERROR: build finished but artifact is missing: "%EXE%"
    goto configure_failed
)
echo [win-build] OK: "%EXE%"
popd
endlocal
exit /b 0

:configure_failed
popd
goto fail

:no_vs
echo [win-build] ERROR: vcvars64.bat not found. Install Visual Studio 2022 with the C++ workload,
echo             or set DSH_VCVARS to the full path of vcvars64.bat.
goto fail

:no_cmake
echo [win-build] ERROR: cmake not found. Add cmake to PATH or set DSH_CMAKE to cmake.exe.
goto fail

:no_vcpkg
echo [win-build] ERROR: VCPKG_ROOT is not set and D:\vcpkg is not a vcpkg checkout.
echo             Set VCPKG_ROOT to the vcpkg root (must contain scripts\buildsystems\vcpkg.cmake).
goto fail

:fail
endlocal
exit /b 1