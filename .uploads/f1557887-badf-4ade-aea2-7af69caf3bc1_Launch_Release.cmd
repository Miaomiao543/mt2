@echo off
setlocal EnableExtensions

title Release Launcher

:: ============================================================
:: Resolve current user's Desktop path
:: PowerShell GetFolderPath handles OneDrive-redirected Desktop
:: ============================================================
set "DESKTOP="
for /f "usebackq delims=" %%D in (`powershell -NoProfile -Command "[Environment]::GetFolderPath('Desktop')"`) do set "DESKTOP=%%D"

if not defined DESKTOP (
    echo [ERROR] Could not resolve Desktop path.
    pause
    exit /b 1
)

echo Desktop: %DESKTOP%
cd /d "%DESKTOP%"
if errorlevel 1 (
    echo [ERROR] Cannot cd into Desktop: %DESKTOP%
    pause
    exit /b 1
)
echo Current directory: %CD%
echo.

:: ============================================================
:: Locate target script on Desktop
:: ============================================================
set "TARGET=StudentNode_Release.bat"

if not exist "%TARGET%" (
    echo [ERROR] Target script not found: %DESKTOP%\%TARGET%
    echo.
    echo Files currently on Desktop:
    dir /b "%DESKTOP%"
    echo.
    pause
    exit /b 1
)

:: ============================================================
:: Run the release script, then keep this window open
:: ============================================================
echo Running: %TARGET%
echo ------------------------------------------------------------
call "%TARGET%"
echo ------------------------------------------------------------
echo Release script returned.

echo.
echo ============================================================
echo This launcher stays open. Type EXIT and press Enter to close.
echo ============================================================
cmd /k
exit /b 0
