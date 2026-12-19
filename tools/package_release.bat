@echo off
REM Packages the x64-Release build into a zip on the Desktop (tools\package_release.py; pass its options through)
python "%~dp0package_release.py" %*
if %ERRORLEVEL% NEQ 0 (
    echo.
    echo [ERROR] package_release.py exited with code %ERRORLEVEL%
    pause
    exit /b %ERRORLEVEL%
)
echo.
echo [OK] The zip is on the Desktop
timeout /t 3 >nul
