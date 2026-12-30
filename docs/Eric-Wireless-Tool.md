# Eric Wireless Tool

[Open the tool](#open-the-tool) · [1. Grab bug logs](#record-a-problem) · [2. Quick pulse check](#quick-pulse-check) · [3. Install / update](#install-or-update) · [4. Dump IO80211 ABI](#dump-io80211-abi)

## Open the tool

- **From the driver package** — Extract the [ZIP for your macOS version](https://github.com/Ersiter/Eric-AirportItlwm/releases). Double-click `EricWirelessTool.command` next to the kexts. The installer checks these local copies first. Keep only the intended builds beside the script.
- **Standalone** — [Download EricWirelessTool.command](https://ersiter.github.io/Eric-AirportItlwm/wireless-tool/) directly from the [main branch](https://github.com/Ersiter/Eric-AirportItlwm/blob/main/scripts/EricWirelessTool.command). You can collect logs without reinstalling anything. If the browser saves the file without execute permission, run `chmod +x ~/Downloads/EricWirelessTool.command` in Terminal, then double-click the file.

When recording Wi-Fi or all diagnostics, the tool temporarily enables verbose Wi-Fi logs on supported Release drivers. Check the message before **Recording now** or in `attempt.txt`. Bluetooth-only recording leaves Wi-Fi logging alone. Ending the recording restores the original setting. If the tool is killed, the temporary setting expires four minutes after activation.

Older drivers keep their current log level. For those drivers or for events before recording starts, use `itlwm_log=1` at boot or a Debug build. The tool leaves boot arguments unchanged.

The health check and Wi-Fi download use the [macOS point-release ranges](Intel-Wi-Fi-7.md#macos-builds). The package changes at 14.4, 15.4 and 26.4. Sequoia support starts at 15.2. For example, Tahoe 26.3 and 26.4 require different builds. The older Fix31 names without a point-release range match only Sequoia 15.4–15.x and Tahoe 26.4–26.x.

The script uses [Apple’s Python 3](https://docs.python.org/3/using/mac.html) at `/usr/bin/python3`. If macOS prompts you to install Command Line Tools, finish the installation and reopen the script. If Finder reports missing execute permission, type `/bin/bash` followed by a space in Terminal, drag the script into the window and press Return.

![Main menu with four actions and the current macOS build and log level](wireless-tool/menu.svg)

Keep the script in a writable folder. Type a menu number and press Return. **0) Bye** closes the main menu. The examples use macOS 26.7. Your versions, EFI paths and diagnostic results will vary.

## Record a problem

Use **1) Grab bug logs** for Wi-Fi, AirDrop, Instant Hotspot or Bluetooth issues. The tool collects a health check, before-and-after snapshots and a live log. For intermittent problems, open the failing app first so you can reproduce the issue within the recording window.

1. Choose **1) Grab bug logs**. At **Describe the problem**, type a short note or press Return to skip it. Esc returns to the menu. Enter your administrator password if asked. Terminal hides it as you type.
2. Wait for **[REC] Recording now.** Reproduce the problem once. To mark an event, type a label such as `transfer-stalled` and press Return.
3. **Press Return on an empty line to finish.** Recording also stops after three minutes. Wait for **Ready for GitHub Issues** or the list of ZIP parts.

![Example AirDrop recording with one saved event and a second label ready to submit](wireless-tool/record.svg)

For example, mark `send-started` when you tap Share and `still-waiting` when the transfer stalls. These labels give the developer timestamps to compare with the radio logs.

Attach `EricWirelessDiagnostics-*.zip` from the script’s folder directly to a [GitHub issue](https://github.com/Ersiter/Eric-AirportItlwm/issues/new). If the tool splits the archive, attach every part. Include your macOS version, card model, symptoms, steps to reproduce and any error shown only on the other device.

## Quick pulse check

Choose **2) Quick pulse check** after a reboot, when Wi-Fi is missing or when Bluetooth stops working. This check reads the running system. You can inspect the results without changing EFI.

![Example with AirportItlwm 3.0.0, Bluetooth USB connector unknown and all four kexts loaded](wireless-tool/pulse.svg)

| Result | How to use it |
|---|---|
| **Hardware** | Look for an Intel Wi-Fi PCI ID and a Bluetooth USB device separately. A missing device warrants checking hardware detection before reinstalling the driver. |
| **USB port** | Type 255 means an internal port. In this example the tool sees Bluetooth but cannot read the connector type. Check the USB map before changing it. |
| **Loaded Kexts & Conflicts** | Compare the loaded versions of Lilu, AirportItlwm, IntelBluetoothFirmware and BlueToolFixup with the EFI you booted. A file on disk can still be disabled in OpenCore. Review reported conflicts such as a second Wi-Fi driver. |
| **Boot Arguments & Runtime Status** | Check whether `-itlawdl` is active and whether Bluetooth patches are disabled. BlueToolFixup counters appear when available. |

**The numbers change on the results screen.** Choose **1) Install / repair in EFI** to inspect a configuration, **2) Dump IO80211 ABI** to export interface details, or **0) Back** to return. Return alone selects Back.

## Install or update

Choose **3) Install / update**. The tool compares the loaded driver, nearby kexts and matching releases. For AirportItlwm, check the build date and revision as well as the bundle version. Two builds can share a version number. If there is no matching Wi-Fi release, the tool may offer an ABI snapshot first. Press Return to create it or type `n` to continue to the installation menu.

### 1) Smart install / repair to EFI

1. **Select your boot EFI.** Choose a listed OpenCore configuration, mount an EFI partition or enter the path to `EFI/OC/config.plist`. Keep a separate bootable EFI available.
2. **Read EFI Inspection.** Check the four kexts, their load order, disabled entries and conflicts. If offered, choose whether to repair the configuration only, replace missing or broken files, or include available updates. Local copies beside the script take priority. Internet access is needed to fetch missing files.
   If the tool reports **[MASKED]** and `ffff:ffff`, compare the Intel device path with the selected EFI. The tool can offer to disable a matching DNET entry only when it finds one unique enabled match. Review the ACPI change in the plan before applying it.
3. **Choose a build when prompted.** Use **1) Release** for daily use or **2) Debug** for detailed logs. If you boot multiple macOS versions, compare [kernel bounds](Intel-Wi-Fi-7.md#macos-builds) before accepting a change that clears a version restriction.
4. **Choose Boot Arguments.** Option **1** adds `-itlawdl`, **2** removes it and **3** keeps the current arguments. Return selects **3**.
5. **Review Apply Plan.** Check the target path, files to write, entries to enable or disable, order, kernel bounds and boot arguments. In the example only AirportItlwm is being replaced.

![Example Apply Plan for a Wi-Fi update that keeps the existing boot arguments](wireless-tool/plan.svg)

At **[y/N]**, Return cancels. Type `y` and press Return to apply. The tool saves a dated `config.plist.bak-…` beside the original. That backup covers the configuration only. If validation fails after copying kexts, check the bundles separately before rebooting.

After **[DONE]**, restart from the selected EFI and run [Quick pulse check](#quick-pulse-check) to verify the loaded versions.

### 2) Download ZIPs only

Use this option to save packages without writing to EFI. If the tool reports everything is current, type `y` at **Force download anyway?** to fetch another copy. Choose **1) Release** or **2) Debug**. Look for **Saved & verified** and open `EricWireless-Downloads` beside the script.

If no matching ZIP is found, check the [release assets](https://github.com/Ersiter/Eric-AirportItlwm/releases) for your exact macOS point release. You can run the script from the extracted package.

## Dump IO80211 ABI

Choose **4) Dump IO80211 ABI** when a developer asks about a new macOS build or the installer reports no compatible Wi-Fi release. Run it on the affected system. It reads Apple’s boot kernel collection without a Kernel Debug Kit or administrator password.

![Five IO80211 classes exported on macOS 26.7, each with zero unresolved entries](wireless-tool/abi.svg)

- **Slots** counts entries in each class’s virtual method table. **unresolved** counts entries the tool could not identify. A nonzero count can still help developers compare builds.
- **[OK] Saved** gives the path to `EricWireless-ABI-<version>-<build>.zip` beside the script. It contains `system.txt` and a `.vtable.txt` file per exported class. Another run on the same build replaces that ZIP.
- If the folder is read-only, move the script to a writable folder. If the kernel collection is unreadable or no tables are found, include the exact error and macOS build in your issue.

Attach the ABI ZIP to the [GitHub issue](https://github.com/Ersiter/Eric-AirportItlwm/issues/new) for compatibility analysis. For a connection failure or transfer stall, also [record the actual problem](#record-a-problem) so the developer can see what happened at runtime.
