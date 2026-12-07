@echo off
setlocal
set "client=%~dp0YGO-PRO-Training.exe"
if not exist "%client%" (
    echo Run this script from the extracted YGO-PRO-Training application folder.
    exit /b 1
)
if /i "%~1"=="--check" goto check
if /i "%~1"=="--settings" goto settings
if "%~1"=="" goto update
start "" /wait "%client%" --set-resource-path "%~f1\."
goto report
:update
if not exist "%~dp0resources.conf" goto settings
start "" /wait "%client%" --check-resources
goto report
:check
start "" /wait "%client%" --check-resources
goto report
:settings
start "" /wait "%client%" --resource-settings
exit /b %errorlevel%
:report
set "result=%errorlevel%"
if exist "%~dp0resources-update.log" type "%~dp0resources-update.log"
if not "%result%"=="0" echo Resource operation failed. See resources-update.log.
exit /b %result%
