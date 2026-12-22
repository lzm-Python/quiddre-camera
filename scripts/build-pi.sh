#!/usr/bin/env bash
# Quiddre Camera OS - 树莓派一键构建
set -euo pipefail

cd "$(dirname "$0")/.."

echo "[1/3] 检查系统依赖"
sudo apt update
sudo apt install -y build-essential cmake pkg-config git \
    libcamera-dev libjpeg-dev libfreetype-dev libdrm-dev fonts-noto-cjk

echo "[2/3] Configure"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release

echo "[3/3] Build"
cmake --build build -j"$(nproc)"

echo
echo "产物：$(pwd)/build/qcamera"
echo "试跑：./build/qcamera --config ./config/qcamera.conf"
