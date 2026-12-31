@echo off
set PYTHONUTF8=1
set PYTHONIOENCODING=utf-8
setlocal
cd /d "%~dp0"
title MoInk R2.5.1 Build

echo.
echo ================================================
echo    MoInk R2.5.1 Firmware - One Click Build
echo ================================================
echo.

set "PY="
where python >nul 2>nul && set "PY=python"
if not defined PY (
  where py >nul 2>nul && set "PY=py"
)
if not defined PY (
  echo [ERROR] Python not found.
  echo Install Python 3.10+ and CHECK "Add Python to PATH" during install.
  pause
  exit /b 1
)
echo [1/7] Python : %PY%

"%PY%" -m platformio --version >nul 2>nul
if errorlevel 1 (
  echo [2/7] Installing PlatformIO, please wait...
  "%PY%" -m pip install --upgrade platformio
  if errorlevel 1 goto :fail
) else (
  echo [2/7] PlatformIO : ready
)

"%PY%" -c "import esptool" >nul 2>nul
if errorlevel 1 (
  echo [3/7] Installing esptool...
  "%PY%" -m pip install --upgrade esptool
  if errorlevel 1 goto :fail
) else (
  echo [3/7] esptool : ready
)

echo [4/7] Pre-build check (path &amp; cache)...
set "PYTHONUTF8="
set "PYTHONIOENCODING="
"%PY%" tools\prebuild_check.py
if errorlevel 1 goto :fail
set "PYTHONUTF8=1"
set "PYTHONIOENCODING=utf-8"

echo [5/7] Generating embedded page...
"%PY%" tools\make_index_header.py
if errorlevel 1 goto :fail

echo [6/7] Compiling firmware (first time downloads toolchain, 10-30 min)...
"%PY%" -m platformio run -e moink
if errorlevel 1 goto :fail

echo [7/7] Packing flash files...
"%PY%" tools\package_bins.py r2.5.1
if errorlevel 1 goto :fail

if not exist "编译完成" mkdir "编译完成"
copy /Y moink_r2.5.1_app.bin    "编译完成\moink_R2.5.1_app.bin"    >nul
copy /Y moink_r2.5.1_merged.bin "编译完成\moink_R2.5.1_merged.bin" >nul

echo.
echo ================================================
echo   BUILD OK! Files are in folder "编译完成"
echo   app.bin    - upload via web page (OTA)
echo   merged.bin - USB flash / rescue
echo ================================================
echo.
start "" "编译完成"
pause
exit /b 0

:fail
echo.
echo [BUILD FAILED]
echo Please screenshot the error text above and send it to me.
echo Or run "诊断.bat" and send me 诊断报告.txt
pause
exit /b 1
