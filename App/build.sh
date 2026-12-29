#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Native macOS build script for ErhaiIsland.app (macOS 14.0+, arm64 / universal)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_DIR="${OUT_DIR:-${SCRIPT_DIR}/build}"
APP_BUNDLE="${OUT_DIR}/ErhaiIsland.app"
ARCH_FLAGS="${ARCH_FLAGS:--arch arm64}"

rm -rf "${APP_BUNDLE}"
mkdir -p "${APP_BUNDLE}/Contents/MacOS" "${APP_BUNDLE}/Contents/Resources"

clang ${ARCH_FLAGS} -mmacosx-version-min=14.0 \
  -fobjc-arc -fblocks -O2 -Wall -Wextra \
  "${SCRIPT_DIR}/ErhaiIsland.m" \
  -framework Cocoa \
  -framework AppKit \
  -framework Foundation \
  -framework QuartzCore \
  -framework CoreGraphics \
  -framework ApplicationServices \
  -framework Carbon \
  -framework CoreAudio \
  -framework AudioToolbox \
  -framework IOBluetooth \
  -lsqlite3 \
  -o "${APP_BUNDLE}/Contents/MacOS/ErhaiIsland"

cat > "${APP_BUNDLE}/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleDevelopmentRegion</key>
  <string>zh_CN</string>
  <key>CFBundleDisplayName</key>
  <string>ErhaiIsland</string>
  <key>CFBundleExecutable</key>
  <string>ErhaiIsland</string>
  <key>CFBundleIdentifier</key>
  <string>org.erhai.island</string>
  <key>CFBundleInfoDictionaryVersion</key>
  <string>6.0</string>
  <key>CFBundleName</key>
  <string>ErhaiIsland</string>
  <key>CFBundlePackageType</key>
  <string>APPL</string>
  <key>CFBundleShortVersionString</key>
  <string>1.0.0</string>
  <key>CFBundleVersion</key>
  <string>1</string>
  <key>LSMinimumSystemVersion</key>
  <string>14.0</string>
  <key>LSUIElement</key>
  <true/>
  <key>NSHighResolutionCapable</key>
  <true/>
  <key>NSBluetoothAlwaysUsageDescription</key>
  <string>ErhaiIsland 需要蓝牙权限以检测并自动无缝切换你的 AirPods 与 iPhone 连续互通。</string>
  <key>NSBluetoothPeripheralUsageDescription</key>
  <string>ErhaiIsland 需要蓝牙权限以连接你的 AirPods 与连续互通设备。</string>
</dict>
</plist>
PLIST

codesign --force --deep --sign - "${APP_BUNDLE}"
echo "Built ${APP_BUNDLE}"
