@echo off
setlocal
cd /d "%~dp0"

echo ========================================================
echo   UPDATE GRAPHICS IN ..\pac\update1.ypf (from Sborka\mod_cgsys)
echo ========================================================
if not exist mod_cgsys (
    mkdir mod_cgsys
    echo [INFO] Created Sborka\mod_cgsys\. Put edited PNGs there preserving paths from cgsys.ypf.
    if "%~1"=="" pause
    exit /b 0
)

if exist ..\pac\update1.ypf (
    python ypf_tool.py patch ..\pac\update1.ypf mod_cgsys ..\pac\update1.ypf
) else (
    python ypf_tool.py pack mod_cgsys ..\pac\update1.ypf
)

if errorlevel 1 (
    echo [ERROR] Failed to update ..\pac\update1.ypf!
    if "%~1"=="" pause
    exit /b 1
)

echo [OK] ..\pac\update1.ypf updated with graphics from Sborka\mod_cgsys\
if "%~1"=="" pause
exit /b 0
