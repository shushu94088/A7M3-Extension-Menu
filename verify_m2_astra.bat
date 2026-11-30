@echo off
rem ===========================================================================
rem  verify_m2_astra.bat - M2「ASTRA 菜单」单插件上机验收（纯 RAM 注入，零 flash）
rem
rem  只注入一个插件：build\m3_astra_menu.so（不要与 一键注入.bat 的 7 个插件同时用，
rem  它们各自都往第 7 大类挂树；请先给相机断电重启，保证是干净的原厂状态）。
rem
rem  前置：相机开机 -> 菜单 设置 -> USB 连接 -> 海量存储器；USB 线连接电脑；
rem        （libusb0 驱动需已按 README 用 Zadig 装好）
rem  产物：scripts\out\last_plugin_out.txt（注入器输出）、本窗口日志
rem  回滚：断电重启（RAM 插件全部消失），或建 /tmp/jiritsu/M3_OFF 后重新注入
rem ===========================================================================
setlocal enabledelayedexpansion
set ROOT=%~dp0
set PKG=%ROOT%
set CAMTOOL=%ROOT%tools\camtool-win
set PYTHONPATH=%CAMTOOL%
set PMCA_ROOT=%CAMTOOL%\Sony-PMCA-RE-master
set SCRIPTS=%ROOT%scripts

rem ---- find a working Python 3 ----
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
  goto fail
)
"%PY%" -c "import usb" >nul 2>nul
if errorlevel 1 (
  echo [ERROR] pyusb missing - run:  "%PY%" -m pip install pyusb
  goto fail
)
echo using python: %PY%
title A7M3 M2 ASTRA menu - single plugin RAM inject

echo === [1/5] 插件 ELF 门禁（本地，只读） ===
"%PY%" "%SCRIPTS%\check_astra_elf.py"
if errorlevel 1 goto fail

echo === [2/5] preflight 只读体检（USB / 机型 ILCE-7M3 / 插件集 / 交付） ===
"%PY%" "%ROOT%preflight.py"
if errorlevel 1 goto fail_preflight

echo === [3/5] 注入 M2 插件（纯 RAM，单插件） ===
set PLUGIN_PATH=%ROOT%build\m3_astra_menu.so
if not exist "%PLUGIN_PATH%" (
  echo [ERROR] missing %PLUGIN_PATH% - run build_astra_menu.sh in WSL first
  goto fail
)
call :run_retry "%SCRIPTS%\cam_run_plugin.py"
if errorlevel 1 goto fail

echo === [4/5] 读取相机侧日志取证（只读） ===
call :run_retry "%SCRIPTS%\cam_shell.py" "%SCRIPTS%\astra_accept.sh"
if errorlevel 1 echo [WARN] 日志读取失败 - 不影响插件已在 RAM 中运行，可在相机上直接看 MENU

echo === [5/5] 验收判据 ===
echo   相机画面：MENU 顶栏出现第 7 个大类「ASTRA」；
echo             4 页标题 = 拍摄 / 曝光·颜色 / 对焦 / 设置；每页 4 行；
echo             行标题/选项为 5 代 ASTRA 中文（如 对焦模式=单次AF/连续AF/…、ISO 阶梯）。
echo   日志判据：上面 [4/5] 输出里 ——
echo             "m3_astra_menu M2: enter" = 1
echo             "text hooks=3/3"          = 1
echo             "MGR installed"           = 1
echo             "mounted astra menu (M2)" = 1
echo             "slot identity fail" / "root bad" / "templates bad" / "MGR vptr mismatch" = 0
echo   GATE OFF 命中 = 0；无 M3_OFF 文件。
echo.
echo === 回滚（任选其一，均不写 flash） ===
echo   1) 断电重启：RAM 插件全部消失，恢复原厂；
echo   2) 紧急停车：scripts\cam_shell.py "echo > /tmp/jiritsu/M3_OFF" 后重新注入 -> 插件休眠；
echo   3) 熔断解锁：删 /tmp/jiritsu/m3bootguard.txt。
echo === DONE ===
pause
exit /b 0

:fail_preflight
echo [FAIL] preflight 未通过（只读，相机未被改动）——先解决 USB/驱动/机型问题
pause
exit /b 1

:fail
echo [FAIL] 见上方错误（检查 USB 连接 / 相机是否在「海量存储器」模式）
pause
exit /b 1

:run_retry
for /L %%i in (1,1,3) do (
  "%PY%" %1 %2
  if !errorlevel! equ 0 exit /b 0
  echo   [retry %%i/3] USB 状态切换，等 5s ...
  ping -n 6 127.0.0.1 >nul
)
exit /b 1
