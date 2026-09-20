@echo off  
chcp 65001  
echo ========================================================  
echo        BUILD TRANSLATION FROM EXCEL TO GAME  
echo ========================================================  
if not exist nekokoi_translation.xlsx (  
    echo [ERROR] nekokoi_translation.xlsx not found!  
    pause  
    exit /b 1  
)  
if not exist pac\bn.ypf.bak (  
    copy /y pac\bn.ypf pac\bn.ypf.bak > nul  
)  
python build_translation.py  
pause 
