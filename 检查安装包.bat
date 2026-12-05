chcp 936 >nul 2>&1
set "PYTHONIOENCODING=gbk"
set "PYTHONUTF8=0"
@echo off
cd /d "%~dp0"
echo ============================================================
echo 检查安装包完整性
echo ============================================================
echo 当前目录: %CD%
echo.
set "BAD=0"
for %%D in (plugins scripts tools docs luts) do (
  if exist "%%D\" (echo [OK]   %%D\) else (echo [缺失] %%D\ & set "BAD=1")
)
for %%F in ("A7M3稳定版控制台.bat" "plugins\m3_tab7d.so" "plugins\m3_sfx13.so" "scripts\cam_prep_v2.py" "scripts\cam_run_plugin.py" "tools\camtool-win\jiritsu_lib.py" "tools\camtool-win\zadig-2.9.exe") do (
  if exist "%%~F" (echo [OK]   %%~F) else (echo [缺失] %%~F & set "BAD=1")
)
echo.
if "%BAD%"=="1" (
  echo [X] 有文件缺失：请重新「全部解压」整个 zip 到新文件夹后，再双击控制台。
  echo     当前目录若是压缩包临时目录 / 桌面单个文件，都会缺文件。
) else (
  echo [OK] 安装包完整，可以双击控制台使用。
)
pause
