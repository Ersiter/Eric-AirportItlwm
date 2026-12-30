<p align="center"><img src="Assets/logo.png" width="160" alt="Eric-AirportItlwm"></p>

<h1 align="center">Eric-AirportItlwm</h1>

<p align="center"><b>Native macOS Wi-Fi for Intel cards, from 802.11n to Wi-Fi 7</b><br>macOS 14 Sonoma to 27 Golden Gate · WPA3 · 6 GHz · 802.11be · BE200 / BE201</p>

<p align="center"><a href="https://github.com/Ersiter/Eric-AirportItlwm/releases/latest"><img src="https://img.shields.io/github/v/release/Ersiter/Eric-AirportItlwm?label=release"></a> <img src="https://img.shields.io/badge/macOS-14--27-blue"> <img src="https://img.shields.io/badge/arch-x86__64-lightgrey"> <img src="https://img.shields.io/badge/license-GPL--2.0-green"></p>

<p align="center"><a href="README.zh-CN.md">简体中文</a></p>

If it works for you, a ⭐ on [GitHub](https://github.com/Ersiter/Eric-AirportItlwm) helps other Intel users find it.

---

Eric-AirportItlwm brings Intel Wi-Fi cards to the native macOS Wi-Fi menu. The kext includes firmware. Wi-Fi 7, 6 GHz and Instant Hotspot depend on the adapter. AirDrop, Internet Sharing and WPA3-Enterprise remain experimental.

<a id="works"></a>

## What works

| Feature | Cards | Status |
| --- | --- | --- |
| WPA2-Personal, WPA2-Enterprise (PEAP), WPA2/WPA3 transition networks | all | ✅ Works |
| WPA3 SAE / H2E · OWE | selected cards | ✅ Works |
| WPA3-Enterprise · Suite-B-192 | selected cards | 🧪 Experimental |
| 802.11ac / VHT | AC and newer | ✅ Works |
| 802.11ax / HE | AX and BE | ✅ Works |
| 6 GHz | AX210/AX211/AX411, BE | ✅ Works |
| 802.11be / EHT · 320 MHz | BE | ✅ Works |
| MLO / eMLSR | BE | ✅ Works |
| Sleep and wake, recovery from firmware errors | all | ✅ Works |
| AirDrop / AWDL | iwn (PAN), iwm (P2P + DQA), AX, BE | 🧪 Experimental |
| Instant Hotspot | selected cards | ✅ Works |
| Internet Sharing | iwm (DQA) / iwx | 🧪 Experimental · macOS 26 / 27 |
| Unlock with Apple Watch | selected cards | ✅ Implemented · `-itlrangingrssi` |
| [Wi-Fi Display (Miracast)](https://github.com/Ersiter/Eric-WiFiDisplay/blob/main/docs/Wi-Fi-Display.md) | iwn (PAN) / iwm (DQA) / iwx (AX, BE) | 🚧 In development · Separate app required |

2882 Mbit/s · TX 2.55 Gbit/s · RX 1.84 Gbit/s

Measured on a BE200 with a TP-Link Archer BE550 Pro and this project’s [Fix31 build](https://github.com/Ersiter/Eric-AirportItlwm/releases/tag/FIX31-20261109): macOS 26.7.3, 6 GHz, 320 MHz, two streams.

<a id="cards"></a>

## Supported cards

| Generation | Cards | PCI device IDs (`8086:xxxx`) | HAL / firmware |
| --- | --- | --- | --- |
| Wi-Fi 7 | BE200, BE202, Killer BE1750 x/w | `272B` | iwx GL · c110 |
| Wi-Fi 7 | BE201, Killer BE1750 i/s | `A840` `7740` `4D40` | iwx BZ · FM c107 · GF / HR 100 · WH c110 |
| Wi-Fi 7 | BE211, BE213 | `6E70` `D240` `D340` `E340` `E440` `9327` | iwx SC · FM / WH c110 · GF 100 · SC2 WH c110 |
| Wi-Fi 6E | AX210, Killer AX1675x/w | `2725` | iwx Ty · API 89 |
| Wi-Fi 6E | AX211, AX411 | `7A70` `7AF0` `51F0` `51F1` `54F0` `7F70` | iwx SO · GF / GF4 / HR 89 · JF 77 |
| Wi-Fi 6 / 6E | AX201 (HR2), AX211 (GF), AX411 (GF4) | `2729` `7E40` | iwx MA-B0 · API 89 (β) |
| Wi-Fi 6 | AX200, AX201, AX1650 | `2723` `02F0` `06F0` `34F0` `3DF0` `4DF0` `43F0` `A0F0` | iwx, API 77 |
| Wi-Fi 5 | 9260, 9461, 9462, 9560, 8265, 8260, 7265, 7260, 3168, 3165, 3160 | see [Info.plist](AirportItlwm/WCL/Info.plist) | iwm |
| Wi-Fi 4 | 6xxx, 5xxx, 4965, 2200, 2230, 1000, 1030, 100, 105, 130, 135 | see [Info.plist](AirportItlwm/WCL/Info.plist) | iwn |

Check the [PCI IDs](AirportItlwm/WCL/Info.plist). BE201 startup and SC / SC2 hardware are still under test. The radio also determines the firmware. QnJ (2720) and SnJ (2726) have PCI entries but no matching firmware in this build. [Intel Wi-Fi 7 · Firmware, MLO and AWDL](docs/Intel-Wi-Fi-7.md)

<a id="install"></a>

## Install

For Miracast, [download Eric Wi-Fi Display (DMG)](https://ersiter.github.io/Eric-WiFiDisplay/download/) and install it separately. [Setup guide](https://github.com/Ersiter/Eric-WiFiDisplay/blob/main/docs/Wi-Fi-Display.md)

### Install with the script (recommended)

Double-click `EricWirelessTool.command` in the extracted driver package or [download and run it separately](https://ersiter.github.io/Eric-AirportItlwm/wireless-tool/). The script requires Python 3 from Xcode or Command Line Tools. [Illustrated guide](docs/Eric-Wireless-Tool.md)

Choose **3) Install / update** → **1) Smart install / repair to EFI**. Check the target EFI and proposed changes, confirm with `y`, then restart.

### Manual installation

1. Choose the matching build from [Releases](https://github.com/Ersiter/Eric-AirportItlwm/releases). The layout changes at 14.4, 15.4 and 26.4. Sequoia starts at 15.2.
2. Add `AirportItlwm.kext` to `EFI/OC/Kexts` and `Kernel → Add`. Load one Wi-Fi driver and keep the system IO80211 and Skywalk components.
3. Do not combine it with OpenCore Legacy Patcher's "Modern Wireless" root patches or any IO80211 / Skywalk replacement: this driver uses the system's own Wi-Fi stack.
4. Keep a bootable EFI. Use Release for everyday Wi-Fi or Debug for a report.

### Boot arguments

| Argument | Effect |
| --- | --- |
| **`-itlawdl`** | Enable experimental AirDrop and the LLW interface. |
| `-itlawdlcoex` | With `-itlawdl`, give confirmed AirDrop transfers priority. Ordinary Wi-Fi traffic waits and background scans pause. A long transfer can interrupt your Wi-Fi connection. |
| `-itlrangingrssi` | Experimental Apple Watch unlock: simulate FTM ranging from AWDL RSSI (off by default; requires `-itlawdl` and Bluetooth; default `-60 dBm`). |

<details>
<summary>Testing and diagnostics</summary>

| Argument | Effect |
| --- | --- |
| `itlwm_cc=XX` | Temporarily request the specified [country code](https://www.iban.com/country-codes). Leave unset for automatic detection.<br><sub>Some Intel firmware may disconnect after about 2 hours in test mode. Allow roughly 15 minutes for recovery. Timing varies. [Timing and sources](docs/Intel-Wi-Fi-7.md#country-codes)</sub> |
| `itlwm_log=1` | Verbose logs from boot. Debug enables them by default. EricWirelessTool temporarily enables them during Wi-Fi recording on supported Release builds. |
| `itlwm_he=0` | Disable HE and EHT on WCL targets. |
| `-itlwpa2transition` | Prefer WPA2 on eligible transition networks. |
| `itlrangingrssi=-60` | Enable RSSI-simulated ranging with a custom threshold in dBm (`-90` to `-30`), or `0` to disable. |
| `-itlawdlibssfirst` | Prefer IBSS over the default virtual BSS_STA for AWDL when both are available. Channel restrictions still apply. |
| `-itlawdlindoor` | Declare indoor use for AWDL on channel 44. An AP beacon is still required for independent use. Remove this argument before outdoor use. |
| `-noitlwfd` | Disable Wi-Fi Display source advertising and push-button pairing. |

</details>

<a id="continuity"></a>

## Continuity

✅ Works

### Instant Hotspot

Bluetooth discovers and wakes the iPhone. Wi-Fi then scans for the hotspot and authenticates.

### AirDrop (AWDL)

Enable Wi-Fi and Bluetooth, add `-itlawdl` and restart. BLE advertising and scanning must work. Intel Bluetooth users can use [Eric-BlueToolFixup](https://github.com/Ersiter/Eric-BlueToolFixup/releases).

- **iwn** · PAN and P2P models such as 6205 and 6235 share the uplink channel. Join Wi-Fi on channel 6 first.
- **iwm** · The 7000, 8000 and 9000 families require P2P and DQA. They can share an eligible Wi-Fi channel. Some 9000 models also support a separate listener or short visits to another channel.
- **AX** · Pre-MLD firmware follows the [ForbiddenItlwm](https://github.com/retropineaple/ForbiddenItlwm) listener design. A spare PHY allows discovery on 6 alongside a 5 GHz data link.
- **MLD firmware on AX and BE** · On 44 or 149, the driver prefers a virtual station (BSS_STA) when eligible. If setup fails, it can use IBSS where permitted or an authorized concurrent group owner (GO) where IBSS is unavailable.
- **IWX channels** · AX and BE can discover peers on 6, 44 and 149. Channel 6 is for discovery and management only. Data needs a permitted 5 GHz channel, such as 36, and overlapping time slots with the peer. With a registered real-time session, AX can also share the Wi-Fi radio context. Test both transfer directions on your card.
- In some CN profiles, joining a router on 149 does not grant permission to start an AWDL link there. An observed beacon from a nearby access point can help AWDL choose a listener. It does not authorize Internet Sharing on that channel.

### iPhone Mirroring · 🧪 Experimental

Enable `-itlawdl` and Bluetooth. On a Hackintosh, [Mirra](https://github.com/eiyuumiru/Mirra) requires a separate jailbroken bridge iPhone. The iPhone you mirror can stay unmodified. The [optional AWDL helper](tools/eric-awdl-rtgd) requests real-time traffic only after a session starts.

### Internet Sharing

On macOS 26 or 27, share a USB or Ethernet connection over Wi-Fi. This requires iwm with DQA or iwx. Another device should see the network name you chose, join and get online. The Mac can create `ap1` before it starts broadcasting. [Check the hotspot and 5 GHz channels](docs/Intel-Wi-Fi-7.md#internet-sharing).

<a id="report"></a>

## Reporting a problem

Open `EricWirelessTool.command` from the extracted driver package or [download it separately](https://ersiter.github.io/Eric-AirportItlwm/wireless-tool/). Choose **1) Grab bug logs**, press Enter and authenticate if prompted. Wait for **Recording now.**, reproduce the issue, then press Enter on an empty line. [Illustrated guide](docs/Eric-Wireless-Tool.md#record-a-problem)

In [GitHub Issues](https://github.com/Ersiter/Eric-AirportItlwm/issues), include your macOS version, card model, symptoms, steps to reproduce and any error shown only on the other device. Attach the ZIP saved next to the script, including all parts if split.

<a id="build"></a>

## Build

```sh
git clone https://github.com/acidanthera/MacKernelSDK.git MacKernelSDK
git -C MacKernelSDK checkout 3f750085caa17ec3a7880f11c11bf4f48cd6a164
python3 scripts/prepare_tahoe_sdk.py
scripts/build.sh
```

Run from the repository root for Tahoe Debug. See [Golden Gate](AirportItlwm/WCL/GoldenGate.md) and [enterprise Wi-Fi](docs/WPA3-Enterprise.md).

[Platform ABI matrix, HAL capabilities and state ownership](docs/Maintenance.md)

[Firmware interfaces from IWN to Wi-Fi 7](docs/firmware/README.md) · [Search commands, notifications and capabilities](https://ersiter.github.io/Eric-AirportItlwm/firmware/)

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
- [zheznanohana/nekodrop](https://github.com/zheznanohana/nekodrop), a reference for AWDL channel scheduling and coexistence with infrastructure Wi-Fi on Intel adapters
- [yuanshuai2017](https://github.com/yuanshuai2017) for BE200 AWDL virtual station support, peer scheduling and automatic HE to VHT recovery
- [crazyhulk](https://github.com/crazyhulk): AWDL interface groundwork and the BlueToolFixup BLE patches
- [SimpleBCM](https://github.com/laobamac/SimpleBCM/tree/fcec84c2afb00d28ff85d33e241afd826dfb5ae0) contributors and Apple: Golden Gate 802.1X component inputs, [Apple EAP8021X](https://github.com/apple-oss-distributions/eap8021x/tree/89340102f408cbac3d6703fb56e0c5ee8755b01f) source, and the Apple-signed awdl_d2d bundle from Tahoe 26.7.3.
- [seemoo-lab/owl](https://github.com/seemoo-lab/owl): open AWDL implementation used as a protocol reference
- [watchthelight-labs/WTLWireless](https://github.com/watchthelight-labs/WTLWireless): RSSI-simulated FTM ranging reference for Apple Watch unlock
- [Acidanthera](https://github.com/acidanthera): MacKernelSDK, Lilu, BrcmPatchRAM / BlueToolFixup
- Mieze, for macOS receive-path guidance
- The projects itlwm credits: [Black80211-Catalina](https://github.com/AppleIntelWiFi/Black80211-Catalina), [black80211](https://github.com/rpeshkov/black80211), [Voodoo80211](https://github.com/mercurysquad/Voodoo80211), usr-sse2 and others
- Intel, for the firmware, distributed under [Intel's firmware license](iwlwifi-firmware-license)
- Everyone who sent routers, hardware and logs

<a id="license"></a>

## License

GPL-2.0, as inherited from itlwm. Intel firmware is distributed under its own license: see [Intel's firmware license](iwlwifi-firmware-license). Full text: [LICENSE](LICENSE).
