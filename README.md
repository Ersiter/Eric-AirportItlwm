<p align="center"><img src="Assets/logo.png" width="160" alt="Eric-AirportItlwm"></p>

<h1 align="center">Eric-AirportItlwm</h1>

<p align="center"><b>Native macOS Wi-Fi for Intel cards, from 802.11n to Wi-Fi 7</b><br>macOS 14 Sonoma to 27 Golden Gate · WPA3 · 6 GHz · 802.11be · BE200 / BE201 and every card itlwm supports</p>

<p align="center"><a href="https://github.com/Ersiter/Eric-AirportItlwm/releases/latest"><img src="https://img.shields.io/github/v/release/Ersiter/Eric-AirportItlwm?label=release"></a> <img src="https://img.shields.io/badge/macOS-14%20to%2027-blue"> <img src="https://img.shields.io/badge/arch-x86__64-lightgrey"> <img src="https://img.shields.io/badge/license-GPL--2.0-green"></p>

<p align="center"><a href="README.zh-CN.md">简体中文</a></p>

If it works for you, a ⭐ on [GitHub](https://github.com/Ersiter/Eric-AirportItlwm) helps other Intel users find it.

---

Eric-AirportItlwm connects Intel Wi-Fi cards through the native macOS Wi-Fi interface. It extends itlwm with Wi-Fi 7, 6 GHz, WPA3-Personal and WPA3-Enterprise, and experimental AirDrop and Instant Hotspot support. Firmware is included in the kext.

<a id="works"></a>

## What works

| Feature | Cards | Status |
| --- | --- | --- |
| WPA2-Personal, WPA2-Enterprise (PEAP), WPA2/WPA3 transition networks | all | ✅ Works |
| WPA3-Enterprise 128-bit / Suite-B-192 | all | 🧪 In development — requires adapter/firmware cipher support; hardware authentication and Apple PMK delivery pending |
| WPA3-Personal (SAE, H2E), Enhanced Open (OWE) | all | ✅ Works — on BE200 |
| 802.11ac (VHT), 160 MHz | AC and newer | ✅ Works |
| 802.11ax (HE) | AX and BE | ✅ Works |
| 6 GHz | AX210/AX211/AX411, BE | ✅ Works — on BE200 |
| 802.11be (EHT), 320 MHz | BE | ✅ Works — BE200 hardware result |
| Multi-link (MLO / eMLSR) | BE | 🧪 In development — firmware link selection and eMLSR implemented; hardware validation pending |
| Sleep and wake, recovery from firmware errors | all | ✅ Works |
| AirDrop / AWDL | iwn (PAN), iwm, AX, BE | 🧪 In development — native peer cache and bidirectional pre-pairing observed on BE200/macOS 26.7; AirDrop lists remain empty |
| Instant Hotspot (iPhone in the Wi-Fi menu) | all | 🧪 In development |

2882 Mbit/s · TX 2.55 Gbit/s · RX 1.84 Gbit/s

Measured on a BE200 with a TP-Link Archer BE550 Pro and this project’s [Fix31 build](https://github.com/Ersiter/Eric-AirportItlwm/releases/tag/FIX31-20261109): macOS 26.7.3, 6 GHz, 320 MHz, two streams.

<a id="cards"></a>

## Supported cards

| Generation | Cards | PCI device IDs (`8086:xxxx`) | HAL / firmware |
| --- | --- | --- | --- |
| Wi-Fi 7 | BE200, BE202, Killer BE1750 x/w | `272B` | iwx, MLD API 92 (86) |
| Wi-Fi 7 | BE201, Killer BE1750 i/s | `A840` `7740` `4D40` | iwx, MLD API 92 |
| Wi-Fi 6E | AX210, AX211, AX411 | `2725` `2726` `7A70` `7AF0` `51F0` `51F1` `54F0` `7F70` `2729` `7E40` | iwx, API 68 |
| Wi-Fi 6 | AX200, AX201, AX1650 | `2723` `2720` `02F0` `06F0` `34F0` `3DF0` `4DF0` `43F0` `A0F0` | iwx, API 68 |
| Wi-Fi 5 | 9260, 9461, 9462, 9560, 8265, 8260, 7265, 7260, 3168, 3165, 3160 | see [Info.plist](AirportItlwm/WCL/Info.plist) | iwm |
| Wi-Fi 4 | 6xxx, 5xxx, 4965, 2200, 2230, 1000, 1030, 100, 105, 130, 135 | see [Info.plist](AirportItlwm/WCL/Info.plist) | iwn |

The firmware for every card is built into the kext. For the BE family the hardware revision picks the firmware and the highest adapted API is tried first. Wi-Fi 7 "SC" (BE211/BE213, `6E70` `D240` `D340` `E340` `E440` `9327`) now identifies SC FM/WH and SC2 WH and selects their c107 firmware; the package ships no c102/c103/c106 fallback assets, SC2 FM, c108/c109 (LINK v9) and on-hardware validation remain future work. SC and SC2 publish no PNVM. AX221 declares no EHT; BE213/Killer 1735x keeps EHT but no UHB320; BE211/1775 keep both.

<a id="install"></a>

## Install

1. Download the package for your macOS from [Releases](https://github.com/Ersiter/Eric-AirportItlwm/releases): `Tahoe-26.0-26.3` / `Tahoe-26.4-and-later` for macOS 26, `Sequoia-15.2-15.3` / `Sequoia-15.4-and-later` for macOS 15.2 or later, `Sonoma-14.0-14.3` / `Sonoma-14.4-and-later` for macOS 14, `GoldenGate-27` for macOS 27. **Release** for daily use; **Debug** keeps the diagnostic logs a report needs.
2. Put the kext in `EFI/OC/Kexts/` and add it to `Kernel → Add`. Enable only one Intel Wi-Fi kext per boot. If one config boots both systems, limit each kext to its system: Tahoe 26.0–26.3.x (`25.0.0`–`25.3.99`), Tahoe 26.4–26.x (`25.4.0`–`25.99.99`), Sequoia 15.2–15.3.x (`24.2.0`–`24.3.99`), Sequoia 15.4–15.x (`24.4.0`–`24.99.99`), Sonoma 14.0–14.3 (`23.0.0`–`23.3.99`), Sonoma 14.4–14.x (`23.4.0`–`23.99.99`), Golden Gate `27.0.0`–`27.99.99`.
3. Do not combine it with OpenCore Legacy Patcher's "Modern Wireless" root patches or any IO80211 / Skywalk replacement: this driver uses the system's own Wi-Fi stack.
4. Keep a bootable copy of your EFI and test from a USB stick first.

### Boot arguments

| Argument | Effect |
| --- | --- |
| **`-itlawdl`** | Enable experimental AWDL, including llw0, and the firmware path selected for the adapter. On MLD cards this includes the standing GO. |
| `itlwm_cc=XX` | Request the local two-letter country code. On compatible IWX/IWM firmware this uses Intel's OEM test-mode MCC request (firmware-enforced ~2-hour active window followed by a ~15-minute cooldown; omit for daily use and let LAR learn the country from nearby APs). |
| `itlwm_he=0` | Disable HE/EHT on WCL targets. Enabled by default when firmware supports it. |
| `-itlwpa2transition` | Opt in to WPA2-Personal selection on eligible WPA2/WPA3 transition networks. Off by default; excludes 6 GHz and MLO. |
| `itlwm_log=1` | Enable verbose driver logging. Debug builds already include verbose logs. |

<a id="continuity"></a>

## Continuity

### Instant Hotspot

Instant Hotspot uses Bluetooth discovery and activation, directed Wi-Fi scanning and native authentication. A BE200 on macOS 26.7 has connected to an iPhone hotspot. Automatic discovery, reconnection and sustained reliability remain under validation.

### AirDrop (AWDL)

`awdl0` is created and macOS's own AWDL stack drives it. AirDrop needs the card to listen on AWDL's channel while staying on your network. Every Intel card except the AX411 has a single radio (Wi-Fi 7 eMLSR is single radio too), so the firmware time-shares the two:

- **AX cards** (pre-MLD firmware): a standing listener with its own channel context, the construction [ForbiddenItlwm](https://github.com/retropineaple/ForbiddenItlwm) runs on the AX211 with AirDrop working both ways.
- **BE cards** (MLD firmware) use a standing P2P GO with separate management, multicast and peer queues. Foreground scans release the GO context; off-channel background scans release it when required. Availability windows reserve home-channel time for infrastructure traffic. Operation without a Wi-Fi association and sustained AirDrop transfers await hardware validation.
- **iwm cards** (7000, 8000 and 9000 series): the standing listener starts after joining Wi-Fi. The expanded hardware coverage is experimental and awaits hardware results.
- **iwn cards with PAN and P2P** (6205 and 6235 first): join Wi-Fi on channel 6 and enable `-itlawdl`. The same-channel AirDrop path awaits hardware verification.

AirDrop requires working Bluetooth LE advertising and scanning. [Eric-BlueToolFixup](https://github.com/Ersiter/Eric-BlueToolFixup/releases) provides optional Intel BLE patches and is released separately. The AWDL path uses the native macOS peer cache and interface layout checks. Discovery, window scheduling and data transport are experimental.

<a id="report"></a>

## Reporting a problem

Use the Debug package. Run `Collect-EricWirelessDiagnostics.command` before reproducing. Open a [GitHub issue](https://github.com/Ersiter/Eric-AirportItlwm/issues) with your adapter, other device and the result. Send the ZIP privately if it contains network metadata.

<a id="build"></a>

## Build

```sh
git clone https://github.com/acidanthera/MacKernelSDK.git MacKernelSDK
git -C MacKernelSDK checkout 3f750085caa17ec3a7880f11c11bf4f48cd6a164
python3 scripts/prepare_tahoe_sdk.py
xcodebuild -project itlwm.xcodeproj -scheme AirportItlwm-Tahoe   -configuration Release ARCHS=x86_64 CODE_SIGNING_ALLOWED=NO build
xcodebuild -project itlwm.xcodeproj -scheme AirportItlwm-Sequoia -configuration Release ARCHS=x86_64 CODE_SIGNING_ALLOWED=NO build
```

Build with Xcode and the pinned MacKernelSDK. The Golden Gate target can embed the read-only 802.1X compatibility overlay for user-space components missing from macOS 27; see [GoldenGate.md](AirportItlwm/WCL/GoldenGate.md) for its pinned inputs and build command. [BE200.md](docs/BE200.md) describes firmware selection, MLD links and AWDL coexistence. [WPA3-Enterprise.md](docs/WPA3-Enterprise.md) covers authentication modes, cipher support, PMK delivery and hardware limits.

<a id="lineage"></a>

## Lineage and credits

**itlwm** by [zxystd](https://github.com/zxystd) / [OpenIntelWireless](https://github.com/OpenIntelWireless/itlwm) → [laobamac/itlwm](https://github.com/laobamac/itlwm) (the native Tahoe/Sequoia Apple wireless interface) → this tree, which keeps all of it and adds the Wi-Fi 7 transport and MLD firmware path, WPA3 SAE/H2E and OWE, 6 GHz, 320 MHz and multi-link, following Linux `iwlwifi` (`mld`, `mvm`) and `mac80211` command by command.

### Credits

- [zxystd](https://github.com/zxystd) and [OpenIntelWireless](https://github.com/OpenIntelWireless): itlwm, AirportItlwm for macOS 14 Sonoma, and the iwn/iwm/iwx HALs
- [laobamac](https://github.com/laobamac/itlwm): the native IO80211 / Skywalk / WCL interface for Tahoe and Sequoia, and its review and direction
- [OpenBSD](https://github.com/openbsd/src), Stefan Sperling and contributors: net80211 (including FreeBSD-origin portions), iwn, iwm, iwx and the SAE implementation
- [BearSSL](https://bearssl.org/), Thomas Pornin: P-256 arithmetic for SAE
- [Linux iwlwifi and mac80211](https://github.com/torvalds/linux/tree/master/drivers/net/wireless/intel/iwlwifi): the behavioural reference for every firmware command
- [hostap / wpa_supplicant](https://w1.fi/): SAE, RSNXE and handshake behaviour
- [retropineaple/ForbiddenItlwm](https://github.com/retropineaple/ForbiddenItlwm): AWDL on Intel cards; the AX listener and the AWDL table check follow it
- [crazyhulk](https://github.com/crazyhulk): AWDL interface groundwork and the BlueToolFixup BLE patches
- [SimpleBCM](https://github.com/laobamac/SimpleBCM/tree/fcec84c2afb00d28ff85d33e241afd826dfb5ae0) contributors and Apple: Golden Gate 802.1X component inputs, [Apple EAP8021X](https://github.com/apple-oss-distributions/eap8021x/tree/89340102f408cbac3d6703fb56e0c5ee8755b01f) source, and the Apple-signed awdl_d2d bundle from Tahoe 26.7.3.
- [seemoo-lab/owl](https://github.com/seemoo-lab/owl): open AWDL implementation used as a protocol reference
- [Acidanthera](https://github.com/acidanthera): MacKernelSDK, Lilu, BrcmPatchRAM / BlueToolFixup
- Mieze, for macOS receive-path guidance
- The projects itlwm credits: [Black80211-Catalina](https://github.com/AppleIntelWiFi/Black80211-Catalina), [black80211](https://github.com/rpeshkov/black80211), [Voodoo80211](https://github.com/mercurysquad/Voodoo80211), usr-sse2 and others
- Intel, for the firmware, distributed under [Intel's firmware license](iwlwifi-firmware-license)
- Everyone who sent routers, hardware and logs

<a id="license"></a>

## License

GPL-2.0, as inherited from itlwm. Intel firmware is distributed under its own license: see [Intel's firmware license](iwlwifi-firmware-license). Full text: [LICENSE](LICENSE).
