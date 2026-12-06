<p align="center"><img src="Assets/logo.png" width="160" alt="Eric-AirportItlwm"></p>

<h1 align="center">Eric-AirportItlwm</h1>

<p align="center"><b>Intel 无线网卡的 macOS 原生驱动，从 802.11n 到 Wi-Fi 7</b><br>macOS 14 Sonoma 至 27 Golden Gate · WPA3 · 6 GHz · 802.11be · BE200 / BE201 以及 itlwm 支持的全部网卡</p>

<p align="center"><a href="https://github.com/Ersiter/Eric-AirportItlwm/releases/latest"><img src="https://img.shields.io/github/v/release/Ersiter/Eric-AirportItlwm?label=release"></a> <img src="https://img.shields.io/badge/macOS-14%20to%2027-blue"> <img src="https://img.shields.io/badge/arch-x86__64-lightgrey"> <img src="https://img.shields.io/badge/license-GPL--2.0-green"></p>

<p align="center"><a href="README.md">English</a></p>

如果觉得好用，欢迎在 [GitHub](https://github.com/Ersiter/Eric-AirportItlwm) 上点个 ⭐ Star，让更多用 Intel 网卡的人看到。

---

Eric-AirportItlwm 通过 macOS 原生 Wi-Fi 界面连接 Intel 无线网卡，在 itlwm 基础上提供 Wi-Fi 7、6 GHz、WPA3 个人级和企业级认证，以及实验性的隔空投送和即时热点支持。固件随 kext 内置。

<a id="works"></a>

## 功能

| 功能 | 网卡 | 状态 |
| --- | --- | --- |
| WPA2 个人级、WPA2 企业级（PEAP）、WPA2/WPA3 过渡网络 | 全部 | ✅ 可用 |
| WPA3-Enterprise 128-bit / Suite-B-192 | 全部 | 🧪 开发中 — 依网卡与固件密码套件能力开放，实机认证及 Apple PMK 下发待验证 |
| WPA3 个人级（SAE、H2E）、增强型开放网络（OWE） | 全部 | ✅ 可用 — BE200 实机 |
| 802.11ac（VHT）、160 MHz | AC 及以上 | ✅ 可用 |
| 802.11ax（HE） | AX、BE | ✅ 可用 |
| 6 GHz | AX210/AX211/AX411、BE | ✅ 可用 — BE200 实机 |
| 802.11be (EHT), 320 MHz | BE | ✅ 可用 — BE200 实机 |
| Multi-link (MLO / eMLSR) | BE | 🧪 开发中 — 已实现固件链路选择与 eMLSR，实机验证待完成 |
| 睡眠唤醒、固件出错自动恢复 | 全部 | ✅ 可用 |
| 隔空投送 / AWDL | iwn（PAN）、iwm、AX、BE | 🧪 开发中 — BE200/macOS 26.7 已观测到原生对端缓存与双向预配对，AirDrop 列表仍为空 |
| 即时热点（在 Wi-Fi 菜单里直接连 iPhone） | 全部 | 🧪 开发中 |

2882 Mbit/s · TX 2.55 Gbit/s · RX 1.84 Gbit/s

BE200 使用 TP-Link Archer BE550 Pro 和本项目[Fix31版本](https://github.com/Ersiter/Eric-AirportItlwm/releases/tag/FIX31-20261109)实测：macOS 26.7.3，6 GHz，320 MHz，双流。

<a id="cards"></a>

## 支持的网卡

| 代际 | 型号 | PCI 设备 ID（`8086:xxxx`） | 驱动层 / 固件 |
| --- | --- | --- | --- |
| Wi-Fi 7 | BE200, BE202, Killer BE1750 x/w | `272B` | iwx, MLD API 92 (86) |
| Wi-Fi 7 | BE201, Killer BE1750 i/s | `A840` `7740` `4D40` | iwx, MLD API 92 |
| Wi-Fi 6E | AX210, AX211, AX411 | `2725` `2726` `7A70` `7AF0` `51F0` `51F1` `54F0` `7F70` `2729` `7E40` | iwx, API 68 |
| Wi-Fi 6 | AX200, AX201, AX1650 | `2723` `2720` `02F0` `06F0` `34F0` `3DF0` `4DF0` `43F0` `A0F0` | iwx, API 68 |
| Wi-Fi 5 | 9260, 9461, 9462, 9560, 8265, 8260, 7265, 7260, 3168, 3165, 3160 | 见 [Info.plist](AirportItlwm/WCL/Info.plist) | iwm |
| Wi-Fi 4 | 6xxx, 5xxx, 4965, 2200, 2230, 1000, 1030, 100, 105, 130, 135 | 见 [Info.plist](AirportItlwm/WCL/Info.plist) | iwn |

所有网卡的固件都已内置。BE 系列按硬件版本选择固件，先试最高的已适配 API。Wi-Fi 7 的「SC」代（BE211/BE213，`6E70` `D240` `D340` `E340` `E440` `9327`）现已支持 SC FM/WH 与 SC2 WH 的识别及 c107 固件选择；随包没有 c102/c103/c106 回退资产，SC2 FM、c108/c109（LINK v9）与实机验证仍待后续。SC/SC2 没有公开 PNVM。AX221 不宣告 EHT；BE213/Killer 1735x 保留 EHT 但不宣告 UHB320；BE211/1775 保持两者。

<a id="install"></a>

## 安装

1. 在 [Releases](https://github.com/Ersiter/Eric-AirportItlwm/releases) 下载对应系统的包：macOS 26 用 `Tahoe-26.0-26.3` / `Tahoe-26.4-and-later`，macOS 15.2 及以上用 `Sequoia-15.2-15.3` / `Sequoia-15.4-and-later`，macOS 14 用 `Sonoma-14.0-14.3` / `Sonoma-14.4-and-later`，macOS 27 用 `GoldenGate-27`。日常用 **Release**；**Debug** 保留反馈问题所需的诊断日志。
2. 放进 `EFI/OC/Kexts/`，在 `Kernel → Add` 里添加，每次启动只加载一份 Intel 无线驱动。一份配置同时引导两个系统时，各版本各自限定：Tahoe 26.0–26.3.x (`25.0.0`–`25.3.99`), Tahoe 26.4–26.x (`25.4.0`–`25.99.99`)，Sequoia 15.2–15.3.x (`24.2.0`–`24.3.99`), Sequoia 15.4–15.x (`24.4.0`–`24.99.99`)，Sonoma 14.0–14.3（`23.0.0`–`23.3.99`）、Sonoma 14.4–14.x（`23.4.0`–`23.99.99`），Golden Gate `27.0.0`–`27.99.99`。
3. 不要与 OpenCore Legacy Patcher 的「Modern Wireless」根补丁或任何 IO80211 / Skywalk 替换混用：本驱动用的就是系统自带的无线栈。
4. 保留一份能启动的 EFI，先用 U 盘测试。

### 启动参数

| 参数 | 作用 |
| --- | --- |
| **`-itlawdl`** | 启用实验性 AWDL（包括 llw0）及对应网卡的固件路径，MLD 网卡同时启用常驻 GO。 |
| `itlwm_cc=XX` | 请求所在地的双字母国家码。在兼容的 IWX/IWM 固件上会使用 Intel OEM 测试模式 MCC 请求（受固件约 2 小时有效窗口与约 15 分钟冷却期限制，冷却期间会回落 `00` 且收不到信标；日常建议移除该参数，让 LAR 自动从周边 AP 学习国家码）。 |
| `itlwm_he=0` | 在 WCL 目标上关闭 HE/EHT，固件支持时默认开启。 |
| `-itlwpa2transition` | 可选地在符合条件的 WPA2/WPA3 过渡网络选择 WPA2 个人级，默认关闭，不适用于 6 GHz 与 MLO。 |
| `itlwm_log=1` | 开启详细驱动日志，Debug 构建已包含详细日志。 |

<a id="continuity"></a>

## 接续互通

### 即时热点

即时热点通过蓝牙发现与唤起、Wi-Fi 定向扫描和原生认证建立连接。BE200 在 macOS 26.7 上已有连接 iPhone 热点的实测记录，自动发现、重新连接及持续稳定性仍在验证。

### 隔空投送（AWDL）

`awdl0` 已经创建，由 macOS 自己的 AWDL 协议栈驱动。隔空投送要求网卡一边留在你的网络上，一边在 AWDL 信道上监听。除 AX411 外所有 Intel 网卡都是单射频（Wi-Fi 7 的 eMLSR 也是单射频），由固件在两者之间分时：

- **AX 系列**（非 MLD 固件）：常驻监听器，有自己的信道上下文，与 [ForbiddenItlwm](https://github.com/retropineaple/ForbiddenItlwm) 在 AX211 上实现双向隔空的做法相同。
- **BE 系列**（MLD 固件）使用常驻 P2P GO，管理帧、组播和对端数据使用独立队列。前台扫描释放 GO 上下文，跨信道后台扫描按需释放；AWDL 可用窗口为普通 Wi-Fi 保留主信道时间。未关联 Wi-Fi 时的工作状态及持续隔空传输仍待实机验证。
- **iwm 网卡**（7000、8000 和 9000 系列）在连上 Wi-Fi 后启动常驻监听器。新增型号仍待实机验证。
- **支持 PAN 和 P2P 的 iwn 网卡**（先验证 6205、6235）：连接信道 6 的 Wi-Fi，并加 `-itlawdl` 启动。同信道隔空投送待实机验证。

隔空投送需要蓝牙 LE 广播与扫描正常工作。[Eric-BlueToolFixup](https://github.com/Ersiter/Eric-BlueToolFixup/releases) 提供可选的 Intel BLE 补丁并独立发版。AWDL 路径使用 macOS 原生对端缓存与接口布局检查，设备发现、可用窗口调度和数据传输仍处于实验阶段。

<a id="report"></a>

## 反馈问题

用 Debug 包，复现前运行 `Collect-EricWirelessDiagnostics.command`。到 [GitHub Issue](https://github.com/Ersiter/Eric-AirportItlwm/issues) 写明网卡、对端设备和实测结果。含网络元数据的 ZIP 请私下发送。

<a id="build"></a>

## 编译

```sh
git clone https://github.com/acidanthera/MacKernelSDK.git MacKernelSDK
git -C MacKernelSDK checkout 3f750085caa17ec3a7880f11c11bf4f48cd6a164
python3 scripts/prepare_tahoe_sdk.py
xcodebuild -project itlwm.xcodeproj -scheme AirportItlwm-Tahoe   -configuration Release ARCHS=x86_64 CODE_SIGNING_ALLOWED=NO build
xcodebuild -project itlwm.xcodeproj -scheme AirportItlwm-Sequoia -configuration Release ARCHS=x86_64 CODE_SIGNING_ALLOWED=NO build
```

使用 Xcode 与固定版本的 MacKernelSDK 编译。Golden Gate 目标可嵌入只读 802.1X 兼容层，补足 macOS 27 缺少的用户态组件；固定输入和构建命令见 [GoldenGate.md](AirportItlwm/WCL/GoldenGate.md)。[BE200.md](docs/BE200.md) 说明固件选择、MLD 链路和 AWDL 共存机制；[WPA3-Enterprise.md](docs/WPA3-Enterprise.md) 说明认证模式、密码套件、PMK 下发及硬件限制。

<a id="lineage"></a>

## 源流与致谢

[zxystd](https://github.com/zxystd) / [OpenIntelWireless](https://github.com/OpenIntelWireless/itlwm) 的 **itlwm** → [laobamac/itlwm](https://github.com/laobamac/itlwm)（Tahoe/Sequoia 原生 Apple 无线接口）→ 本仓库：保留以上全部，并新增 Wi-Fi 7 传输层与 MLD 固件路径、WPA3 SAE/H2E 与 OWE、6 GHz、320 MHz 和多链路，按 Linux `iwlwifi`（`mld`、`mvm`）与 `mac80211` 逐条命令实现。

### 致谢

- [zxystd](https://github.com/zxystd) 与 [OpenIntelWireless](https://github.com/OpenIntelWireless)：itlwm、macOS 14 Sonoma 的 AirportItlwm，以及 iwn/iwm/iwx HAL
- [laobamac](https://github.com/laobamac/itlwm)：Tahoe 与 Sequoia 的原生 IO80211 / Skywalk / WCL 接口，以及审阅与指导
- [OpenBSD](https://github.com/openbsd/src)、Stefan Sperling 与贡献者：net80211（含源自 FreeBSD 的部分）、iwn、iwm、iwx 与 SAE 实现
- [BearSSL](https://bearssl.org/)，Thomas Pornin：SAE 所用的 P-256 运算
- [Linux iwlwifi 与 mac80211](https://github.com/torvalds/linux/tree/master/drivers/net/wireless/intel/iwlwifi)：每条固件命令的行为参照
- [hostap / wpa_supplicant](https://w1.fi/)：SAE、RSNXE 与握手行为参照
- [retropineaple/ForbiddenItlwm](https://github.com/retropineaple/ForbiddenItlwm)：Intel 网卡上的 AWDL；AX 监听器与 AWDL 接口表检查参照它
- [crazyhulk](https://github.com/crazyhulk)：AWDL 接口的前期工作和 BlueToolFixup 的 BLE 补丁
- [SimpleBCM](https://github.com/laobamac/SimpleBCM/tree/fcec84c2afb00d28ff85d33e241afd826dfb5ae0) 贡献者与 Apple：Golden Gate 802.1X 组件输入、[Apple EAP8021X](https://github.com/apple-oss-distributions/eap8021x/tree/89340102f408cbac3d6703fb56e0c5ee8755b01f) 源码，以及 Tahoe 26.7.3 附带的 Apple 签名 awdl_d2d.bundle。
- [seemoo-lab/owl](https://github.com/seemoo-lab/owl)：开源 AWDL 实现，用作协议参照
- [Acidanthera](https://github.com/acidanthera)：MacKernelSDK、Lilu、BrcmPatchRAM / BlueToolFixup
- Mieze：macOS 接收路径方面的指导
- itlwm 原有致谢的项目：[Black80211-Catalina](https://github.com/AppleIntelWiFi/Black80211-Catalina)、[black80211](https://github.com/rpeshkov/black80211)、[Voodoo80211](https://github.com/mercurysquad/Voodoo80211)、usr-sse2 等
- Intel：固件，按 [Intel 固件许可](iwlwifi-firmware-license)分发
- 所有提供路由器、硬件和日志的测试者

<a id="license"></a>

## 许可

GPL-2.0，沿袭 itlwm。Intel 固件按其自身许可分发，见 [Intel 固件许可](iwlwifi-firmware-license)。全文：[LICENSE](LICENSE)。
