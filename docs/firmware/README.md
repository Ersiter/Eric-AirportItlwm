# Intel firmware interfaces from IWN to Wi-Fi 7

[Open the firmware explorer](https://ersiter.github.io/Eric-AirportItlwm/firmware/) · [Standalone HTML](index.html) · [Driver architecture](../Maintenance.md) · [Intel Wi-Fi 7](../Intel-Wi-Fi-7.md)

Use this reference to identify the interface a firmware image describes, find the driver code that uses it, and check which conditions govern that path. For example, a BE200 with GL c110 lists MCC as `1/10`. The host sends a version 1 command and reads a version 10 response. Encoding a version 10 request would use the wrong layout.

The tables describe [driver revision d4a72a15d](https://github.com/Ersiter/Eric-AirportItlwm/tree/d4a72a15d3e257f078a93c816732f4ceb2c28c12). **Bundled** always refers to that revision. File locations, callback bindings and structure sizes refer to the x86_64 AirportItlwm Tahoe 26.4+ Debug target. A newer checkout can have different line numbers, images and selection rules.

For the current driver, see [beacon templates for Internet Sharing](../Intel-Wi-Fi-7.md#beacon-templates) and [AWDL listener selection](../Intel-Wi-Fi-7.md#choosing-a-standing-listener). For example, the IWM API bitmap selects the beacon header layout even when the image has no version-table entry for that command. Use the revision linked in the explorer when following its recorded source locations.

## Find an interface

For offline use, save [index.html](index.html) and open it in a browser with JavaScript enabled. On GitHub, choose **Download raw file**. The file contains all tables and runs without a server. Links to the driver and upstream sources require a network connection.

| Question | Table | Example |
|---|---|---|
| Which image and command family match my adapter? | [Images](https://ersiter.github.io/Eric-AirportItlwm/firmware/#view=images) and File metadata | Search `gl-c0-fm-c0-c110` and open the row. Check the radio suffix as well as the API. |
| Which versions does one image declare? | [Raw versions](https://ersiter.github.io/Eric-AirportItlwm/firmware/#view=tlv48&hal=IWX&q=gl-c0-fm-c0-c110+05:16) | Search `gl-c0-fm-c0-c110 05:16`. Compare the IWX bundled and other matrices. |
| Where is an operation encoded or received? | [Commands & notifications](https://ersiter.github.io/Eric-AirportItlwm/firmware/#view=commands&hal=IWX&q=05:16) and Command sites | Follow `05:16` to its command sites, then look up the function. Indirect sends list candidate IDs only. |
| Does the driver use a bit? | [Capabilities & TLVs](https://ersiter.github.io/Eric-AirportItlwm/firmware/#view=capabilities&hal=IWX&q=BAID_ML_SUPPORT), Raw values and Definition history | Match the HAL, namespace and number before comparing aliases or consumers. |
| Which limits apply before allocation? | [Resource limits](https://ersiter.github.io/Eric-AirportItlwm/firmware/#view=limits&q=gl-c0-fm-c0-c110) and Calibration | Check station, link, beacon and key budgets separately from calibration records. |
| How does a network callback reach a HAL? | [Callbacks](https://ersiter.github.io/Eric-AirportItlwm/firmware/#view=hooks&q=ic_ampdu_rx_start), Functions and Field layout | Follow `ic_ampdu_rx_start` to the binding. Check the registration condition and teardown path. |

Search matches all space-separated terms across a row, including fields outside the viewport. Choose **All sources** to include historical and upstream files. Click a column to sort, open a row for all fields, or export the full filtered result as UTF-8 TSV. The version matrices keep one column per image. A plus sign separates repeated entries.

## Coverage

| HAL | Bundled firmware | Other firmware | Raw TLV 48 entries | Interface IDs |
|---|---:|---:|---:|---:|
| IWN | 13 | 1 | — | 40 |
| IWM | 9 | 12 | 958 | 128 |
| IWX Legacy and MLD | 24 | 177 | 38,691 | 360 |
| **Total** | **46** | **190** | **39,649** | **528** |

The 236 firmware images comprise 3 fixed-header files and 233 TLV files. Another 19 standalone platform NVM (PNVM) files supply calibration data, including 5 bundled files. The default Images view therefore shows 51 of 255 files. Embedded PNVM belongs to its parent image.

Files with identical content count once. Bundled files take precedence over repository history, followed by upstream samples. Aliases preserve alternative names. Suffixes such as `#1` and `#2` distinguish different contents with the same filename. Coverage excludes the 3945 family handled by `wpi` and unavailable private images.

An interface ID combines the HAL, group and opcode. The 528 IDs include 40 fixed DVM operations, 379 IDs in bundled version tables, 35 found only in other images and 74 found only on the host side. Of the 379 bundled IDs, 146 lack a reliable public or local name. The explorer retains the numbers, including 91 in group `0e`.

The capability table contains 328 flag, API and capability entries plus 101 TLV entries. These 429 rows count namespace-specific records. Several records can govern one feature, and a driver reference may only validate a length or skip a record.

## Read a version pair

Group and opcode are hexadecimal. Versions, bit indices and TLV types are decimal. In a version pair, the first number describes the command and the second describes the notification or response. Keep a literal `0` separate from `99` (unknown). A blank or dash means the table has no value for that field.

Each TLV 48 record occupies four bytes. The raw table preserves the zero-based entry index and duplicates. For example, [Qu b0 HR b0 API 77](https://ersiter.github.io/Eric-AirportItlwm/firmware/#view=tlv48&hal=IWX&q=Qu-b0-hr-b0-77+0e:17) carries two consecutive entries for the same ID.

| Index | ID | Command | Notification |
|---:|---|---:|---:|
| 177 | `0e:17` | 1 | 0 |
| 178 | `0e:17` | 99 | 1 |

Stopping at index 177 loses notification version 1. Resolve each direction separately. A default-group command can also have a long-group encoding. Notification lookup uses the original group. The table preserves both records even when the operation has no known consumer.

### GL c110 example

The image `iwlwifi-gl-c0-fm-c0-c110.ucode` has 244 entries. The following values apply to this exact image.

| ID | Operation | Command / response or notification |
|---|---|---|
| `01:08` | PHY context | 6 / 0 |
| `01:0d` | UMAC scan request | 18 / 0 |
| `01:c8` | MCC update | 1 / 10 |
| `03:09` | Link configuration | 9 / 0 |
| `05:16` | RX block acknowledgement allocation | 2 / 1 |
| `0c:01` | LARI configuration | 15 / 0 |

The image provides 15 station slots, 4 local link slots, 1 beacon template and 5 IGTK entries. A local link slot and a peer's protocol Link ID serve different purposes. The number of slots alone does not establish how many links hardware and the operating system can use.

## Driver paths

### IWN and fixed DVM operations

Start with [IWN segments](https://ersiter.github.io/Eric-AirportItlwm/firmware/#view=dvm) and [the IWN driver](../../itlwm/hal_iwn/ItlIwn.cpp). The 4965, 5150 and 6000 images use fixed headers. The ten other bundled IWN images use TLVs and report a 300-byte probe limit. DVM operations come from protocol definitions, send sites and notification handlers. None of these images needs a TLV 48 table to identify those operations.

Six bundled images advertise both PAN and P2P. The adapter also needs a compatible SKU. Check the [HAL registration conditions](../Maintenance.md) when evaluating a particular card.

### IWM metadata and scanning

The [IWM parser](../../itlwm/hal_iwm/fw.cpp) treats TLVs 66 and 67 as dump exclusion ranges. For 7265D-29, 8000C-36 and 8265-36, these records contain address and length fields. Checking those fields does not require reading key material. API and capability records use unsigned 32-bit word indices. An unknown word can be skipped while preserving later records.

For a bitmap, bit `b` of word `i` has index `32 × i + b`. Compare the namespace as well as the index. API bit 63 and capability bit 63 can have unrelated meanings. For scanning, distinguish the firmware probe buffer limit, the channel limit and the length of each information element. The 5 GHz rates and VHT section occupies 24 bytes in the IWM probe template.

### IWX Legacy and MLD

The [device selector](../../itlwm/hal_iwx/ItlIwxDevice.cpp) matches hardware and radio revisions. The [loader](../../itlwm/hal_iwx/ItlIwxFirmware.cpp) checks the image and compatible command set. Eight bundled API 77 images use ADD_STA. Seven API 89 images and nine BE images from the 100, c107 and c110 families use the MLD command interface. All nine BE images include embedded PNVM. An MLD command interface alone does not imply simultaneous multi-link operation.

| Condition | Driver behavior |
|---|---|
| Capability 63 and `05:16` | [RX BA allocation](../../itlwm/hal_iwx/ItlIwxRx.cpp) uses the negotiated command layout. Version 1 releases by BAID. Version 2 releases by the station mask and TID used at allocation. All 24 bundled IWX images list version 2. |
| Reorder allocation failure or station teardown | Roll back a partially allocated session and release the window before removing the station. Repeated DELBA must release the budget only once. Legacy firmware without the BAID capability can use ADD_STA. |
| API 66 and 68 | Firmware can own TX disable and Smart FIFO configuration. The optional pause callback also requires a compatible `03:0d` command. BA service has a separate registration condition. |
| Capability 98 and 111 | PSC support participates in 6 GHz channel selection alongside radio, scan and regulatory constraints. The antenna policy for a 6 GHz-only scan batch applies to compatible v17 and v18 requests. |
| TLVs 256–260 | Check stations, local links, beacons and group management keys before allocation. TLV 260 records a NAN timing limit. It does not register a NAN session. |

## Evidence and sources

**Host parser** describes how the driver handles file contents before device execution. Of 236 firmware images, 141 pass this check, 73 lack a compatible ABI combination and 22 lack embedded PNVM required by the BE path. The historical files in this reference are metadata samples, outside the bundled selection. A command ID, a receive case or a successful parse alone cannot establish over-the-air behavior.

Source locations refer to the pinned revision. Short filenames are relative to `itlwm/hal_iwn`, `itlwm/hal_iwm` or `itlwm/hal_iwx`. Callback rows cover direct and conditional assignments visible in the indexed translation units. The host layout tables give offsets and sizes in bytes. Use the firmware command definition for wire layout.

- Linux [firmware file definitions](https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/net/wireless/intel/iwlwifi/fw/file.h) and [loader](https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/net/wireless/intel/iwlwifi/iwl-drv.c) define the metadata formats. Definition history includes selected Linux releases from v3.16 through v6.12 and [OpenBSD PCI headers](https://github.com/openbsd/src/tree/master/sys/dev/pci). Names and bit assignments can change between releases.
- Linux [data path API](https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/net/wireless/intel/iwlwifi/fw/api/datapath.h), [station management](https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/net/wireless/intel/iwlwifi/mvm/sta.c) and [scan handling](https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/net/wireless/intel/iwlwifi/mvm/scan.c) provide protocol references.
- The [Intel iwlwifi firmware tree](https://kernel.googlesource.com/pub/scm/linux/kernel/git/iwlwifi/linux-firmware/+/5f8f071911125b5c99d2d55bafbaa5e35a46b754/intel/iwlwifi/) and [linux-firmware tree](https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware/+/6569e83cfaab540272bc7ae4a28957a00e9f8d1a/intel/iwlwifi/) identify the upstream sample sets. The explorer contains metadata only. See the [Intel firmware license](../../iwlwifi-firmware-license).
