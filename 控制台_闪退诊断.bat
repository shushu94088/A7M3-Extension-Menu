@echo off
chcp 936 >nul 2>&1
set "PYTHONIOENCODING=gbk"
set "PYTHONUTF8=0"
title A7M3 控制台启动器（闪退诊断）
cd /d "%~dp0"
echo 正在启动控制台...
echo.

call "A7M3稳定版控制台.bat"

echo.
echo ============================================================
echo 控制台已退出，errorlevel=%errorlevel%
echo 如果上面【没有任何输出】就退出了：请把本窗口截图发给作者；
echo 也请确认 .bat 文件默认打开方式是「Windows 命令处理程序」
echo （被 VSCode/记事本关联时双击不会运行，看起来像闪退）。
echo ============================================================
pause
