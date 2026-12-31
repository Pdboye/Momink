#!/usr/bin/env bash
set -e
cd "$(dirname "$0")"
echo "================================================"
echo "  MoInk R2.5.1 固件一键编译"
echo "================================================"

PY="${PY:-python3}"
command -v "$PY" >/dev/null || { echo "[错误] 找不到 python3"; exit 1; }
echo "[1/7] Python 已就绪: $PY"

if ! "$PY" -m platformio --version >/dev/null 2>&1; then
  echo "[2/7] 安装 PlatformIO..."
  "$PY" -m pip install --upgrade platformio
else
  echo "[2/7] PlatformIO 已就绪"
fi

if ! "$PY" -c "import esptool" >/dev/null 2>&1; then
  echo "[3/7] 安装 esptool..."
  "$PY" -m pip install --upgrade esptool
else
  echo "[3/7] esptool 已就绪"
fi

echo "[4/7] 编译前自检（路径与缓存）..."
"$PY" tools/prebuild_check.py

echo "[5/7] 生成内嵌控制页..."
"$PY" tools/make_index_header.py

echo "[6/7] 编译（首次约 10-30 分钟）..."
"$PY" -m platformio run -e moink

echo "[7/7] 打包刷机文件..."
"$PY" tools/package_bins.py r2.5.1

mkdir -p 编译完成
cp -f moink_r2.5.1_app.bin    编译完成/moink_R2.5.1_app.bin
cp -f moink_r2.5.1_merged.bin 编译完成/moink_R2.5.1_merged.bin
echo.
echo "编译成功！刷机文件在「编译完成」文件夹。"
