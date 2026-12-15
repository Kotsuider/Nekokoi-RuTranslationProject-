@echo off
chcp 65001 >nul
cd /d "%~dp0"

set PATH=C:\msys64\mingw32\bin;%PATH%
set TMP=%USERPROFILE%\AppData\Local\Temp
set TEMP=%USERPROFILE%\AppData\Local\Temp

echo Building version.dll...
windres.exe -i starter_payload.rc -o starter_payload.o
if %ERRORLEVEL% neq 0 goto :build_error
gcc.exe -O2 -shared -s -Wl,--enable-stdcall-fixup -o ..\version.dll proxy_version.c version.def starter_payload.o -lversion -lgdi32 -luser32
if %ERRORLEVEL% equ 0 (
    echo [OK] version.dll successfully compiled to parent game folder!
) else (
    goto :build_error
)
pause
exit /b 0

:build_error
echo [ERROR] Compilation failed.
pause
exit /b 1
