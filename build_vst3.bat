@echo off
chcp 65001 >nul
setlocal EnableExtensions
cd /d "%~dp0"
title Javry Auto - Windows VST3 Build

echo.
echo  ============================================================
echo   Javry Auto  -  Windows VST3 build helper
echo  ============================================================
echo.

rem --------------------------------------------------------------
rem  1. Check for CMake
rem --------------------------------------------------------------
set "CMAKE_OK="
where cmake >nul 2>nul
if not errorlevel 1 set "CMAKE_OK=1"

rem --------------------------------------------------------------
rem  2. Check for a Visual Studio C++ compiler (MSVC build tools)
rem     Visual Studio 2022 (17) / Visual Studio 2026 (18) / 2019 (16)
rem     are all detected through vswhere. cl.exe is only on the PATH
rem     inside a Developer Command Prompt, so for normal double-click
rem     runs we ask vswhere where VS lives.
rem --------------------------------------------------------------
set "COMPILER_OK="
set "VS_PATH="
where cl >nul 2>nul
if not errorlevel 1 set "COMPILER_OK=1"
if defined COMPILER_OK goto :tools_checked

if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" for /f "usebackq tokens=*" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_PATH=%%I"
if defined VS_PATH set "COMPILER_OK=1"
if defined COMPILER_OK goto :tools_checked

if exist "%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe" for /f "usebackq tokens=*" %%I in (`"%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_PATH=%%I"
if defined VS_PATH set "COMPILER_OK=1"

:tools_checked
if not defined CMAKE_OK goto :missing_tools
if not defined COMPILER_OK goto :missing_tools
if defined VS_PATH echo  [OK] Visual Studio found: %VS_PATH%
echo  [OK] CMake found
echo.

rem --------------------------------------------------------------
rem  3. Configure (first run downloads JUCE 8.0.4 - needs internet)
rem --------------------------------------------------------------
echo  [1/2] CMake configure:  cmake -B build -DCMAKE_BUILD_TYPE=Release
echo.
cmake -B build -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 goto :config_failed

echo.
echo  [2/2] Building:  cmake --build build --config Release --target Javry_Auto_VST3
echo.
cmake --build build --config Release --target Javry_Auto_VST3
if errorlevel 1 goto :build_failed

set "VST3_DIR=%CD%\build\Javry_Auto_artefacts\Release\VST3\Javry Auto.vst3"

echo.
echo  ============================================================
echo   BUILD SUCCESSFUL!
echo  ============================================================
echo.

if not exist "%VST3_DIR%" goto :no_output

echo  Built plugin folder:
echo    %VST3_DIR%
echo.
echo  How to install into your DAW:
echo    1) Copy the folder "Javry Auto.vst3"  (Ctrl+C)
echo    2) Paste it into:  C:\Program Files\Common Files\VST3\
echo       (administrator permission is required - click Continue)
echo    3) Restart your DAW and rescan VST3 plugins
echo.
echo  Opening the output folder in Explorer...
start "" explorer.exe /select,"%VST3_DIR%"
echo.
pause
exit /b 0

rem ==============================================================
:missing_tools
echo  [빌드 도구를 찾지 못했습니다]
echo.
if not defined CMAKE_OK echo   - CMake 3.22 이상: 설치되어 있지 않거나 PATH에 없습니다.
if not defined COMPILER_OK echo   - Visual Studio C++ 컴파일러: 감지되지 않았습니다.
echo.
echo  아래 순서대로 설치해 주세요.
echo.
echo   1. Visual Studio 2022 Community(무료) 또는 Visual Studio 2026(18) / Build Tools
echo        - https://visualstudio.microsoft.com/ko/downloads/
echo        - 설치 관리자에서 워크로드 "C++를 사용한 데스크톱 개발"을 반드시 체크하세요.
echo          (MSVC 빌드 도구, Windows SDK가 함께 설치됩니다)
echo.
echo   2. CMake 3.22 이상
echo        - Visual Studio 설치 관리자에서 "C++용 CMake 도구"를 체크하거나
echo        - https://cmake.org/download/ 에서 Windows x64 Installer를 받아 설치하세요.
echo        - 설치 시 "Add CMake to the system PATH"를 선택하세요.
echo.
echo  모두 설치한 뒤 새 명령 창에서 이 build_vst3.bat 파일을 다시 실행해 주세요.
echo.
pause
exit /b 1

rem ==============================================================
:config_failed
echo.
echo  [오류] CMake 설정 단계에서 실패했습니다.
echo  - Visual Studio의 "C++를 사용한 데스크톱 개발" 워크로드가 설치되어 있는지 확인하세요.
echo  - CMake 버전이 3.22 이상인지 확인하세요:  cmake --version
echo  - 처음 실행할 때는 JUCE 8.0.4를 인터넷에서 내려받으므로 인터넷 연결이 필요합니다.
echo  - Visual Studio 2026(18)을 쓰는데 CMake가 아직 그 버전을 모른다면 CMake를 최신으로 올려 주세요.
echo.
pause
exit /b 1

rem ==============================================================
:build_failed
echo.
echo  [오류] 빌드 단계에서 실패했습니다.
echo  위에 표시된 오류 메시지를 확인해 주세요.
echo  - 백신 프로그램이 빌드 중 파일을 잠그는 경우 잠시 끄고 다시 시도해 보세요.
echo  - build 폴더를 삭제한 뒤 다시 실행하면 처음부터 깨끗하게 빌드합니다.
echo.
pause
exit /b 1

rem ==============================================================
:no_output
echo  빌드는 끝났지만 아래 경로에서 결과물을 찾지 못했습니다:
echo    %VST3_DIR%
echo.
echo  build 폴더에서 Javry Auto.vst3 를 검색합니다...
dir /s /b /ad "build\Javry Auto.vst3" 2>nul
echo.
pause
exit /b 1
