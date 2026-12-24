@echo off
rem Build CLudo on Windows with GCC or Clang (MinGW-w64), or with MSVC from a
rem "Developer Command Prompt". No other tools are needed.
setlocal
cd /d "%~dp0"

where gcc >nul 2>nul
if not errorlevel 1 (
    set "CC=gcc"
    goto gnu
)
rem Before clang, because Visual Studio brings a clang of its own along.
where cl >nul 2>nul
if not errorlevel 1 goto msvc
where clang >nul 2>nul
if not errorlevel 1 (
    set "CC=clang"
    goto gnu
)

echo No C compiler found. Install one with:
echo     winget install BrechtSanders.WinLibs.POSIX.UCRT
exit /b 1

:gnu
echo Building with %CC%...
%CC% -std=c11 -O2 -Wall -Wextra -D_CRT_SECURE_NO_WARNINGS -o cludo.exe src\*.c -lws2_32 -liphlpapi
if errorlevel 1 exit /b 1
goto done

:msvc
echo Building with MSVC...
if not exist build mkdir build
cl /nologo /std:c11 /utf-8 /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /Fobuild\ /Fecludo.exe src\*.c ws2_32.lib iphlpapi.lib advapi32.lib
if errorlevel 1 exit /b 1

:done
echo.
echo Done. Start the game with:  .\cludo
