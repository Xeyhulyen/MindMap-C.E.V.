@echo off
rem Build entry point: the real logic lives in build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build.ps1"
exit /b %ERRORLEVEL%
