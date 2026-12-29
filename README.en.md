<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# ErhaiIsland

A 120 Hz menu-bar Dynamic Island (`SystemAperture`) and local hardware Continuity hub for [onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos) (OnePlus Pad 2 Pro / `OPD2413`) and macOS 14+ — requiring zero Apple SEP/BAA factory attestation and zero jailbreak, companion app, or Shortcuts setup on the paired iPhone.

[中文](README.md)

![macOS 14+](https://img.shields.io/badge/macOS-14%2B-blue)
![ARM64](https://img.shields.io/badge/Apple%20Silicon%20%2F%20SM8750-arm64-blue)
[![License](https://img.shields.io/badge/License-BSD--2--Clause--Patent-green)](LICENSE)

## Motivation

On non-Apple ARM64 hardware running native XNU/macOS, Apple's cloud `IDS` device registration rejects un-attested platforms lacking factory-provisioned SEP BAA keys (`VEN-PROD` `6001 ServerRegistrationUnsupported`), blocking stock Universal Control, Handoff, SMS AutoFill, and iCloud AirPods Smart Routing (see upstream [#501](https://github.com/yzddmr6/onepluspad-2pro-macos/issues/501)).

**ErhaiIsland** delivers these workflows end-to-end over standard local protocols — Bluetooth Core Specification v5.3, Apple's public accessory protocols (`HOGP`, `ANCS`, `AMS`), AirPods H2 `AACP` (`L2CAP PSM 0x1001`) dual-device multipoint, and macOS 14+ per-process `CoreAudio` stream events.

## Features

### 1. Out of the Box on Stock Kernels (`onepluspad-2pro-macos` v1.0+ and Any Mac)

- **120 Hz Menu-Bar Dynamic Island (`SystemAperture`)**: Pure `#000000` pill centered in the menu bar (`120×22 pt` idle, `214×24 pt` split-wing live activity, `388×58 pt` notification banner, `416×64 pt` incoming call card, `492×268 pt` expanded control platter) with critically-damped 120 Hz spring physics, pure vector SF Symbols, zero disk logging by default, and `< 0.1%` single-core idle CPU usage.
- **Zero-Config AirPods H2 Bidirectional Audio Switching & Live Battery**:
  - Unlocks H2 dual-device multipoint (`0x4D`) and OPACK Smart Routing over `L2CAP PSM 0x1001`, displaying live Left, Right, and Case battery percentages.
  - Uses per-process `CoreAudio` output detection (`kAudioHardwarePropertyProcessObjectList` + `kAudioProcessPropertyIsRunningOutput`) to bypass `Sm8750Audio`'s always-on `DeviceIsRunningSomewhere = 1` hardware state on idle internal speakers — delivering instant `0 ms` rising-edge takeover with zero idle false triggers.
- **Zero-Click Safari iCloud Tabs Handoff**: Read-only watcher on `CloudTabs.db` surfacing live iPhone Safari tabs directly in the Dynamic Island.
- **Proximity File Dropover Shelf + Native AirDrop**: Dragging files near the top-center `540×135 pt` zone opens the Dropover shelf for multi-file stashing, 1-click AirDrop, or iCloud Drive sharing.

### 2. Full Hardware iPhone Continuity (with `erhai-bt-coproc` + WCN7860 Adv Set #15 Multiplexer)

Paired with the root-only `Sm8750Bluetooth` `Adv_Handle = 0x0f` `kern_ctl` multiplexer, `erhai-bt-coproc` runs alongside `bluetoothd` on the same WCN7860 controller and bonds directly with an unjailbroken iPhone over AES-CCM encrypted BLE:

- **120 Hz Screen-Edge Universal Control**: Push the tablet cursor across the Right / Left / Bottom edge for `0.14 s` (or press `⌃⌥I`) to warp mouse, scroll wheel, and keyboard input into the iPhone at 120 Hz over BLE `HOGP` (with iOS AssistiveTouch enabled), including `⌘H` Home and `⌘⇧V` clipboard typing. Combine with macOS's built-in **AirPlay Receiver** ("Allow AirPlay for: Everyone") for full interactive iPhone Screen Mirroring on the tablet desktop.
- **Live All-App Notifications (`ANCS`), Call Control & Smart Auto-OTP**: SMS, WeChat, QQ, iMessage, and incoming calls appear directly in the Dynamic Island; verification codes are automatically extracted to the macOS clipboard for instant `⌘V` pasting.
- **iPhone Media Sync (`AMS`)**: Tracks iPhone playback state in real time, automatically pausing tablet media and yielding AirPods back to the iPhone when iPhone playback begins.

## Building & Self-Tests

```sh
# 1. Build ErhaiIsland.app natively on macOS 14+
./App/build.sh

# 2. Run the 10-suite Bluetooth Core Spec Appendix D & protocol self-tests (Linux ASan/UBSan or macOS)
./CoProcessor/build.sh host
```

## License

Original code released under the [BSD-2-Clause-Patent](LICENSE) license, matching `onepluspad-2pro-macos` and `ErhaiStatus`.
