# Intel Wi-Fi 7 on macOS

**BE series development notes · GL, BZ, SC and SC2**

On a BE200, a Mac can join a router on channel 149, discover an iPhone on channel 6 and still struggle to send a file on 44. Each step has a different requirement. The firmware must permit the local radio role, both devices must visit the same channel at the same time, and the transmit queue must drain while the peer is listening.

[Device bring-up](#device-bring-up) · [Multi-link operation](#multi-link-operation) · [AWDL](#awdl) · [Country codes](#country-codes) · [Internet Sharing](#internet-sharing) · [macOS builds](#macos-builds)

## Device bring-up

See the [firmware interface reference](firmware/README.md#gl-c110-example) for a GL c110 example. Compare the [raw command and notification versions](https://ersiter.github.io/Eric-AirportItlwm/firmware/#view=tlv48&hal=IWX&q=gl-c0-fm-c0-c110) with the exact image selected for the radio.

The [PCI match](../AirportItlwm/WCL/Info.plist) narrows the search to a family. The [IWX device selection code](../itlwm/hal_iwx/ItlIwxDevice.cpp) uses the MAC, radio and hardware revision to choose the firmware. The [firmware loader](../itlwm/hal_iwx/ItlIwxFirmware.cpp) checks the image and runtime sections before starting the device. For OEM SKUs, the loader first looks for a signed platform NVM (PNVM) table. Intel BE images carry their own calibration data. AX210-family GF radios use the matching external PNVM file.

| Family | PCI IDs | Bundled candidates |
|---|---|---|
| GL · BE200 / BE202 | `272B` | GL FM c110 |
| BZ · BE201 | `A840` `7740` `4D40` | BZ FM c107. BZ GF and HR 100. BZ WH c110 |
| SC / SC2 · BE211 / BE213 | `6E70` `D240` `D340` `E340` `E440` `9327` | SC FM, SC WH and SC2 WH c110. SC GF 100 |

The [firmware selector](../itlwm/hal_iwx/iwx_be_config.h) chooses one [image](../itlwm/firmware) per MAC and radio stepping. The loader checks station, link, key, queue and scan command layouts before starting the radio. The API 77 images expose ADD_STA and the v15 scan command. API 89 on Ty, SO and MA uses MLD commands and v17 scans. SC GF support is limited to SC A0. BE201 and SC / SC2 remain experimental.

**BE201 case study.** A report from a `7740` system stopped while waiting for the firmware’s ALIVE notification. The earlier hardware replay selected BZ FM c107 with external calibration. The current build uses the embedded PNVM section in that image. A replay can verify image selection and parsing. The remaining test is a cold boot on BE201 followed by a successful scan and association. For a disabled Wi-Fi switch, compare `AirportItlwm-StartupStage`, `AirportItlwm-BZCoreSource`, IML size and ALIVE before investigating the macOS network list.

## Multi-link operation

The Intel multi-link device (MLD) command interface also handles a single Wi-Fi link. To establish that multi-link operation (MLO) is carrying traffic, check the active link set and traffic on each link after association.

| Stage | Implementation | What to check |
|---|---|---|
| Find 6 GHz candidates | [Scan input](../itl80211/openbsd/net80211/ieee80211_input.c) collects Reduced Neighbor Reports. `iwx_umac_scan_v17` uses scan hints and preferred scanning channels. | Distinguish a missing scan result from a failed join. |
| Discover affiliated links | [Link discovery](../itl80211/openbsd/net80211/ieee80211_node.c) expands the AP’s per-station profiles. [Association request](../itl80211/openbsd/net80211/ieee80211_output.c) carries the Basic Multi-Link element when applicable. | Compare the advertised, usable and requested link sets. |
| Activate links | [ItlIwxMld.cpp](../itlwm/hal_iwx/ItlIwxMld.cpp) configures MAC, link and station contexts, installs keys and updates active links. `iwx_ttlm_apply` handles changes to traffic identifier mappings. | Check the primary link, active bitmap and key installation after each change. |

BE200 has joined a 6 GHz network and completed AirDrop transfers on Tahoe. A successful join to an MLO-capable AP alone leaves sustained multi-link throughput unverified. See [WPA3-Enterprise](WPA3-Enterprise.md) for the authentication path.

## AWDL

Apple Wireless Direct Link (AWDL) carries peer traffic for AirDrop. With `-itlawdl`, the [macOS interface](../AirportItlwm/AirportItlwmAWDLInterface.cpp) tracks peer timing and channel sequences. The [IWX backend](../itlwm/hal_iwx/ItlIwxAWDL.cpp) translates that schedule into Intel radio operations.

### Choosing a standing listener

Discovery uses broadcast synchronization frames. Sustained unicast also needs timely hardware acknowledgements. On MLD firmware the [listener](../itlwm/hal_iwx/ItlIwxAWDLMld.cpp) prefers a virtual **BSS_STA** on 44 or 149 when both the command set and channel qualify. Add `-itlawdlibssfirst` to prefer **IBSS** where both roles are available. `AWDLIBSSFirst` records the preference. Check `AWDLQueues` for the actual mode. A failed virtual station can fall back to permitted IBSS or, on a channel without IBSS permission, to an authorized concurrent GO. The preference cannot grant channel permission.

AWDL keeps its own AP beacon hints even with firmware-managed regulation. An eligible listener on 149 can use an observed AP beacon without an infrastructure association. On indoor-only 44, an authorized station on 36 can support concurrent operation. For independent indoor use on 44, `-itlawdlindoor` declares the operating environment and still requires a real AP beacon. Remove it before outdoor use. The virtual listener cannot provide its own hint. These hints do not change the firmware channel map, IBSS permissions, ordinary scanning or hotspot policy. Check the actual role in `AWDLQueues`.

### Discovery, data and the station PHY

1. **Check local permissions.** In some CN profiles a station can join a router on 149 even when the firmware bars independent transmission there. With location-aware regulation (LAR), the driver checks the active permission in the current country profile. Without LAR, IBSS also needs the static IBSS bit. Check the listener role and the actual channel before interpreting a transfer log.
2. **Find common channels.** The [channel selector](../include/HAL/AWDLChannels.hpp) intersects the local set with the peer’s Data Path State map when available. In `AWDLPeerSocialMap`, bits 0, 1 and 2 mean 6, 44 and 149. A zero map means unknown.
3. **Follow the native data plan.** The [macOS interface](../include/HAL/ItlAWDLNativePlan.hpp) prefers the 5 GHz secondary master. Otherwise it counts the 12 AWDL slots in a full schedule, excluding the two infrastructure pairs at zero-based indices 6–7 and 14–15. The [data selector](../include/HAL/ItlAWDLHome.hpp) can use 36, 40, 48, 153, 157, 161 or 165 when permitted and visited by the selected peer outside those pairs. If the preferred channel is unavailable and the peer visits no permitted 5 GHz social channel, IWX checks whether both schedules name the station primary outside the infrastructure pairs. A recent unicast on the current channel can sustain it. The social map still describes only 6, 44 and 149. IWX uses channel 6 for discovery and management only. It can offer 44 if 149 is unavailable. With no permitted data candidate it waits for a new plan. A discovery visit is omitted from the data slots, following [Forbidden’s auxiliary-channel policy](https://github.com/retropineaple/ForbiddenItlwm/blob/3caa21bcb/itlwm/hal_iwx/ItlIwx.cpp#L694-L702). The supported-channel bitmap and the slots in which the receiver can acknowledge data are separate.
4. **Choose the PHY.** A station on 36 and a listener on 44 can occupy the same 80 MHz block with different primaries. Only matching primaries allow sharing. [MLD](../itlwm/hal_iwx/ItlIwxAWDLMld.cpp) borrows the active station PHY on the eligible home channel, validates its identity and width across firmware commands and releases only the listener link. A second PHY on that channel caused an assertion on BE200 firmware 92. A parked MLO link can also retain a PHY. On a borrowed station PHY the listener remains available across local gaps, except during actual auxiliary visits. The peer still controls its own schedule.
5. **Protect transfers.** [Pre-MLD AX](../itlwm/hal_iwx/ItlIwxAWDLLegacy.cpp) normally has its own binding. A protected listener may start at 20 MHz within a 160 MHz station channel. Widening an overlapping channel needs an actual firmware session in the current generation. A move to the station binding includes the listener and any protection handle. Queues must drain first. A rejected bind can roll back. An uncertain command result requires firmware recovery.

The [real-time policy](https://github.com/retropineaple/ForbiddenItlwm/blob/3caa21bcb/include/AWDLRtgShare.hpp) requires a registered real-time session and at least 7 of the 12 AWDL slots on the station channel. The driver checks peer visits when a schedule is available. It waits 300 ms to enter, 3 s to leave and at least 2 s between moves. Loss of the station or invalid PHY ownership takes priority. Ordinary AirDrop can put 11 of 12 slots on the router channel. [Migrating on that signal alone](https://github.com/retropineaple/ForbiddenItlwm/commit/12f07a317) can destroy the sender’s Block Ack session.

Compare `AWDLNativePlan`, `AWDLRealtimeSessions`, `AWDLAdvertisedChanSeq`, `AWDLPeerChanSeq` and `AWDLQueues`. The queue snapshot separates the station primary (`sta`), actual listener (`chan`), candidate (`native`), real-time eligibility (`rtg`), held decision (`grant`) and actual sharing (`shared`). Compare the number of non-infrastructure entries on the station channel in the local and remote plans (`sta_slots` and `peer_home`). `home_ok` gives the eligible primary or zero. The new policy still needs bidirectional hardware tests on AX and BE.

### Multiple peers and recovery

MLD can keep more than one peer when the firmware has enough station and queue resources. When slots run out, the driver can reclaim an idle peer. It preserves active queues and Block Ack sessions. After a partial setup failure it releases the resources it just allocated before trying an idle primary slot. Check the peer address as well as the station ID when comparing two attempts.

On a cross-channel virtual station, sustained HE retries and poor acknowledgements can trigger a retry at the negotiated VHT rate after the primary peer queue drains. A fresh listener setup can try HE again. Compare retries, acknowledgements and the selected rate across the change. The rate alone does not measure transfer speed.

### Sharing airtime with Wi-Fi

| Situation during a transfer | Scheduling decision |
|---|---|
| Offline or on the same primary channel | No extra return slot is needed for the infrastructure station (STA). |
| Different primary channels, default mode | In the 16-slot transfer schedule, reserve one return slot in each half. Under load a dense peer schedule can allow two in each half. A calibrated peer clock helps [choose the slot with less overlap](../include/HAL/ItlAWDLCoexGate.hpp). |
| `-itlawdlcoex` with a confirmed batch | Hold ordinary Wi-Fi output and background scans. On a matching standing listener, allow a return slot only in a known peer gap. Keep the existing hardware dwell limits and authorization requirements. |

**Detecting a batch.** Use `-itlawdlcoex` with `-itlawdl`. Discovery and registration alone leave Wi-Fi available. For a directed registration the driver counts unicast frames of at least 600 bytes on the same peer. It requires 32 KiB sent in one second or 128 KiB received in three seconds. The receive threshold accounts for larger exchanges before Upload. Without registration, the [ASQUIC receive check](../include/HAL/ItlAWDLBulkRx.hpp) requires a locally advertised UDP service, a reply from that socket and two qualifying receive windows of at least 32 KiB each on the same peer and port pair. The driver cannot see the acceptance dialog. Small files may finish below the threshold and other apps using ASQUIC can qualify.

**What pauses.** `AWDLTransferPriority` indicates host policy on IWN, IWM and both IWX paths. The driver leaves ordinary outbound packets in the system queue. It allows in-flight work to finish and keeps management and authentication paths available. Shared channels retain the station PHY. IWN PAN requires the station association. With two independent static IWM bindings, AWDL gets 81 of 128 quota fragments. Dynamic firmware quotas and SoftAP keep their existing policy. On an authorized single-link MLD station, only an independently permitted IBSS or virtual station on a separate PHY and primary can request a temporary link suspension. Check `AWDLCoexStaLinkSuspended` for firmware confirmation. The host schedule alone cannot establish actual radio dwell time.

**Recovery.** Short file gaps keep priority active. Withdrawal of the final directed registration releases that peer on the next scheduling tick. Without an end signal, five seconds without qualifying data releases priority. After a firmware suspension, ordinary output waits for successful reactivation. The access point can time out during a long transfer. Check association, authorization, IP configuration and network access after completion or cancellation.

**Changing width.** An independent MLD listener checks the station’s programmed center and width. For example, channels 36+40 and 44+48 are disjoint pairs inside one 80 MHz block. With the required HT40 direction and both halves permitted, the listener can start at 40 MHz without suspending the station. Unknown or overlapping geometry retains the narrow limit. The driver keeps the current PHY usable during an optional upgrade. The [upstream timing rule](https://github.com/retropineaple/ForbiddenItlwm/blob/3caa21bcb/include/AWDLListenerWidth.hpp#L13-L39) requires a stable choice for three seconds and two seconds without data. MLD also checks pending Block Ack work and outstanding queues. A continuous transfer may therefore stay at 20 or 40 MHz. Mandatory narrowing and invalid PHY ownership take priority. Check `widen_wait` in `AWDLQueues`.

A width change on the private MLD IBSS retires its peer queues, aggregation sessions and links before the next setup. On a BE200 with firmware 92, modifying the PHY with peers still attached coincided with a firmware reset. On a dedicated upgrade the driver requests a fresh listen immediately after teardown. It checks the current channel and active transfer again on the work loop. Compare `AWDLQueues` before and after the transition. `AWDLCoexRewidthCount` counts requests, not completed changes.

**Transmit sequence numbers.** MLD keeps independent TID 0 and 6 counters per peer address across station rebuilds, within one local address and firmware generation. The SCD v3 queue still starts at the firmware write pointer. Compare sequence control in `AWDLTxFrame` across a rebuild.

**Transmission windows.** The [channel sequence](https://arxiv.org/abs/1808.03156) describes visits that can be shorter than the local dwell. The [send gate](../include/HAL/ItlAWDLCoexGate.hpp) uses each contiguous run separately. For the primary MLD data queue, a known rate and the remaining time set an upper bound on bytes in flight. Successful Block Ack reports and TLC update the estimate. See `AWDLGoTxState` for `window_holds` and `kbps`. These are admission estimates, not measured goodput. Keep unicast acknowledgements and discovery management on their existing paths.

**Scan ownership.** During recent unicast traffic on an authorized IWX connection, WCL serves an eligible wildcard scan from a matching complete cache or returns busy. Directed searches, joins, and single-channel requests remain eligible. A broad scan already running can yield after it has results. A yielded partial scan does not populate the complete cache.

**Receive Block Ack.** On a same-channel IBSS rebuild, a previously installed receive agreement needs a fresh setup. The recipient sends DELBA in a shared window, as in [mac80211 local receive teardown](https://github.com/torvalds/linux/blob/master/net/mac80211/agg-rx.c#L70-L90). A new ADDBA or a peer teardown cancels the pending notice for that peer and TID. A frame explicitly requesting Block Ack without an agreement can also prompt a setup request. Ordinary unaggregated traffic alone does not trigger DELBA. The driver tracks the management frame through TX completion. A failed or unattributed completion can retry in a shared window, with at least 300 ms between submissions, up to three submissions within three seconds per peer and TID.

**Measuring reception.** In Debug builds the MLD `AWDLBaSample` history includes CRC-good unicast data descriptors addressed to awdl0 (`rxData`), counts with the A-MPDU flag (`rxAmpdu`) and an in-range reorder ID (`rxBaid`), and the last receive rate word (`rxRate`). These counts precede host delivery. The original `rate`, `bw`, and `mcs` describe local transmission. Compare the receive samples with `primary_rxba0` and the peer's channel sequence during the same upload.

**Why a large file can stall.** A queue filled while the phone is present can outlive its visit. Earlier BE200 firmware API 92 lacked the per-station transmit pause command. The host checks [peer availability before sending](../include/HAL/ItlAWDLCoexGate.hpp) and limits outstanding peer data in the IWX ring. When the ring is busy, transmit completions let the host resume draining queued data. Compare pending frames, acknowledgements and receives in `AWDLTxSample*` across several peer visits. A high PHY rate alone says little about file transfer speed.

**A channel 36 trace.** In a Tahoe 25G229 capture, the phone-to-Mac transfer finished while Wi-Fi was on 36 and AWDL on 44. The infrastructure link went down before the reverse transfer began. Both transfers succeeded, but only the first measured coexistence. The capture did not identify the cause of the disconnect.

### Ranging and Apple Watch unlock

macOS Auto Unlock with Apple Watch requests peer ranging through `IO80211RangingManager` (`RANGING_CAPS`, `RANGING_ENABLE`, `RANGING_AUTHENTICATE`, `RANGING_START`, Event `0x54` and Event `0x55`).

- **Hardware FTM (default when supported).** Firmware images declaring Intel `FTM_CALIBRATED` (including supported IWM 9260, API 77, Ty 89 and SC/SC2 c110 images) take the hardware FTM path automatically when no RSSI simulation boot argument is set. After posting per-peer Event `0x55` records, the driver posts the terminating NULL Event `0x55` expected by `IO80211RangingManager::rangingResult` to finalize the burst and emit Event `0x53`.
- **Non-FTM cards (default).** BE200 GL/BZ firmware and older adapters without `FTM_CALIBRATED` return `kIOReturnUnsupported` by default and never submit unimplemented LOCATION commands (`0x0800`/`0x0802`) to firmware.
- **Opt-in RSSI-simulated FTM (`-itlrangingrssi` / `itlrangingrssi=<dBm>`).** Off by default. When enabled alongside `-itlawdl` and working Bluetooth, the interface answers native ranging requests asynchronously without touching firmware FTM commands (following the proximity mapping in [WTLWireless `9558b3b`](https://github.com/watchthelight-labs/WTLWireless/blob/9558b3b/src/native/WTLWirelessNativeReq.cpp)). After a 500 ms settle delay (up to 1.5 s max wait), it checks each requested peer’s latest AWDL Action frame within 5 s against the RSSI threshold (default `-60 dBm`; custom values clamped to `-90..-30 dBm`; `itlrangingrssi=0` forces off). Fresh peers meeting the threshold report 300/500/800/1200 mm; stale, absent or weak peers fail closed with zero valid RTT samples. Check `AirportItlwm-RangingMode` and `AWDLRangingSignal` in IORegistry. Real-hardware Apple Watch unlock remains experimental and pending on-device verification.

## Country codes

Leave `itlwm_cc` unset for daily use. [Intel describes automatic regulatory selection](https://community.intel.com/t/wifi-6e-6-ghz-support-in-germany/102895/6). On supported firmware a manual request can enter a time-limited OEM test mode. [The driver](../include/HAL/ItlCountryBootArg.hpp) gates the attempt on firmware support and prior use. IWX reads back the effective country after the request.

**What Intel documents.** The [Intel Wireless-AC 9560 External Product Specification, §8.5, p. 63](https://fccid.io/m/229a83eb0e76c963e2ec35a55d0c34cacd3dd5c2a995c1ad0532456302b3450e.pdf#page=63) describes a timed ANT test override and disconnection at expiry. Intel’s [iwlwifi firmware interface](https://github.com/torvalds/linux/blob/master/drivers/net/wireless/intel/iwlwifi/fw/api/nvm-reg.h) lists active, inactive and denied test-mode responses. Neither source specifies a BE-series timer.

**What we observed.** BE200 test logs include a return to world domain `00` and scans receiving no beacons. The project uses **about two hours of operation and a possible 15-minute recovery period** as troubleshooting estimates. We have no public Intel specification confirming those durations for BE firmware. Remove the override and compare the effective country and scan results with automatic selection.

## Reproducing an AirDrop stall

Start a [Debug capture](Eric-Wireless-Tool.md#record-a-problem). Transfer the same file in both directions offline, with a 2.4 GHz uplink, on the same 5 GHz primary and on a different primary. Add a 6 GHz uplink where available. Record elapsed time and file size. Check the infrastructure link before and after each run.

```sh
python3 scripts/analyze_awdl_diag.py --timeline first.zip second.zip
python3 scripts/analyze_awdl_diag.py --window 14:28:55-14:29:30 first.zip
```

Compare discovery, the first acknowledged unicast frame and the start of sustained traffic.

## Internet Sharing

On macOS 26 and 27, the Mac can share a USB or Ethernet connection over Wi-Fi. This path is experimental. It requires IWM with dynamic queue allocation (DQA) or IWX. IWN has no SoftAP backend. Instant Hotspot runs in the opposite direction, with the Mac joining an iPhone’s network.

### Verify a hotspot

1. Check that the Mac has internet access through the selected source. In **System Settings → General → Sharing → Internet Sharing**, select that source and share over Wi-Fi. Give the network a recognizable name.
2. Start with channel 6 if offered. Search for the chosen name on a second device. macOS can create `ap1` and add it to `bridge100` while the access point is still idle. If the name never appears, check whether the [sharing interface](../AirportItlwm/AirportItlwmSapInterface.cpp) received the start request, selected a channel and stayed active. Then check beacon transmission and probe responses.
3. Connect the second device, check that it receives an IP address, then open a web page. Separate discovery failures from authentication, DHCP and forwarding failures. Repeat with automatic selection and an available 5 GHz channel.

### Which channels can be used?

The [Skywalk supported-channel list](../AirportItlwm/AirportItlwmSkywalkInterface.cpp) asks each backend to apply its [hotspot selector](../include/HAL/ItlSapChannel.hpp). With LAR, 5 GHz also requires a confirmed country profile. A channel may allow a 20 MHz hotspot while still requiring passive scanning. DFS, indoor-only and 6 GHz channels are excluded by the current hotspot policy. The AWDL indoor argument and beacon hints do not grant hotspot permission.

Automatic selection first tries an eligible Wi-Fi uplink channel, then 1, 6 and 11 before considering other eligible channels. A manually selected channel must qualify on its own. If only 2.4 GHz appears, record the menu, country profile and active Wi-Fi channel at the same time. The system menu can apply additional filters.

### Beacon templates

| Backend | Firmware contract |
|---|---|
| [IWM](../itlwm/hal_iwm/ItlIwmSap.cpp) | API bit 34 selects a compact v9 header. The other bundled IWM images use v7 with the TX command. The template ID matches the AP MAC context. |
| [IWX Legacy](../itlwm/hal_iwx/ItlIwxSap.cpp) | The template uses the AP MAC context. From v11, rate index zero selects 1 Mbit/s with the CCK flag or 6 Mbit/s without it. |
| [IWX MLD](../itlwm/hal_iwx/ItlIwxSap.cpp) | From v13 the template selects the firmware link ID. From v14 the field at offset 20 carries the broadcast TWT offset. |

The [TIM parser](../include/HAL/ItlSap.hpp) reports the position of the information element and the length of its payload. Templates before v14 use that length without the two-byte element header. Host tests cover the command layout and error returns. Discovery and client access still need verification on the target adapter.

## macOS builds

The version in the package name selects the Apple interface layout. Install one `AirportItlwm.kext` per boot. In a shared OpenCore configuration, set the kernel bounds on each entry.

| macOS | Package variant | MinKernel | MaxKernel |
|---|---|---|---|
| 14.0–14.3 | Sonoma-14.0-14.3 | 23.0.0 | 23.3.99 |
| 14.4–14.x | Sonoma-14.4-and-later | 23.4.0 | 23.99.99 |
| 15.2–15.3 | Sequoia-15.2-15.3 | 24.2.0 | 24.3.99 |
| 15.4–15.x | Sequoia-15.4-and-later | 24.4.0 | 24.99.99 |
| 26.0–26.3 | Tahoe-26.0-26.3 | 25.0.0 | 25.3.99 |
| 26.4–26.x | Tahoe-26.4-and-later | 25.4.0 | 25.99.99 |
| 27.x | GoldenGate-27 | 27.0.0 | 27.99.99 |

Check [Golden Gate dependencies](../AirportItlwm/WCL/GoldenGate.md) for 27. Sonoma uses the older Apple Wi-Fi interface. WCL, 6 GHz and EHT coverage varies by target.

## Build and references

Run `scripts/build.sh` for the current Tahoe Debug target. The wrapper embeds the UTC commit date and source revision. The [build workflow](../.github/workflows/main.yml) lists the ABI flags for older point releases.

The bundled microcode and external calibration files match the [Intel directory in linux-firmware](https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware/+/6569e83cfaab540272bc7ae4a28957a00e9f8d1a/intel/iwlwifi/). The [Intel firmware license](../iwlwifi-firmware-license) applies to the bundled images. Each supported hardware prefix has a single version. The previous GL and BZ version overrides no longer select older firmware.

- [laobamac/itlwm](https://github.com/laobamac/itlwm) for native Tahoe Apple
  wireless interface and source baseline.
- [Linux iwlwifi](https://github.com/torvalds/linux/tree/master/drivers/net/wireless/intel/iwlwifi)
  and [mac80211](https://github.com/torvalds/linux/tree/master/net/mac80211) for
  firmware command and protocol behaviour.
- [OpenBSD if_iwx](https://github.com/openbsd/src/blob/master/sys/dev/pci/if_iwx.c) for
  BZ transport and MLD command reference.
- [zheznanohana/nekodrop](https://github.com/zheznanohana/nekodrop) for AWDL scheduling and coexistence with infrastructure Wi-Fi on Intel adapters.
- [OpenIntelWireless issue 955](https://github.com/OpenIntelWireless/itlwm/issues/955) for
  zxystd's experimental BE200 binaries.

Inherited source attribution, GPLv2 terms and Intel firmware licensing apply.
