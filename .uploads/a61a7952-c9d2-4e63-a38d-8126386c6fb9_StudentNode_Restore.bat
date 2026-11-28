@echo off
setlocal EnableExtensions EnableDelayedExpansion

fltmc >nul 2>&1
if errorlevel 1 (
    echo Not running as Administrator. Requesting elevation...
    powershell -NoProfile -ExecutionPolicy Bypass -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    if errorlevel 1 (
        echo.
        echo [FATAL] Elevation failed or was cancelled.
        pause
    )
    exit /b
)

net session >nul 2>&1
if errorlevel 1 (
    echo [FATAL] Still not elevated. Exiting.
    pause
    exit /b 1
)

title StudentNode_Restore - Restore (Win11 adapted)

:: ============================================================
:: Phase 0: pre-check
:: ============================================================
set "NEED_RESTORE=0"

reg query "HKLM\SOFTWARE\Mythware" >nul 2>&1
if not errorlevel 1 set "NEED_RESTORE=1"

sc query TDNetFilter >nul 2>&1
if not errorlevel 1 set "NEED_RESTORE=1"

reg query "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\StudentMain.exe" /v debugger >nul 2>&1
if not errorlevel 1 set "NEED_RESTORE=1"

if "%NEED_RESTORE%"=="0" (
    echo [STOP] Nothing to restore.
    pause
    exit /b 0
)

:: ============================================================
:: Phase 1: remove IFEO
:: ============================================================
call :run reg delete "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\StudentMain.exe" /f

:: ============================================================
:: Phase 2: restore services
:: ============================================================
call :run sc config TDNetFilter start= demand
call :run sc start TDNetFilter

call :run sc config TDFileFilter start= demand
call :run sc start TDFileFilter

:: ============================================================
:: Phase 3: verify
:: ============================================================
call :run sc query TDNetFilter
call :run reg query "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\StudentMain.exe" /v debugger

echo.
echo Restore finished. If Defender blocked reg delete / sc config,
echo run the manual steps listed in the post-run notes.
pause
endlocal
exit /b 0

:run
echo.
echo ^>^>^> CMD: %*
cmd /c %* 2>&1
set "RC=!errorlevel!"
if !RC! neq 0 (
    echo [ERROR] exit code !RC! -- continuing.
) else (
    echo [OK] exit code 0
)
goto :eof
