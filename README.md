<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# ErhaiIsland

面向 [onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos)（一加平板 2 Pro / `OPD2413`）与 macOS 14+ 的 120 Hz 菜单栏灵动岛与本地直连连续互通中枢——无需苹果出厂 SEP/BAA 硬件证明，也无需在 iPhone 上越狱或安装任何应用与快捷指令。

[English](README.en.md)

![macOS 14+](https://img.shields.io/badge/macOS-14%2B-blue)
![ARM64](https://img.shields.io/badge/Apple%20Silicon%20%2F%20SM8750-arm64-blue)
[![许可证](https://img.shields.io/badge/%E8%AE%B8%E5%8F%AF%E8%AF%81-BSD--2--Clause--Patent-green)](LICENSE)

## 为什么做这件事

在非 Apple 出厂硬件（如运行原生 ARM64 XNU 的一加平板 2 Pro）上，Apple 云端 `IDS` 设备注册要求出厂烧录的 SEP BAA 证书链（`VEN-PROD` 返回 `6001 ServerRegistrationUnsupported`），导致依赖云端身份表的原厂通用控制（Universal Control）、接力（Handoff）、短信验证码自动填充与 AirPods 自动切换无法通过 `identityservicesd` / `rapportd` 登记（参见上游 [#501](https://github.com/yzddmr6/onepluspad-2pro-macos/issues/501)）。

**ErhaiIsland** 换了一条完全符合公开蓝牙与系统规范的本地硬件直连路径：直接使用蓝牙核心规范 v5.3、Apple 公开配件协议（`HOGP`、`ANCS`、`AMS`）、AirPods H2 `AACP`（`L2CAP PSM 0x1001`）双设备多点连接与 macOS 14+ `CoreAudio` 进程级音频流事件，在一台未越狱、零额外配置的 iPhone 与一加平板 2 Pro 之间重建完整的连续互通体验。

## 能力一览

### 1. 原版内核即装即用（无需打任何内核补丁，支持 `onepluspad-2pro-macos` v1.0+ 与普通 Mac）

- **120 Hz 菜单栏灵动岛（`SystemAperture`）**：嵌入菜单栏中央的纯黑 `#000000` 胶囊（空闲 `120×22 pt` / 双翼实时活动 `214×24 pt` / 通知横幅 `388×58 pt` / 来电横幅 `416×64 pt` / 展开控制台 `492×268 pt`），内置光学镜头环与 120 Hz 临界阻尼弹簧动画，全矢量 SF Symbols 绘制，空闲单核 CPU 占用 `< 0.1%`。
- **AirPods H2 零配置双向无感音频流转 + 实时电量**：
  - 通过 `L2CAP PSM 0x1001` 开启 H2 多设备双连槽位（`0x4D`）并构建 OPACK 智能路由握手，实时读取左耳、右耳与充电盒精确电量。
  - 采用 `CoreAudio` 进程级真实输出流检测（`kAudioHardwarePropertyProcessObjectList` + `kAudioProcessPropertyIsRunningOutput`），规避骁龙 `Sm8750Audio` 内置扬声器在静默状态下仍常驻报告 `DeviceIsRunningSomewhere = 1` 的硬件特性，做到**真实媒体应用出声 `0 ms` 上升沿接管、静默零误抢**。
- **Safari iCloud 云标签零点击接力**：只读监听本机 `CloudTabs.db`，iPhone 新开网页自动浮现于灵动岛，一点即续看。
- **顶部近场文件中转架（Dropover）+ 原生隔空投送**：拖拽文件靠近屏幕顶部中央 `540×135 pt` 感应区自动张开蓝色投送舱，支持多文件暂存、一键拉起原生 AirDrop 或 iCloud 云匣。

### 2. 配合蓝牙协处理器（`erhai-bt-coproc` + WCN7860 第 15 号扩展广播集分流）解锁完整 iPhone 连续互通

当内核 `Sm8750Bluetooth` 启用第 15 号广播集（`Adv_Handle = 0x0f`）`kern_ctl` 分流通道并运行用户态 `erhai-bt-coproc` 时，平板在同一颗 WCN7860 芯片上与 `bluetoothd` 无锁共存，直接与未越狱 iPhone 建立 AES-CCM 加密配对：

- **120 Hz 屏幕边缘跨屏通用控制（类 Universal Control）**：
  - 鼠标推顶平板屏幕右 / 左 / 下边缘 `0.14 s`（或按全局热键 `⌃⌥I`）直接穿入 iPhone 屏幕（需开启 iOS「辅助触控」），支持 120 Hz 相对光标、滚轮滑动、全键盘输入、`⌘H` 返回主屏幕与 `⌘⇧V` 剪贴板跨屏键入；滑回边缘或按 `Esc` 即刻返回平板。
  - **原生屏幕镜像交互**：开启 macOS「系统设置 → 通用 → 隔空投送与隔空播放 → 隔空播放接收器（允许所有人）」并将 iPhone 镜像至平板后，按 `⌃⌥I` 即可直接在平板镜像画面中用键鼠操控 iPhone。
- **全应用实时通知上岛（`ANCS`）+ 短信验证码自动复制**：
  - iPhone 短信、微信、QQ、iMessage 等通知实时在灵动岛弹出横幅；自动识别中英文验证码并写入平板剪贴板，直接按 `⌘V` 粘贴。
  - **iPhone 来电接听 / 拒接**：手机来电时灵动岛展开脉冲呼吸灯来电卡片，点按即可接听或挂断，并自动将 AirPods 音源移交手机通话。
- **iPhone 媒体播放联动（`AMS`）**：实时同步 iPhone 当前播放曲目与状态；当 iPhone 开始播放音乐或视频时自动暂停平板媒体并将 AirPods 无感切回手机。

## 架构概览

```text
+-------------------------------------------------------------------------+
| ErhaiIsland.app (Objective-C / AppKit / CoreAudio / IOBluetooth)        |
|  - 120 Hz SystemAperture UI    - H2 AACP (L2CAP PSM 0x1001) Multipoint  |
|  - Screen-Edge HID Capture     - CloudTabs.db Watcher & Dropover Shelf  |
+------------------------------------+------------------------------------+
                                     | 127.0.0.1:19444 (JSON-Lines IPC)
                                     v
+-------------------------------------------------------------------------+
| erhai-bt-coproc (Pure C17 Userland BLE Co-Processor Daemon, root)       |
|  - P-256 ECDH & AES-CMAC SMP LESC / Legacy Bonding (OTA Peer_RPA)       |
|  - Dual-Role ATT: HOGP 0x1812 HID Server + ANCS / AMS GATT Client       |
+------------------------------------+------------------------------------+
                                     | org.erhai.driver.Sm8750Bluetooth.coproc
                                     v (root-only kern_ctl)
+-------------------------------------------------------------------------+
| Sm8750Bluetooth.kext (WCN7860 HCI Multiplexer)                          |
|  - Reserves Adv_Handle 0x0f (clamps bluetoothd 0x203b from 16 -> 15)    |
|  - Splits 2 LE ACL credits & serializes Num_HCI_Command_Packets == 1    |
+-------------------------------------------------------------------------+
```

## 安装与使用

### 仅安装 `ErhaiIsland.app`（适用于原版 `onepluspad-2pro-macos` 与任意 Mac）

1. 从 Releases 下载 `ErhaiIsland-1.0.0.zip`（或运行 `./App/build.sh` 本地编译），将 `ErhaiIsland.app` 放入 `/Applications` 或 `~/Applications`。
2. 首次启动 ad-hoc 签名应用时，若系统拦截，前往「系统设置 → 隐私与安全性」点击「仍要打开」；或在终端重签后启动：
   ```sh
   codesign --force --deep --sign - /Applications/ErhaiIsland.app
   open /Applications/ErhaiIsland.app
   ```
3. 点击菜单栏灵动岛图标，可勾选 **「登录时自动打开」**。
   - **跨屏控制权限**：在「系统设置 → 隐私与安全性 → 辅助功能」中勾选 `ErhaiIsland`。
   - **Safari 云标签接力权限**（可选）：在「系统设置 → 隐私与安全性 → 完全磁盘访问权限」中勾选 `ErhaiIsland`。

### 编译与自检

```sh
# 1. 编译 ErhaiIsland.app（原生 macOS Xcode Command Line Tools）
./App/build.sh

# 2. 运行蓝牙协处理器 10 项核心规范密码学与协议栈自检（支持 macOS 与 Linux ASan/UBSan）
./CoProcessor/build.sh host
```

## 许可证

原创代码采用 [BSD-2-Clause-Patent](LICENSE) 许可证发布，与 `onepluspad-2pro-macos` 及 `ErhaiStatus` 保持一致。
