@echo off
setlocal
set "host=%~dp0..\build\frontend-test\bin\Release\project-dillen.exe"
if not exist "%host%" set "host=%~dp0..\Project-Dillen\build\frontend-test\bin\Release\project-dillen.exe"
if not exist "%host%" (
    echo Build the Project-Dillen Release desktop target first. 1>&2
    exit /b 2
)
"%host%" --window --session "%~dp0assembly\game.dsession" %*
exit /b %errorlevel%
