<p align="center"><img src="Assets/logo.png" width="160" alt="Eric-AirportItlwm"></p>

<h1 align="center">Eric-AirportItlwm</h1>

<p align="center"><b>Intel 无线网卡的 macOS 原生驱动，从 802.11n 到 Wi-Fi 7</b><br>macOS 14 Sonoma 至 27 Golden Gate · WPA3 · 6 GHz · 802.11be · BE200 / BE201</p>

<p align="center"><a href="https://github.com/Ersiter/Eric-AirportItlwm/releases/latest"><img src="https://img.shields.io/github/v/release/Ersiter/Eric-AirportItlwm?label=release"></a> <img src="https://img.shields.io/badge/macOS-14--27-blue"> <img src="https://img.shields.io/badge/arch-x86__64-lightgrey"> <img src="https://img.shields.io/badge/license-GPL--2.0-green"></p>

<p align="center"><a href="README.md">English</a></p>

如果觉得好用，欢迎在 [GitHub](https://github.com/Ersiter/Eric-AirportItlwm) 上点个 ⭐ Star，让更多用 Intel 网卡的人看到。

---

Eric-AirportItlwm 让 Intel 无线网卡使用 macOS 原生 Wi-Fi 菜单，固件随 kext 内置。Wi-Fi 7、6 GHz 和即时热点的支持取决于网卡型号。隔空投送、互联网共享和 WPA3 企业级认证仍处于实验阶段。

<a id="works"></a>

## 功能

| 功能 | 网卡 | 状态 |
| --- | --- | --- |
| WPA2 个人级、WPA2 企业级（PEAP）、WPA2/WPA3 过渡网络 | 全部 | ✅ 可用 |
| WPA3 SAE / H2E · OWE | 部分型号 | ✅ 可用 |
| WPA3-Enterprise · Suite-B-192 | 部分型号 | 🧪 仍处于实验阶段 |
| 802.11ac / VHT | AC 及以上 | ✅ 可用 |
| 802.11ax / HE | AX、BE | ✅ 可用 |
| 6 GHz | AX210/AX211/AX411、BE | ✅ 可用 |
| 802.11be / EHT · 320 MHz | BE | ✅ 可用 |
| MLO / eMLSR | BE | ✅ 可用 |
| 睡眠唤醒、固件出错自动恢复 | 全部 | ✅ 可用 |
| 隔空投送 / AWDL | iwn（PAN）、iwm（P2P + DQA）、AX、BE | 🧪 仍处于实验阶段 |
| 即时热点 | 部分型号 | ✅ 可用 |
| 互联网共享 | iwm (DQA) / iwx | 🧪 仍处于实验阶段 · macOS 26 / 27 |
| Apple Watch 解锁 | 部分型号 | ✅ 已实现 · `-itlrangingrssi` |
| [无线显示（Miracast）](https://github.com/Ersiter/Eric-WiFiDisplay/blob/main/docs/Wi-Fi-Display.md) | iwn (PAN) / iwm (DQA) / iwx (AX, BE) | 🚧 正在开发 · 需单独安装应用 |

2882 Mbit/s · TX 2.55 Gbit/s · RX 1.84 Gbit/s

BE200 使用 TP-Link Archer BE550 Pro 和本项目[Fix31版本](https://github.com/Ersiter/Eric-AirportItlwm/releases/tag/FIX31-20261109)实测：macOS 26.7.3，6 GHz，320 MHz，双流。

<a id="cards"></a>

## 支持的网卡

| 代际 | 型号 | PCI 设备 ID（`8086:xxxx`） | 驱动层 / 固件 |
| --- | --- | --- | --- |
| Wi-Fi 7 | BE200, BE202, Killer BE1750 x/w | `272B` | iwx GL · c110 |
| Wi-Fi 7 | BE201, Killer BE1750 i/s | `A840` `7740` `4D40` | iwx BZ · FM c107 · GF / HR 100 · WH c110 |
| Wi-Fi 7 | BE211, BE213 | `6E70` `D240` `D340` `E340` `E440` `9327` | iwx SC · FM / WH c110 · GF 100 · SC2 WH c110 |
| Wi-Fi 6E | AX210, Killer AX1675x/w | `2725` | iwx Ty · API 89 |
| Wi-Fi 6E | AX211, AX411 | `7A70` `7AF0` `51F0` `51F1` `54F0` `7F70` | iwx SO · GF / GF4 / HR 89 · JF 77 |
| Wi-Fi 6 / 6E | AX201 (HR2), AX211 (GF), AX411 (GF4) | `2729` `7E40` | iwx MA-B0 · API 89 (β) |
| Wi-Fi 6 | AX200, AX201, AX1650 | `2723` `02F0` `06F0` `34F0` `3DF0` `4DF0` `43F0` `A0F0` | iwx, API 77 |
| Wi-Fi 5 | 9260, 9461, 9462, 9560, 8265, 8260, 7265, 7260, 3168, 3165, 3160 | 见 [Info.plist](AirportItlwm/WCL/Info.plist) | iwm |
| Wi-Fi 4 | 6xxx, 5xxx, 4965, 2200, 2230, 1000, 1030, 100, 105, 130, 135 | 见 [Info.plist](AirportItlwm/WCL/Info.plist) | iwn |

按 [PCI ID](AirportItlwm/WCL/Info.plist) 核对型号。BE201 和 SC / SC2 仍处于实验阶段。固件还要按射频型号选择。QnJ（2720）和 SnJ（2726）有 PCI 匹配项，但此版本未包含对应固件。[Intel Wi-Fi 7 技术笔记 · 固件、MLO 与 AWDL](docs/Intel-Wi-Fi-7.md)

<a id="install"></a>

## 安装

使用 Miracast 投屏，请[下载 Eric Wi-Fi Display（DMG）](https://ersiter.github.io/Eric-WiFiDisplay/download/) 并单独安装。[投屏指南（英文）](https://github.com/Ersiter/Eric-WiFiDisplay/blob/main/docs/Wi-Fi-Display.md)

### 推荐使用脚本安装

解压驱动包，双击其中的 `EricWirelessTool.command`，也可[单独下载脚本](https://ersiter.github.io/Eric-AirportItlwm/wireless-tool/)后运行。脚本需要 Python 3，由 Xcode 或命令行工具提供。[图文指南](docs/Eric-Wireless-Tool.md)

依次选择 **3) Install / update** → **1) Smart install / repair to EFI**。核对目标 EFI 和改动清单，输入 `y` 确认，完成后重启。

### 手动安装

1. 在 [Releases](https://github.com/Ersiter/Eric-AirportItlwm/releases) 按系统小版本选包。14.4、15.4、26.4 前后分包，Sequoia 从 15.2 起支持。
2. 将 `AirportItlwm.kext` 放入 `EFI/OC/Kexts`，在 `Kernel → Add` 启用。只加载一个 Wi-Fi 驱动，保留系统原生 IO80211 和 Skywalk。
3. 不要与 OpenCore Legacy Patcher 的「Modern Wireless」根补丁或任何 IO80211 / Skywalk 替换混用：本驱动用的就是系统自带的无线栈。
4. 保留可启动的 EFI。日用选 Release，反馈问题选 Debug。

### 启动参数

| 参数 | 作用 |
| --- | --- |
| **`-itlawdl`** | 启用实验性隔空投送和 LLW 接口。 |
| `-itlawdlcoex` | 配合 `-itlawdl` 使用。确认隔空投送进入传输阶段后，驱动暂缓普通 Wi-Fi 数据发送和后台扫描。长时间传输可能导致 Wi-Fi 断开。 |
| `-itlrangingrssi` | 实验性 Apple Watch 解锁：用 AWDL RSSI 模拟 FTM 测距（默认关闭，需配合 `-itlawdl` 与蓝牙，默认阈值 `-60 dBm`）。 |

<details>
<summary>测试与排查参数</summary>

| 参数 | 作用 |
| --- | --- |
| `itlwm_cc=XX` | 临时请求所设[国家码](https://www.iban.com/country-codes)，日用留空自动识别。<br><sub>部分 Intel 固件在测试模式下约 2 小时后可能断连，随后约 15 分钟内可能搜不到网络。时长仅供参考。 [时长与出处](docs/Intel-Wi-Fi-7.md#country-codes)</sub> |
| `itlwm_log=1` | 从开机起记录详细日志。Debug 默认开启，支持联动的 Release 在 EricWirelessTool 采集 Wi-Fi 日志期间自动开启。 |
| `itlwm_he=0` | 在 WCL 系统上关闭 HE 和 EHT。 |
| `-itlwpa2transition` | 在兼容的过渡网络上优先选择 WPA2。 |
| `itlrangingrssi=-60` | 启用 RSSI 模拟测距并指定阈值（`-90` 至 `-30` dBm），设为 `0` 关闭。 |
| `-itlawdlibssfirst` | AWDL 的两种角色均可用时，默认优先虚拟 BSS_STA。加此参数恢复 IBSS 优先，仍受信道许可限制。 |
| `-itlawdlindoor` | 声明仅在室内使用 AWDL 信道 44。独立建链仍需 AP 信标，外出前请移除此参数。 |
| `-noitlwfd` | 关闭无线显示发送端通告和按键配对。 |

</details>

<a id="continuity"></a>

## 接续互通

✅ 可用

### 即时热点

Mac 通过蓝牙发现并唤醒 iPhone，再通过 Wi-Fi 定向扫描和认证连接热点。

### 隔空投送（AWDL）

开启 Wi-Fi 和蓝牙，添加 `-itlawdl` 后重启。确认蓝牙 LE 广播与扫描正常，Intel 蓝牙可搭配 [Eric-BlueToolFixup](https://github.com/Ersiter/Eric-BlueToolFixup/releases)。

- **iwn** · 支持 PAN 和 P2P 的 6205、6235 等型号使用同信道模式，需先接入信道 6 的 Wi-Fi。
- **iwm** · 7000、8000、9000 系列需要 P2P 和 DQA 支持，可共享获准的 Wi-Fi 信道。部分 9000 型号还支持独立监听或短时访问其他信道。
- **AX** · 非 MLD 固件沿用 [ForbiddenItlwm](https://github.com/retropineaple/ForbiddenItlwm) 的独立监听思路。具备空闲 PHY 时可在 6 上发现，同时保留 5 GHz 数据链路。
- **使用 MLD 固件的 AX 和 BE** · 在信道 44 或 149 上，条件允许时优先使用虚拟站点（BSS_STA）。若建立失败，可在许可范围内改用 IBSS。若信道不允许 IBSS，则需另行满足并发 GO 的授权条件。
- **IWX 信道** · AX 和 BE 可在 6、44、149 上发现对端，信道 6 仅用于发现和管理。传输数据需要双方在同一时段使用获准的 5 GHz 信道，例如 36。 已登记实时会话的 AX 还可共享主网的物理层上下文。请在实际网卡上分方向测试。
- 部分 CN 配置允许网卡在 149 上连接路由器，但限制在该信道发起 AWDL 连接。附近接入点的信标可辅助 AWDL 选择监听角色，不会授予互联网共享的开热点权限。

### iPhone 镜像 · 🧪 仍处于实验阶段

启用 `-itlawdl` 并打开蓝牙。黑苹果使用 [Mirra](https://github.com/eiyuumiru/Mirra) 时，需另备一台已越狱的 iPhone 作桥接，被镜像的 iPhone 无需越狱。[可选的 AWDL 工具](tools/eric-awdl-rtgd)在镜像连接后请求实时传输。

### 互联网共享

在 macOS 26 或 27 上，可将 USB 或以太网连接通过 Wi-Fi 共享给其他设备。需要支持 DQA 的 iwm 网卡或 iwx 网卡。Mac 可能在开始广播前就已创建 `ap1`。请用另一台设备搜索你设置的热点名称，连接后确认能否上网。[检查热点广播和 5 GHz 信道](docs/Intel-Wi-Fi-7.md#internet-sharing)。

<a id="report"></a>

## 反馈问题

双击驱动包解压目录中的 `EricWirelessTool.command`，或[单独下载脚本](https://ersiter.github.io/Eric-AirportItlwm/wireless-tool/)后运行。选择 **1) Grab bug logs**，回车开始，若提示验证则输入管理员密码。看到 **Recording now.** 后复现问题，在空行按回车结束。[图文指南](docs/Eric-Wireless-Tool.md#record-a-problem)

在 [GitHub Issues](https://github.com/Ersiter/Eric-AirportItlwm/issues) 写明 macOS 版本、网卡型号、现象和复现步骤。若手机端有报错，请附上提示内容。直接上传脚本同目录下生成的 ZIP，如有分卷请全部附上。

<a id="build"></a>

## 编译

```sh
git clone https://github.com/acidanthera/MacKernelSDK.git MacKernelSDK
git -C MacKernelSDK checkout 3f750085caa17ec3a7880f11c11bf4f48cd6a164
python3 scripts/prepare_tahoe_sdk.py
scripts/build.sh
```

在仓库根目录构建 Tahoe Debug。另见 [Golden Gate](AirportItlwm/WCL/GoldenGate.md) 和 [企业认证](docs/WPA3-Enterprise.md)。

[平台 ABI、网卡能力与状态归属](docs/Maintenance.md)

[IWN 至 Wi-Fi 7 固件接口参考（英文）](docs/firmware/README.md) · [检索命令、通知和能力位](https://ersiter.github.io/Eric-AirportItlwm/firmware/)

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
- [zheznanohana/nekodrop](https://github.com/zheznanohana/nekodrop) 为 Intel 网卡上的 AWDL 信道调度及 AWDL 与普通 Wi-Fi 的并发运行提供了参考
- 感谢 [yuanshuai2017](https://github.com/yuanshuai2017) 在 BE200 上实现 AWDL 虚拟站点、对端调度及 HE 异常时自动切换至 VHT
- [crazyhulk](https://github.com/crazyhulk)：AWDL 接口的前期工作和 BlueToolFixup 的 BLE 补丁
- [SimpleBCM](https://github.com/laobamac/SimpleBCM/tree/fcec84c2afb00d28ff85d33e241afd826dfb5ae0) 贡献者与 Apple：Golden Gate 802.1X 组件输入、[Apple EAP8021X](https://github.com/apple-oss-distributions/eap8021x/tree/89340102f408cbac3d6703fb56e0c5ee8755b01f) 源码，以及 Tahoe 26.7.3 附带的 Apple 签名 awdl_d2d.bundle。
- [seemoo-lab/owl](https://github.com/seemoo-lab/owl)：开源 AWDL 实现，用作协议参照
- [watchthelight-labs/WTLWireless](https://github.com/watchthelight-labs/WTLWireless)：Apple Watch 解锁所用的 RSSI 模拟 FTM 测距设计参考
- [Acidanthera](https://github.com/acidanthera)：MacKernelSDK、Lilu、BrcmPatchRAM / BlueToolFixup
- Mieze：macOS 接收路径方面的指导
- itlwm 原有致谢的项目：[Black80211-Catalina](https://github.com/AppleIntelWiFi/Black80211-Catalina)、[black80211](https://github.com/rpeshkov/black80211)、[Voodoo80211](https://github.com/mercurysquad/Voodoo80211)、usr-sse2 等
- Intel：固件，按 [Intel 固件许可](iwlwifi-firmware-license)分发
- 所有提供路由器、硬件和日志的测试者

<a id="license"></a>

## 许可

GPL-2.0，沿袭 itlwm。Intel 固件按其自身许可分发，见 [Intel 固件许可](iwlwifi-firmware-license)。全文：[LICENSE](LICENSE)。
