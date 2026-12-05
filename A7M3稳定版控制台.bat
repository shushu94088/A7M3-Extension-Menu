@echo off
chcp 936 >nul 2>&1
set "PYTHONIOENCODING=gbk"
set "PYTHONUTF8=0"
setlocal enabledelayedexpansion
title A7M3 拓展菜单 · 稳定版控制台 v2.20
color 0A

set "ROOT=%~dp0"
set "PYTHONPATH=%ROOT%tools\camtool-win"
set "PMCA_ROOT=%ROOT%tools\camtool-win\Sony-PMCA-RE-master"
set "CAM_USB_TIMEOUT=60000"

rem ---------- Python 探测 ----------
set "PY="
where python >nul 2>nul
if not errorlevel 1 (
  for /f "delims=" %%P in ('where python 2^>nul') do (
    if not defined PY (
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
  pause & exit /b 1
)

:MENU
cls
echo ================================================================
echo            A7M3 拓展菜单 · 稳定版控制台 v2.20
echo            14 项 3 页 · 配置 LUT / 快门音效 / 回放焦点
echo ================================================================
echo   Python: "%PY%"
echo   包目录: "%ROOT%"
echo.
echo   [1] 安装依赖（pyusb / pycryptodome / libusb-package）
echo   [2] 一键注入 6 插件（菜单/音效/触摸/回放焦点/LUT/图标）
echo   [3] 导入预置滤镜（12 款色彩风格）
echo   [4] 导入自定义 LUT（把 .cube 拖进来）
echo   [5] 导入自定义快门音效（把 .wav / .adf 拖进来）
echo   [6] 一键全流程（[1] + [2] + [3]）
echo   [7] 清理相机缓存（写入失败 / 分区满时用）
echo   [8] 查看相机日志（排障）
echo   [9] 检查 GitHub 更新
echo   [G] 捐赠支持（打开 GitHub 捐赠页）
echo   [S] 社区 / 关注（GitHub · QQ群 · 抖音）
echo   [D] 安装 / 修复 USB 驱动（包内 zadig-2.9.exe）
echo   [U] 检查相机 USB 连接 / 驱动状态（注入失败先看这个）
echo   [0] 退出
echo.
echo ================================================================
set "CHOICE="
set /p "CHOICE=请输入后回车（1-8 / 9=更新 G=捐赠 S=社区 D=驱动 U=USB诊断 0=退出）: "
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
if /i "%CHOICE%"=="u" goto USBCHK
if "%CHOICE%"=="0" goto EXIT
echo 无效选择
timeout /t 2 >nul
goto MENU

:PRECHECK
set "MISS="
for %%F in ("plugins\m3_tab7d.so" "plugins\m3_sfx13.so" "plugins\m3_touch_cfg.so" "plugins\m3_pbfocus.so" "plugins\m3_lut.so" "plugins\m3_tabicon.so" "scripts\cam_prep_v2.py" "scripts\cam_shell.py" "scripts\cam_run_plugin.py" "scripts\cam_pull_originals.py" "scripts\inst_files.sh" "tools\camtool-win\jiritsu_lib.py") do (
  if not exist "%ROOT%%%~F" set "MISS=!MISS! %%~F"
)
if defined MISS (
  echo.
  echo [X] 安装包不完整！以下文件缺失：
  echo    !MISS!
  echo.
  echo     当前目录: "%ROOT%"
  echo     解决：
  echo       1. 确认上面目录里能看到 plugins\ scripts\ tools\ 三个文件夹（bat 要和它们同级）
  echo       2. 不要只复制 .bat 单独运行；不要双击压缩包里的 bat（Windows 只临时解压单个文件）
  echo       3. 正确做法：右键 zip -> 全部解压到新文件夹 -> 进入新文件夹双击 bat
  pause
  exit /b 1
)
exit /b 0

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

:INJECT
cls
echo === 一键注入 6 插件（安全集） ===
echo 要求：相机固件 4.04、USB 连接、libusb-win32 驱动（0x0C02 + 0x0336）
echo.
call :PRECHECK
if errorlevel 1 goto MENU
echo.
echo [0/4] 检查相机 USB 连接...
"%PY%" "%ROOT%tools\usb_check.py" --quick
if errorlevel 1 (
  echo.
  echo [X] 没检测到可注入的 Sony 相机（054C:0C02 / 0x0336）
  echo     1. 相机：设置 - USB 连接 - 海量存储器（不要 MTP/自动）
  echo     2. 先运行包内 驱动修复.bat（管理员，自动绑定 0x0C02 + 0x0336）
  echo     3. 仍失败：控制台 [D] 用 Zadig 给对应设备手动装 libusb-win32
  echo     4. 换原装线/口; 关掉 Imaging Edge / PlayMemories
  echo     详细诊断请按 [U] 检查 USB 设备
  pause
  goto MENU
)
echo [1/4] 上传快门音效（无样本时本地自动合成）...
"%PY%" "%ROOT%scripts\cam_prep_v2.py"
echo.
echo [2/4] 挂载 /tmp_bt ...
"%PY%" "%ROOT%scripts\cam_shell.py" "%ROOT%scripts\inst_files.sh"
echo.
echo [2.5/4] 同步可信原厂色彩基线（用于修复恢复原厂色彩）...
"%PY%" "%ROOT%scripts\cam_factory_sync.py"
echo.
echo [3/4] 注入插件（逐个）...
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
echo [检查] 插件映射段数（期望 18 = 6 插件 x 3 段；少于此说明有插件没注入成功）...
"%PY%" "%ROOT%scripts\cam_shell.py" "grep -c plugin /proc/163/maps"
echo.
echo [4/4] 从你的相机导出 LUT 基线（仅保存到本机 tools\originals.bin）...
"%PY%" "%ROOT%scripts\cam_pull_originals.py"
echo.
if defined INJFAIL (
  echo [X] 有插件注入失败！
  echo     - 常见原因：相机没连 USB / 没进「海量存储器」/ 驱动未装 / Python 缺 pyusb
  echo     - 先 [1] 装依赖，再断电重启相机，然后只跑一次 [2]
) else (
  echo [OK] 注入完成！
  echo      MENU 第 7 类「拓展菜单」：14 项 3 页（6+6+2）
  echo      第 1 页：屏蔽曝光补偿波轮 / 相册显示焦点位置 / 菜单触摸控制 / 快门自定义音效 / 快门音效音量 / 选择快门音效
  echo      第 2 页：刷新音效列表 / 恢复全部默认 / 自定义 LUT / 恢复原厂色彩 / 快门次数 / 构图比例遮罩
  echo      第 3 页：遮罩浓度 / 构图辅助线
)
pause
goto MENU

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
pause
goto MENU

:ALL
cls
echo === 一键全流程：依赖 + 注入 + 预置滤镜 ===
call :PRECHECK
if errorlevel 1 goto MENU
"%PY%" -m pip install pyusb pycryptodome libusb-package --quiet 2>nul
call :DO_INJECT
if exist "%ROOT%tools\preset_import.py" "%PY%" "%ROOT%tools\preset_import.py" 2>nul
echo.
echo [OK] 全流程完成！打开相机 MENU 检查第 7 类「拓展菜单」
pause
goto MENU

:DO_INJECT
"%PY%" "%ROOT%scripts\cam_prep_v2.py" 2>nul
"%PY%" "%ROOT%scripts\cam_shell.py" "%ROOT%scripts\inst_files.sh" 2>nul
"%PY%" "%ROOT%scripts\cam_factory_sync.py" >nul 2>&1
for %%S in (m3_tab7d.so m3_sfx13.so m3_touch_cfg.so m3_pbfocus.so m3_lut.so m3_tabicon.so) do (
  if exist "%ROOT%plugins\%%S" (
    set "PLUGIN_PATH=%ROOT%plugins\%%S"
    "%PY%" "%ROOT%scripts\cam_run_plugin.py" >nul 2>&1
  )
)
"%PY%" "%ROOT%scripts\cam_pull_originals.py" >nul 2>&1
echo.
echo [检查] 插件映射段数（期望 18 = 6 插件 x 3 段；少于此说明有插件没注入成功）...
"%PY%" "%ROOT%scripts\cam_shell.py" "grep -c plugin /proc/163/maps"
echo.
exit /b 0

:CLEAN
cls
echo === 清理相机缓存（不改系统文件） ===
"%PY%" "%ROOT%scripts\cam_shell.py" "rm -f /tmp/jiritsu/plugin.so /tmp/jiritsu/plugin_v*.so /tmp_bt/plugin_*.so /tmp/jiritsu/u0*.bin /tmp/jiritsu/u1*.bin; rm -f /tmp/jiritsu/out_plugin.txt; df -k /tmp"
pause
goto MENU

:LOGS
cls
echo === 查看相机日志 ===
echo   1. tab7d（菜单）   2. sfx13（快门声）   3. pbfocus（回放焦点）
echo   4. dualhud（双显，已停用）   5. 全部
set "LOGC="
set /p "LOGC=选择: "
if "%LOGC%"=="1" "%PY%" "%ROOT%scripts\cam_shell.py" "cat /tmp/jiritsu/tab7d.txt"
if "%LOGC%"=="2" "%PY%" "%ROOT%scripts\cam_shell.py" "cat /tmp/jiritsu/tab7sfx13.txt"
if "%LOGC%"=="3" "%PY%" "%ROOT%scripts\cam_shell.py" "cat /tmp/jiritsu/tab7pb.txt"
if "%LOGC%"=="4" "%PY%" "%ROOT%scripts\cam_shell.py" "cat /tmp/jiritsu/tab7dual.txt"
if "%LOGC%"=="5" "%PY%" "%ROOT%scripts\cam_shell.py" "cat /tmp/jiritsu/tab7d.txt; echo ---; cat /tmp/jiritsu/tab7sfx13.txt; echo ---; cat /tmp/jiritsu/tab7pb.txt; echo ---; cat /tmp/jiritsu/tab7dual.txt"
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
echo  即将用浏览器打开 GitHub 仓库 README（底部有「捐赠 Token」一节）。
echo.
start "" "https://github.com/shushu94088/A7M3-Extension-Menu/blob/main/README.md"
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
pause
goto MENU

:USBCHK
cls
echo ================================================================
echo            相机 USB 连接 / 驱动自检
echo ================================================================
"%PY%" "%ROOT%tools\usb_check.py"
echo.
echo 提示：注入需要「海量存储器」模式 + 054C:0C02 可见；失败先看上面的判断。
pause
goto MENU
:DRIVER
cls
echo ================================================================
echo            安装 / 修复 USB 驱动（推荐先自动绑定）
echo ================================================================
echo  [推荐] 双击包内 驱动修复.bat（管理员）→ 自动装 0x0C02 + 0x0336 的 libusb-win32
echo  [手动] 以下是用 Zadig 手动绑定的步骤：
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

:EXIT
endlocal
exit /b 0
