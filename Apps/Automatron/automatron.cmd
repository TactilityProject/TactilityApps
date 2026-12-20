@echo off
rem Runs automatron.py from the folder of this script, on Windows
where py >nul 2>nul
if %errorlevel% equ 0 (
    py -3 "%~dp0automatron.py" %*
) else (
    python "%~dp0automatron.py" %*
)
exit /b %errorlevel%
