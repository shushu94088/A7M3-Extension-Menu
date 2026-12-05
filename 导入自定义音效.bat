@echo off
chcp 936 >nul 2>&1
set "PYTHONIOENCODING=gbk"
set "PYTHONUTF8=0"
setlocal enabledelayedexpansion
set ROOT=%~dp0
set CAMTOOL=%ROOT%tools\camtool-win
set PYTHONPATH=%CAMTOOL%
set PMCA_ROOT=%CAMTOOL%\Sony-PMCA-RE-master

rem ---- find python ----
set PY=
for /f "delims=" %%P in ('where python 2^>nul') do if not defined PY (
  "%%P" -c "import sys" >nul 2>nul && set "PY=%%P"
)
if not defined PY for /f "delims=" %%P in ('where python3 2^>nul') do if not defined PY (
  "%%P" -c "import sys" >nul 2>nul && set "PY=%%P"
)
if not defined PY if exist "%ROOT%tools\python\python.exe" set "PY=%ROOT%tools\python\python.exe"
if not defined PY (
  echo [ERROR] Python 3 not found. Install from python.org (check "Add to PATH").
  pause
  exit /b 1
)

title A7M3 Custom Shutter Sound Import
echo ============================================
echo   A7M3 自定义快门声一键导入
echo   用法: 拖 .wav / .adf 文件到本窗口或本脚本上
echo   或把文件放进 sounds\ 文件夹后双击本脚本(批量导入)
echo ============================================
echo.

set FILES=%*
if "%FILES%"=="" (
  if not exist "%ROOT%sounds" mkdir "%ROOT%sounds"
  echo [批量模式] 导入 sounds\ 文件夹下全部 .wav/.adf ...
) else (
  echo [单文件模式] 导入指定文件 ...
)

"%PY%" "%ROOT%tools\sound_import.py" %*
if errorlevel 1 goto fail
echo.
pause
exit /b 0

:fail
echo.
echo [FAIL] 导入未完成（检查相机 USB 连接与文件路径）
pause
exit /b 1
