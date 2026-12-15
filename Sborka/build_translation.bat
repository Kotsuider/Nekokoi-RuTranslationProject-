@echo off
setlocal
cd /d "%~dp0"

echo ========================================================
echo   BUILD NEKOKOI PATCH (Excel + mod_cgsys -^> ..\pac\update1.ypf)
echo ========================================================
if not exist nekokoi_translation.xlsx (
    echo [ERROR] nekokoi_translation.xlsx not found in Sborka\ !
    if "%~1"=="" pause
    exit /b 1
)
if not exist ..\pac\bn.ypf (
    echo [ERROR] Original ..\pac\bn.ypf not found!
    if "%~1"=="" pause
    exit /b 1
)

python build_translation.py
if errorlevel 1 (
    echo [ERROR] Build failed!
    if "%~1"=="" pause
    exit /b 1
)

if "%~1"=="" pause
exit /b 0
