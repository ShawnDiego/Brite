@echo off
setlocal
cd /d "%~dp0"

:: Setup Visual Studio environment if not already loaded.
if not defined INCLUDE (
    if exist "C:\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (
        call "C:\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
    ) else if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (
        call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
    ) else if exist "%ProgramFiles%\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" (
        call "%ProgramFiles%\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
    ) else if exist "%ProgramFiles%\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" (
        call "%ProgramFiles%\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
    ) else if exist "%ProgramFiles%\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" (
        call "%ProgramFiles%\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
    )
)

where cl >nul 2>&1
if errorlevel 1 (
    echo ERROR: cl.exe not found. Install VS Build Tools with C++ workload or run from Developer Command Prompt.
    exit /b 1
)

md obj 2>nul

echo === Compiling OSDWindow.cpp ===
cl /utf-8 /DUNICODE /D_UNICODE /MD /O2 /W4 /Iinclude /I"C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\winrt" /std:c++20 /EHsc /c /Foobj\OSDWindow.obj src\OSDWindow.cpp
if errorlevel 1 (
    echo OSDWindow.cpp compilation FAILED
    exit /b 1
)
echo OSDWindow.cpp compiled successfully

echo === Compiling main.cpp ===
cl /utf-8 /DUNICODE /D_UNICODE /MD /O2 /W4 /Iinclude /I"C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\winrt" /std:c++20 /EHsc /c /Foobj\main.obj src\main.cpp
if errorlevel 1 (
    echo main.cpp compilation FAILED
    exit /b 1
)
echo main.cpp compiled successfully

echo Debug compile finished successfully.
exit /b 0
