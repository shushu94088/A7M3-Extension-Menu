@echo off
setlocal enabledelayedexpansion
title A7M3 拓展菜单 · 稳定版控制台 v2.10（14 项 / 3 页 · 更新检测）
color 0A

set "ROOT=%~dp0"
set "PYTHONPATH=%ROOT%tools\camtool-win"
set "PMCA_ROOT=%ROOT%tools\camtool-win\Sony-PMCA-RE-master"
set "CAM_USB_TIMEOUT=60000"

rem ---------- Python 探测（跳过 Microsoft Store 占位） ----------
set "PY="
for /f "delims=" %%P in ('where python 2^>nul') do (
  if not defined PY (
    echo %%P|findstr /I "WindowsApps" >nul
    if errorlevel 1 (
      "%%P" -c "import sys" >nul 2>nul
      if not errorlevel 1 set "PY=%%P"
    )
  )
)
for /f "delims=" %%P in ('where python3 2^>nul') do (
  if not defined PY (
    echo %%P|findstr /I "WindowsApps" >nul
    if errorlevel 1 (
      "%%P" -c "import sys" >nul 2>nul
      if not errorlevel 1 set "PY=%%P"
    )
  )
)
if not defined PY (
  where py >nul 2>nul
  if not errorlevel 1 (
    py -3 -c "import sys" >nul 2>nul
    if not errorlevel 1 set "PY=py"
  )
)
if not defined PY if exist "%ROOT%tools\python\python.exe" set "PY=%ROOT%tools\python\python.exe"
if not defined PY for /d %%D in ("%LOCALAPPDATA%\Programs\Python\Python3*") do (
  if not defined PY if exist "%%D\python.exe" set "PY=%%D\python.exe"
)
if not defined PY for /d %%D in ("C:\Python3*") do (
  if not defined PY if exist "%%D\python.exe" set "PY=%%D\python.exe"
)
if not defined PY if exist "%USERPROFILE%\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe" set "PY=%USERPROFILE%\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe"
if not defined PY (
  echo [X] 未找到 Python 3！
  echo     请安装 python.org 版并勾选 Add to PATH；
  echo     或把便携版解压到本目录 tools\python\ 下。
  echo     安装后重新双击本控制台。
  pause & exit /b 1
)

:MENU
cls
echo ================================================================
echo            A7M3 拓展菜单 · 稳定版控制台 v2.10
echo           14 项 3 页 · 配置 LUT / 快门音效 / 回放焦点
echo ================================================================
echo   Python: "%PY%"
echo   包目录: "%ROOT%"
echo.
echo   [1] 安装依赖（pyusb / pycryptodome / libusb-package）
echo   [2] 一键注入 6 插件（安全集：菜单/音效/触摸/回放焦点/LUT/图标）
echo   [3] 导入预置滤镜（12 款色彩风格，一次全部上传）
echo   [4] 导入自定义 LUT（把 .cube 拖进来）
echo   [5] 导入自定义快门音效（把 .wav / .adf 拖进来）
echo   [6] 一键全流程（[1] + [2] + [3]）
echo   [7] 清理相机缓存（写入失败 / 分区满时用）
echo   [8] 查看相机日志（排障）
echo   [9] 检查 GitHub 更新（看是否有新版本）
echo   [G] 捐赠支持（打开 GitHub 捐赠页）
echo   [S] 社区 / 关注（GitHub · QQ群 · 抖音）
echo   [D] 安装 / 修复 USB 驱动（包内 zadig-2.9.exe）
echo   [0] 退出
echo.
echo ================================================================
set "CHOICE="
set /p "CHOICE=请输入后回车（1-8 / 9=更新 G=捐赠 S=社区 D=驱动 0=退出）: "

if "%CHOICE%"=="1" goto DEPS
if "%CHOICE%"=="2" goto INJECT
if "%CHOICE%"=="3" goto PRESETS
if "%CHOICE%"=="4" goto LUT
if "%CHOICE%"=="5" goto SOUND
if "%CHOICE%"=="6" goto ALL
if "%CHOICE%"=="7" goto CLEAN
if "%CHOICE%"=="8" goto LOGS
if "%CHOICE%"=="9" goto UPDATE
if /i "%CHOICE%"=="g" goto DONATE
if /i "%CHOICE%"=="s" goto SOCIAL
if /i "%CHOICE%"=="d" goto DRIVER
if "%CHOICE%"=="0" goto EXIT
echo 无效选择
timeout /t 2 >nul
goto MENU

rem ================================================================
rem 包完整性检查：缺文件时给出明确提示（不会静默跳过）
:PRECHECK
set "MISS="
for %%F in ("plugins\m3_tab7d.so" "plugins\m3_sfx13.so" "plugins\m3_touch_cfg.so" "plugins\m3_pbfocus.so" "plugins\m3_lut.so" "plugins\m3_tabicon.so" "scripts\cam_prep_v2.py" "scripts\cam_shell.py" "scripts\cam_run_plugin.py" "scripts\inst_files.sh" "tools\camtool-win\jiritsu_lib.py" "tools\camtool-win\Sony-PMCA-RE-master\pmca-console.py") do (
  if not exist "%ROOT%%%~F" set "MISS=!MISS! %%~F"
)
if defined MISS (
  echo.
  echo [X] 安装包不完整！以下文件缺失：
  echo    !MISS!
  echo.
  echo     原因通常是：解压不完整 / 杀毒软件误删了 .py 脚本 / 只复制了部分文件。
  echo     解决：重新下载完整压缩包，右键「全部解压」到新文件夹；
  echo           如有杀毒/安全软件弹窗，请把本文件夹加入信任后重新解压。
  pause
  exit /b 1
)
exit /b 0

rem ================================================================
:DEPS
cls
echo === 安装依赖（Python: "%PY%"） ===
"%PY%" -m pip install pyusb pycryptodome libusb-package --quiet
if errorlevel 1 (
  echo [!] 整包安装失败，逐个安装 ...
  "%PY%" -m pip install pyusb --quiet
  "%PY%" -m pip install pycryptodome --quiet
  "%PY%" -m pip install libusb-package --quiet
)
"%PY%" -c "import usb; from Crypto.Hash import SHA256" >nul 2>nul
if errorlevel 1 (
  echo [!] 依赖仍缺失，请手动运行:
  echo     "%PY%" -m pip install pyusb pycryptodome
) else (
  echo [OK] 依赖齐全
)
pause
goto MENU

rem ================================================================
:INJECT
cls
echo === 一键注入 6 插件（稳定版安全集） ===
echo 要求：相机固件 4.04、USB 连接、Zadig 已装 libusb-win32 驱动
echo.
call :PRECHECK
if errorlevel 1 goto MENU
echo [1/4] 上传快门音效 + 双显载荷 ...
"%PY%" "%ROOT%scripts\cam_prep_v2.py"
if errorlevel 1 echo [!] 步骤 1 失败（见上方输出）
echo.
echo [2/4] 挂载 /tmp_bt 并安装双显载荷 ...
"%PY%" "%ROOT%scripts\cam_shell.py" "%ROOT%scripts\inst_files.sh"
if errorlevel 1 echo [!] 步骤 2 失败（见上方输出）
echo.
echo [3/4] 注入插件（逐个，失败时不要重复注入）...
set "INJFAIL="
for %%S in (m3_tab7d.so m3_sfx13.so m3_touch_cfg.so m3_pbfocus.so m3_lut.so m3_tabicon.so) do (
  if exist "%ROOT%plugins\%%S" (
    set "PLUGIN_PATH=%ROOT%plugins\%%S"
    echo   - %%S ...
    "%PY%" "%ROOT%scripts\cam_run_plugin.py" > "%TEMP%\m3inj.log" 2>&1
    findstr /C:"RESULT: dlopen OK" "%TEMP%\m3inj.log" >nul 2>nul
    if errorlevel 1 (
      echo     [!] 注入失败，错误输出：
      type "%TEMP%\m3inj.log"
      set "INJFAIL=1"
    ) else (
      echo     [OK]
    )
  )
)
echo.
echo [4/4] 从你的相机导出 LUT 基线（仅保存到本机 tools\originals.bin）...
"%PY%" "%ROOT%scripts\cam_pull_originals.py"
echo.
if defined INJFAIL (
  echo [X] 有插件注入失败！
  echo     - 常见原因：相机没连 USB / 没进「海量存储器」模式 / 驱动未装 / Python 缺 pyusb
  echo     - 先执行 [1] 装依赖，再断电重启相机，然后只跑一次 [2]
) else (
  echo [OK] 注入完成！
  echo      MENU 第 7 类「拓展菜单」：14 项 3 页（6+6+2）
  echo      第 2 页：刷新音效列表 / 恢复全部默认 / 自定义 LUT / 恢复原厂色彩 / 快门次数 / 构图比例遮罩
  echo      第 3 页：遮罩浓度 / 构图辅助线
  echo      提示：菜单已移除「试听」「双显」两行；实验功能不在稳定版提供
)
pause
goto MENU

rem ================================================================
rem ================================================================
:PRESETS
cls
echo === 导入预置滤镜（12 款） ===
call :PRECHECK
if errorlevel 1 goto MENU
if exist "%ROOT%tools\preset_import.py" (
  "%PY%" "%ROOT%tools\preset_import.py"
) else (
  echo [X] tools\preset_import.py 不存在（安装包不完整）
)
pause
goto MENU

rem ================================================================
:LUT
cls
echo === 导入自定义 LUT ===
echo 把 .cube 文件拖到本窗口（或手动输入路径），回车确认：
set "CUBEFILE="
set /p "CUBEFILE=路径: "
if not defined CUBEFILE goto MENU
set "CUBEFILE=%CUBEFILE:"=%"
if not exist "%CUBEFILE%" (
  echo [X] 找不到文件: "%CUBEFILE%"
  pause
  goto MENU
)
"%PY%" "%ROOT%tools\lut_import.py" "%CUBEFILE%"
echo.
echo 提示：立刻看效果需切一次「创意风格」刷新取景缓存
pause
goto MENU

rem ================================================================
:SOUND
cls
echo === 导入自定义快门音效 ===
echo 把 .wav / .adf 文件拖到本窗口（或先放进 sounds 目录，直接回车=导入全部）
set "SNDFILE="
set /p "SNDFILE=路径（可留空）: "
if not defined SNDFILE (
  "%PY%" "%ROOT%tools\sound_import.py"
) else (
  "%PY%" "%ROOT%tools\sound_import.py" %SNDFILE%
)
echo.
echo 提示：菜单「刷新音效列表」后即可在「选择快门音效」里选中
pause
goto MENU

rem ================================================================
:ALL
cls
echo === 一键全流程：依赖 + 注入 + 预置滤镜 ===
call :PRECHECK
if errorlevel 1 goto MENU
echo.
call :DO_DEPS
echo.
call :DO_INJECT
echo.
call :DO_PULL
"%PY%" "%ROOT%scripts\cam_pull_originals.py" 2>nul
exit /b 0
:DO_PRESETS
echo.
echo [OK] 全流程完成！打开相机 MENU 检查第 7 类「拓展菜单」
pause
goto MENU

:DO_DEPS
"%PY%" -m pip install pyusb pycryptodome libusb-package --quiet 2>nul
exit /b 0

:DO_INJECT
"%PY%" "%ROOT%scripts\cam_prep_v2.py" 2>nul
"%PY%" "%ROOT%scripts\cam_shell.py" "%ROOT%scripts\inst_files.sh" 2>nul
for %%S in (m3_tab7d.so m3_sfx13.so m3_touch_cfg.so m3_pbfocus.so m3_lut.so m3_tabicon.so) do (
  if exist "%ROOT%plugins\%%S" (
    set "PLUGIN_PATH=%ROOT%plugins\%%S"
    echo   - %%S
    "%PY%" "%ROOT%scripts\cam_run_plugin.py" >nul 2>&1
  )
)
exit /b 0

:DO_PRESETS
if exist "%ROOT%tools\preset_import.py" "%PY%" "%ROOT%tools\preset_import.py" 2>nul
exit /b 0

rem ================================================================
:CLEAN
cls
echo === 清理相机缓存（不改系统文件） ===
"%PY%" "%ROOT%scripts\cam_shell.py" "rm -f /tmp/jiritsu/plugin.so /tmp/jiritsu/plugin_v*.so /tmp_bt/plugin_*.so /tmp/jiritsu/u0*.bin /tmp/jiritsu/u1*.bin; rm -f /tmp/jiritsu/out_plugin.txt; df -k /tmp"
echo.
echo 已清理 plugin*.so / u*.bin；libOb5.so 等系统文件未动
pause
goto MENU

rem ================================================================
:LOGS
cls
echo === 查看相机日志 ===
echo   1. tab7d（菜单）     2. sfx13（快门声）   3. pbfocus（回放焦点）
echo   4. dualhud（双显，已停用）  5. 全部
set "LOGC="
set /p "LOGC=选择: "
if "%LOGC%"=="1" "%PY%" "%ROOT%scripts\cam_shell.py" "cat /tmp/jiritsu/tab7d.txt"
if "%LOGC%"=="2" "%PY%" "%ROOT%scripts\cam_shell.py" "cat /tmp/jiritsu/tab7sfx13.txt"
if "%LOGC%"=="3" "%PY%" "%ROOT%scripts\cam_shell.py" "cat /tmp/jiritsu/tab7pb.txt"
if "%LOGC%"=="4" "%PY%" "%ROOT%scripts\cam_shell.py" "cat /tmp/jiritsu/tab7dual.txt"
if "%LOGC%"=="5" "%PY%" "%ROOT%scripts\cam_shell.py" "cat /tmp/jiritsu/tab7d.txt; echo ---; cat /tmp/jiritsu/tab7sfx13.txt; echo ---; cat /tmp/jiritsu/tab7pb.txt; echo ---; cat /tmp/jiritsu/tab7dual.txt"
pause
goto MENU

rem ================================================================
:DRIVER
cls
echo ================================================================
echo            安装 / 修复 USB 驱动（Zadig 2.9，一次性）
echo ================================================================
echo  本包已附带官方 Zadig（GPL-3.0，源码 github.com/pbatard/libwdi）。
echo  步骤：
echo   1. 运行 tools\camtool-win\zadig-2.9.exe（需管理员）
echo   2. Options -^> List All Devices
echo   3. 选中 Sony 相机（ILCE-7M3 / 054C:...）
echo   4. 驱动选 libusb-win32，点 Install / Reinstall
echo   5. 装好后拔插 USB（或重启相机）
echo.
if exist "%ROOT%tools\camtool-win\zadig-2.9.exe" (
  start "" "%ROOT%tools\camtool-win\zadig-2.9.exe"
) else (
  echo [i] 包内未找到 zadig-2.9.exe，改为打开官方下载页
  start "" "https://zadig.akeo.ie/"
)
pause
goto MENU
:UPDATE
cls
echo === 检查 GitHub 更新 ===
if not exist "%ROOT%tools\check_update.py" (
  echo [X] tools\check_update.py 缺失（安装包不完整）
  pause
  goto MENU
)
"%PY%" "%ROOT%tools\check_update.py"
pause
goto MENU
:DONATE
cls
echo ================================================================
echo            感谢支持 A7M3 拓展菜单！
echo ================================================================
echo  如果这个项目让你的 A7M3 焕发新生，欢迎投喂 Token 助力开发。
echo  即将用浏览器打开 GitHub 仓库 README（底部有「捐赠 Token」一节），
echo  可在页面下方查看微信赞赏码 / 支付宝收款码。
echo.
start "" "https://github.com/shushu94088/A7M3-Extension-Menu/blob/main/README.md"
echo  每一份支持都是下一次更新的燃料！谢谢！
pause
goto MENU
:SOCIAL
cls
echo ================================================================
echo            社区 / 关注
echo ================================================================
echo   GitHub : https://github.com/shushu94088/A7M3-Extension-Menu
echo   QQ 群  : 854713912  （A7M3 交流研究学习）
echo   抖音   : 搜索 shushu94088（鼠鼠）获取开发动态与教程
echo.
start "" "https://github.com/shushu94088/A7M3-Extension-Menu"
echo  （已尝试用浏览器打开 GitHub 页面；QQ群/抖音请手动搜索）
pause
goto MENU
:EXIT
endlocal
exit /b 0
