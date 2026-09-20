@echo off
chcp 65001 >nul
title Patch cgsys.ypf

cd /d "%~dp0"

echo ===================================================
echo   Patch cgsys.ypf (from mod_cgsys)
echo ===================================================

set ORIGINAL_YPF=pac\cgsys.ypf
set BACKUP_YPF=pac\cgsys.ypf.bak
set MOD_DIR=mod_cgsys

if not exist "%ORIGINAL_YPF%" (
    echo [ERROR] File %ORIGINAL_YPF% not found!
    echo Current folder: %CD%
    pause
    exit /b 1
)

if not exist "%MOD_DIR%" (
    echo [INFO] Folder %MOD_DIR% not found. Creating it...
    mkdir "%MOD_DIR%"
    echo Put modified files into %MOD_DIR% and run this batch again.
    pause
    exit /b 0
)

if not exist "%BACKUP_YPF%" (
    echo Creating backup of original archive: %BACKUP_YPF%...
    copy /y "%ORIGINAL_YPF%" "%BACKUP_YPF%" >nul
)

echo.
echo Applying changes from "%MOD_DIR%" to "%ORIGINAL_YPF%"...
python ypf_tool.py patch "%ORIGINAL_YPF%" "%MOD_DIR%" "%ORIGINAL_YPF%"

if %ERRORLEVEL% equ 0 (
    echo.
    echo ===================================================
    echo   Success! Archive cgsys.ypf updated.
    echo ===================================================
) else (
    echo.
    echo [ERROR] An error occurred while patching the archive.
)

echo.
pause
