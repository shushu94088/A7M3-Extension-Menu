@echo off
setlocal enabledelayedexpansion
set ROOT=%~dp0
set PKG=%ROOT%
set CAMTOOL=%ROOT%tools\camtool-win
set PYTHONPATH=%CAMTOOL%
set PMCA_ROOT=%CAMTOOL%\Sony-PMCA-RE-master
set SCRIPTS=%ROOT%scripts
set PLUG=%ROOT%plugins

rem ---- find a working Python 3 (skip Microsoft Store stub) ----
set PY=
for /f "delims=" %%P in ('where python 2^>nul') do if not defined PY (
  "%%P" -c "import sys" >nul 2>nul && set "PY=%%P"
)
if not defined PY for /f "delims=" %%P in ('where python3 2^>nul') do if not defined PY (
  "%%P" -c "import sys" >nul 2>nul && set "PY=%%P"
)
if not defined PY if exist "%ROOT%tools\python\python.exe" set "PY=%ROOT%tools\python\python.exe"
if not defined PY if exist "C:\Users\bilib\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe" set "PY=C:\Users\bilib\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe"
if not defined PY (
  echo [ERROR] Python 3 not found.
  echo   Install from python.org and check "Add to PATH",
  echo   or copy a portable python into tools\python\
  goto fail
)
"%PY%" -c "import usb" >nul 2>nul
if errorlevel 1 (
  echo [ERROR] pyusb missing - run:  "%PY%" -m pip install pyusb
  goto fail
)
echo using python: %PY%
title A7M3 Extension Menu - One Click Inject

echo === upload shutter sound + payload ===
call :run2 "%SCRIPTS%\cam_prep_v2.py"
if errorlevel 1 goto fail
call :run2 "%SCRIPTS%\cam_shell.py" "%SCRIPTS%\inst_files.sh"
if errorlevel 1 goto fail

echo [1/7] extension menu (12 items) ...
set PLUGIN_PATH=%PLUG%\m3_tab7d.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo [2/7] custom shutter sound ...
set PLUGIN_PATH=%PLUG%\m3_sfx13.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo [3/7] menu touch ...
set PLUGIN_PATH=%PLUG%\m3_touch_cfg.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo [4/7] dual HUD ...
set PLUGIN_PATH=%PLUG%\m3_dualhud.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo [5/7] playback focus box ...
set PLUGIN_PATH=%PLUG%\m3_pbfocus.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo [6/7] custom LUT engine ...
set PLUGIN_PATH=%PLUG%\m3_lut.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo [7/7] tab icon layout ...
set PLUGIN_PATH=%PLUG%\m3_tabicon.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo === ALL DONE - MENU ext (2 pages / 12 items) ===
pause
exit /b 0

:fail
echo [FAIL] see message above (check camera USB / retry)
pause
exit /b 1

goto :eof

:run2
for /L %%i in (1,1,3) do (
  "%PY%" %1 %2
  if !errorlevel! equ 0 exit /b 0
  echo   [retry %%i/3] USB transition, wait 5s ...
  ping -n 6 127.0.0.1 >nul
)
exit /b 1
