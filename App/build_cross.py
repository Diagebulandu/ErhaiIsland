#!/usr/bin/env python3
import plistlib
import shutil
import subprocess
import tarfile
from pathlib import Path

SRC_DIR = Path('/src')
OUT_DIR = Path('/out')
SDK = '/macos-sdk'
CC = '/usr/lib/ccache/clang'
LD = '/opt/apple-toolchain/bin/aarch64-apple-darwin-ld'
SIGNER = '/usr/local/bin/rcodesign'

APP_NAME = 'ErhaiIsland'
APP_BUNDLE = OUT_DIR / f'{APP_NAME}.app'
MACOS_DIR = APP_BUNDLE / 'Contents' / 'MacOS'
RES_DIR = APP_BUNDLE / 'Contents' / 'Resources'

shutil.rmtree(APP_BUNDLE, ignore_errors=True)
MACOS_DIR.mkdir(parents=True, exist_ok=True)
RES_DIR.mkdir(parents=True, exist_ok=True)

obj = OUT_DIR / f'{APP_NAME}.o'
exe = MACOS_DIR / APP_NAME

subprocess.run([
    CC, '-target', 'arm64-apple-macos14.0', '-isysroot', SDK,
    '-fobjc-arc', '-fblocks', '-O2', '-Wall', '-Wextra',
    '-c', str(SRC_DIR / 'ErhaiIsland.m'), '-o', str(obj)
], check=True)

frameworks = (
    'Cocoa', 'AppKit', 'Foundation', 'QuartzCore', 'CoreGraphics',
    'ApplicationServices', 'Carbon', 'CoreAudio', 'AudioToolbox', 'IOBluetooth'
)
subprocess.run([
    LD, '-arch', 'arm64', '-platform_version', 'macos', '14.0', '26.1',
    '-syslibroot', SDK, '-o', str(exe), str(obj),
    *(v for f in frameworks for v in ('-framework', f)),
    '-lsqlite3', '-lobjc', '-lSystem'
], check=True)
exe.chmod(0o755)

info = {
    'CFBundleDevelopmentRegion': 'zh_CN',
    'CFBundleDisplayName': 'ErhaiIsland',
    'CFBundleExecutable': APP_NAME,
    'CFBundleIdentifier': 'org.erhai.island',
    'CFBundleInfoDictionaryVersion': '6.0',
    'CFBundleName': APP_NAME,
    'CFBundlePackageType': 'APPL',
    'CFBundleShortVersionString': '3.0.0',
    'CFBundleVersion': '3',
    'LSMinimumSystemVersion': '14.0',
    'LSUIElement': True,
    'NSHighResolutionCapable': True,
    'NSBluetoothAlwaysUsageDescription': 'ErhaiIsland 需要蓝牙权限以检测并自动无缝切换你的 AirPods Pro 3 与 iPhone 17 Pro 连续互通。',
    'NSBluetoothPeripheralUsageDescription': 'ErhaiIsland 需要蓝牙权限以连接你的 AirPods Pro 3 与连续互通设备。',
}
(APP_BUNDLE / 'Contents' / 'Info.plist').write_bytes(plistlib.dumps(info))

subprocess.run([
    SIGNER, 'sign', '--config-file', '/dev/null',
    '--binary-identifier', 'org.erhai.island',
    str(APP_BUNDLE)
], check=True)

obj.unlink(missing_ok=True)

tar_path = OUT_DIR / 'ErhaiIsland.tar.gz'
with tarfile.open(tar_path, 'w:gz') as tar:
    tar.add(APP_BUNDLE, arcname=f'{APP_NAME}.app')

print('BUILT_OK:', tar_path, tar_path.stat().st_size, 'bytes')
