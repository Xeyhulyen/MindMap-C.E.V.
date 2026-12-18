@echo off
setlocal
cd /d "%~dp0"
if not exist build\MindMapC.E.V.exe (
    echo [ERROR] build\MindMapC.E.V.exe not found. Run build.bat first.
    pause
    exit /b 1
)
start "" "%~dp0build\MindMapC.E.V.exe" %*
