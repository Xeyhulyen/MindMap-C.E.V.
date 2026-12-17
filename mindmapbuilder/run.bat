@echo off
setlocal
cd /d "%~dp0"
if not exist build\MindMapBuilder.exe (
    echo [ERROR] build\MindMapBuilder.exe not found. Run build.bat first.
    pause
    exit /b 1
)
start "" "%~dp0build\MindMapBuilder.exe" %*
