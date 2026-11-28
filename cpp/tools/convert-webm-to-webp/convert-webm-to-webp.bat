@echo off
setlocal
chcp 65001 >nul
set "NODE_EXE=node"
where node >nul 2>nul
if errorlevel 1 set "NODE_EXE=C:\Program Files\nodejs\node.exe"
"%NODE_EXE%" "%~dp0convert-webm-to-webp.mjs" %*
exit /b %ERRORLEVEL%
