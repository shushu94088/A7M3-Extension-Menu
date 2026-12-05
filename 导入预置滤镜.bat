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
title A7M3 Preset Color Styles Import
echo === A7M3 预置色彩风格滤镜一键导入（12 款）===
echo 将上传 luts\ 全部预置表到相机 /tmp/jiritsu/luts/
echo 可选参数：拖到本 bat 前也可，格式 "--apply 03_Velvia.bin" 上传后立即应用一款
call :run2 "%ROOT%tools\preset_import.py" %1 %2
if errorlevel 1 goto fail
pause
exit /b 0

:fail
echo [FAIL] 检查相机连接与 luts\ 预置目录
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
