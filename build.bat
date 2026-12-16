@echo off
setlocal enabledelayedexpansion

set "ROOT=%~dp0"
set "SRC=%ROOT%src\main.c"
set "RC=%ROOT%src\app.rc"
set "RES=%ROOT%src\app.res"
set "ICO=%ROOT%src\app.ico"
set "OUT=%ROOT%synergy_hangul.exe"

where cl >nul 2>&1
if not %errorlevel%==0 (
    set "VCVARS="
    if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" (
        set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
    ) else if exist "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (
        set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
    ) else if exist "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (
        set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
    )

    if defined VCVARS (
        call "!VCVARS!" >nul 2>&1
    )
)

set "RES_ARG="
if exist "%ICO%" (
    where rc >nul 2>&1
    if !errorlevel!==0 (
        echo [BUILD] Compiling icon and manifest resources...
        rc /nologo /fo "%RES%" "%RC%"
        if !errorlevel!==0 (
            set "RES_ARG=%RES%"
        )
    )
)

set "LIBS=user32.lib shell32.lib imm32.lib advapi32.lib ws2_32.lib wtsapi32.lib ole32.lib uuid.lib"

where cl >nul 2>&1
if %errorlevel%==0 (
    echo [BUILD] Compiling with MSVC cl.exe...
    if defined RES_ARG (
        cl /nologo /utf-8 /O2 /W4 /DUNICODE /D_UNICODE "%SRC%" "%RES_ARG%" /Fe:"%OUT%" /Fo:"%ROOT%main.obj" /link /SUBSYSTEM:WINDOWS %LIBS%
    ) else (
        cl /nologo /utf-8 /O2 /W4 /DUNICODE /D_UNICODE "%SRC%" /Fe:"%OUT%" /Fo:"%ROOT%main.obj" /link /SUBSYSTEM:WINDOWS %LIBS%
    )
    if !errorlevel!==0 (
        del /q "%ROOT%main.obj" >nul 2>&1
        del /q "%RES%" >nul 2>&1
        echo [OK] Built: "%OUT%"
        exit /b 0
    )
)

echo [ERROR] Build failed. Ensure Visual Studio C++ Build Tools is installed.
exit /b 1
