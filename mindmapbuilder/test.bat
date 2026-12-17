@echo off
setlocal
cd /d "%~dp0"
chcp 65001 >nul
if not exist build\selftest.exe (
    echo [ERROR] build\selftest.exe not found. Run build.bat first.
    exit /b 1
)
build\selftest.exe
set "RC=%ERRORLEVEL%"
echo.
if "%RC%"=="0" (echo All tests passed.) else (echo Some tests failed.)
exit /b %RC%
