@echo off
setlocal EnableExtensions EnableDelayedExpansion

:: ============================================================
:: Win11-compatible self-elevation
:: fltmc fails for non-admin; PowerShell Start-Process is more
:: reliable than mshta/runas on Windows 11
:: ============================================================
fltmc >nul 2>&1
if errorlevel 1 (
    echo Not running as Administrator. Requesting elevation...
    powershell -NoProfile -ExecutionPolicy Bypass -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    if errorlevel 1 (
        echo.
        echo [FATAL] Elevation failed or was cancelled.
        echo         If UAC prompt did not appear, right-click this
        echo         file and choose "Run as administrator".
        pause
    )
    exit /b
)

net session >nul 2>&1
if errorlevel 1 (
    echo [FATAL] Still not elevated after elevation attempt.
    pause
    exit /b 1
)

title StudentNode_Release - Disable (Win11 adapted)

:: ============================================================
:: Pre-check: three-way detection (process / registry / service)
:: ============================================================
echo ================================================================
echo [Phase 0] Detect JiYu ^(process OR registry OR service^)
echo ================================================================
set "FOUND=0"

set "PROC_TMP=%TEMP%\jiyu_proc_%RANDOM%.tmp"
tasklist /nh > "%PROC_TMP%" 2>&1
findstr /i /c:"StudentMain.exe" /c:"Student.exe" "%PROC_TMP%" >nul 2>&1
if not errorlevel 1 (
    echo     [HIT] JiYu process found.
    set "FOUND=1"
) else (
    echo     [miss] JiYu process not found.
)
del "%PROC_TMP%" >nul 2>&1

reg query "HKLM\SOFTWARE\Mythware" >nul 2>&1
if not errorlevel 1 (
    echo     [HIT] HKLM\SOFTWARE\Mythware found.
    set "FOUND=1"
) else (
    echo     [miss] HKLM\SOFTWARE\Mythware not found.
)

sc query TDNetFilter >nul 2>&1
if not errorlevel 1 (
    echo     [HIT] Service TDNetFilter found.
    set "FOUND=1"
) else (
    sc query HtServer >nul 2>&1
    if not errorlevel 1 (
        echo     [HIT] Service HtServer found.
        set "FOUND=1"
    ) else (
        echo     [miss] Neither TDNetFilter nor HtServer found.
    )
)

if "%FOUND%"=="0" (
    echo.
    echo [STOP] JiYu not detected. No changes will be made.
    pause
    exit /b 0
)
echo.
echo [PASS] JiYu environment detected. Proceeding.
echo.

:: ============================================================
:: Phase 1: disable services
:: ============================================================
echo ================================================================
echo [Phase 1] Disable TDNetFilter / TDFileFilter services
echo ================================================================
call :run sc stop TDNetFilter
call :run sc config TDNetFilter start= disabled
call :run reg add "HKLM\SYSTEM\CurrentControlSet\Services\TDNetFilter" /v Start /t REG_DWORD /d 4 /f

call :run sc stop TDFileFilter
call :run sc config TDFileFilter start= disabled

:: ============================================================
:: Phase 2: terminate processes
:: ============================================================
echo.
echo ================================================================
echo [Phase 2] Terminate guard / related processes
echo ================================================================
call :run taskkill /f /im StudentMain.exe
call :run taskkill /f /im MasterHelper.exe
call :run taskkill /f /im ProcHelper64.exe
call :run taskkill /f /im DispcapHelper.exe
call :run taskkill /f /im GATESRV.exe

:: ============================================================
:: Phase 3: IFEO hijack + verify
:: ============================================================
echo.
echo ================================================================
echo [Phase 3] IFEO hijack + verify
echo ================================================================
call :run reg add "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\StudentMain.exe" /v debugger /t REG_SZ /d cmd.exe /f

reg query "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\StudentMain.exe" /v debugger >nul 2>&1
if errorlevel 1 (
    echo.
    echo [WARN] IFEO entry NOT found after write.
    echo        Possible causes on Win11:
    echo          - Defender ASR / Controlled Folder Access blocked it
    echo          - JiYu intercepted and rolled back the write
    echo        See post-run notes below the script for mitigation.
) else (
    echo     [OK] IFEO entry verified.
)

:: ============================================================
:: Phase 4: summary
:: ============================================================
echo.
echo ================================================================
echo [Phase 4] Current state
echo ================================================================
call :run sc query TDNetFilter
call :run reg query "HKLM\SYSTEM\CurrentControlSet\Services\TDNetFilter" /v Start
call :run reg query "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\StudentMain.exe" /v debugger

:: ============================================================
:: Phase 5: prepare lock, then lock with verification
:: ============================================================
echo.
echo ================================================================
echo Preparing lock...
echo ================================================================

:: Win11: DisableLockWorkstation may be set by policy in lab images
call :run reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Policies\System" /v DisableLockWorkstation /t REG_DWORD /d 0 /f
call :run reg add "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Policies\System" /v DisableLockWorkstation /t REG_DWORD /d 0 /f

echo.
echo Locking in 5 seconds. Any key = lock now. Ctrl+C = cancel.
timeout /t 5
if errorlevel 1 (
    echo [CANCELLED] Lock skipped. Window stays open.
    pause
    exit /b 0
)

call :run rundll32.exe user32.dll,LockWorkStation
timeout /t 2 /nobreak >nul

tasklist /fi "imagename eq LogonUI.exe" 2>&1 | findstr /i "LogonUI.exe" >nul
if errorlevel 1 (
    echo.
    echo [WARN] LockWorkStation returned but LogonUI.exe not found.
    echo        On Win11, check:
    echo          - Account has a password set ^(no password = no lock^)
    echo          - Group Policy: Remove Lock Computer is not enabled
    echo          - "Interactive logon: Do not require CTRL+ALT+DEL"
    echo        Screen may NOT be locked.
    pause
) else (
    echo [OK] Lock confirmed.
)
exit /b 0

:: ============================================================
:: :run
:: ============================================================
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
