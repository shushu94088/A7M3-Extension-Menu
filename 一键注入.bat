@echo off
chcp 936 >nul 2>&1
set "PYTHONIOENCODING=gbk"
set "PYTHONUTF8=0"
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
  echo [INFO] installing pyusb ...
  "%PY%" -m pip install pyusb --quiet
)
"%PY%" -c "import usb" >nul 2>nul
if errorlevel 1 (
  echo [ERROR] pyusb missing - run:  "%PY%" -m pip install pyusb
  goto fail
)
"%PY%" -c "from Crypto.Hash import SHA256" >nul 2>nul
if errorlevel 1 (
  echo [INFO] installing pycryptodome ...
  "%PY%" -m pip install pycryptodome --quiet
)
"%PY%" -c "from Crypto.Hash import SHA256" >nul 2>nul
if errorlevel 1 (
  echo [ERROR] pycryptodome missing - run:  "%PY%" -m pip install pycryptodome
  goto fail
)
echo using python: %PY%
title A7M3 Extension Menu - 4-Stage Inject (preflight/inject/accept/rollback)

echo === [Stage 1/4] preflight (read-only: USB / model 0x3e0005 / ELF gate / delivery) ===
"%PY%" "%ROOT%preflight.py"
if errorlevel 1 goto fail_preflight

echo === [Stage 2/4] upload shutter sound + payload ===
call :run2 "%SCRIPTS%\cam_prep_v2.py"
if errorlevel 1 goto fail
call :run2 "%SCRIPTS%\cam_shell.py" "%SCRIPTS%\inst_files.sh"
if errorlevel 1 goto fail

echo [1/6] extension menu (14 items) ...
set PLUGIN_PATH=%PLUG%\m3_tab7d.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo [2/6] custom shutter sound ...
set PLUGIN_PATH=%PLUG%\m3_sfx13.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo [3/6] menu touch ...
set PLUGIN_PATH=%PLUG%\m3_touch_cfg.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo [4/6] playback focus box ...
set PLUGIN_PATH=%PLUG%\m3_pbfocus.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo [5/6] custom LUT engine ...
set PLUGIN_PATH=%PLUG%\m3_lut.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo [6/6] tab icon layout ...
set PLUGIN_PATH=%PLUG%\m3_tabicon.so
call :run2 "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo === [Stage 3/4] acceptance logs (read-only) ===
echo   OK criteria: bootguard ends with o (healthy), GATE OFF hits = 0
"%PY%" "%SCRIPTS%\cam_shell.py" "echo == bootguard ==; cat /tmp/jiritsu/m3bootguard.txt 2>/dev/null; echo; echo == GATE OFF hits (0 = good) ==; grep -c 'GATE OFF' /tmp/jiritsu/tab7*.txt 2>/dev/null; echo == plugin log tails ==; for f in /tmp/jiritsu/tab7*.txt; do echo ---- $f ----; tail -n 4 $f 2>/dev/null; done"
if errorlevel 1 echo [WARN] log pull failed - check USB, re-run scripts\cam_pull_logs.py

echo === [Stage 4/4] rollback (keep this window) ===
echo   1) EMERGENCY STOP: create empty file /tmp/jiritsu/M3_OFF (or /setting/M3_OFF),
echo      e.g. python scripts\cam_shell.py "echo > /tmp/jiritsu/M3_OFF" then re-inject;
echo      all plugins sleep (GATE OFF in logs). Delete the file to resume.
echo   2) boot_guard latch recovery (after crash loops): delete /tmp/jiritsu/m3bootguard.txt
echo   3) FULL rollback: power off the camera - pure RAM plugins vanish (zero flash writes).
echo === ALL DONE - MENU ext (3 pages / 14 items) ===
pause
exit /b 0

:fail_preflight
echo [FAIL] preflight failed - do NOT inject (read-only, camera untouched)
pause
exit /b 1

:fail
echo [FAIL] see message above (check camera USB / retry)
pause
exit /b 1

goto :eof

:run2
for /L %%i in (1,1,3) do (
  "%PY%" %1 %2 %3
  if !errorlevel! equ 0 exit /b 0
  echo   [retry %%i/3] USB transition, wait 5s ...
  ping -n 6 127.0.0.1 >nul
)
exit /b 1
