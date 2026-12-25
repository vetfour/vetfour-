@echo off
REM Build 32-bit x86 ddraw.dll proxy using Visual Studio Build Tools (x86 Native Tools Command Prompt)
cl /nologo /LD /O2 /MT ddraw_proxy.cpp /link /DEF:ddraw.def /OUT:ddraw.dll
if %ERRORLEVEL% EQU 0 (
    echo [OK] ddraw.dll build succeeded!
) else (
    echo [FAIL] Make sure you run this inside "x86 Native Tools Command Prompt for VS"
)
pause
