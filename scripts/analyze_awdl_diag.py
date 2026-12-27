#!/usr/bin/env python3
"""Batch analyzer for EricWirelessDiagnostics-*.zip (AWDL / Wi-Fi / SoftAP).

Usage:
  analyze_awdl_diag.py <diag1.zip> [diag2.zip ...]
  analyze_awdl_diag.py --timeline <diag.zip>
  analyze_awdl_diag.py --window 12:52:18-12:52:21 <diag.zip>
"""
import argparse
import os
import re
import sys
import zipfile

KEY_PROPS = [
    "AirportItlwm-Commit", "AirportItlwm-FirmwareMCC", "AWDLBaRequestParams",
    "AirportItlwm-FirmwareAPI", "AirportItlwm-DsmSource", "AirportItlwm-LariRequest",
    "AirportItlwm-DsmQuery", "AirportItlwm-LariProfile", "AirportItlwm-LariDsm",
    "AirportItlwm-LariError", "AirportItlwm-MccProfile", "AWDLListener",
    "AWDLRxChan6", "AWDLRxChan44", "AWDLRxChan149", "AWDLRxChanOther",
    "AWDLFwGroupSyncROC", "AWDLFwGroupSyncOutsideROC", "AWDLFwGroupDataROC", "AWDLFwGroupDataOutsideROC",
    "AWDLUmiAckPosted", "AWDLCoexStaLinkSuspendCount", "AWDLCoexRewidthCount",
    "AWDLHeState", "AWDLTlcNotif", "AWDLQueues", "AWDLActivationState",
    "AWDLGoTxState", "AWDLNativePlan", "AWDLRealtimeSessions", "AWDLListenerPick",
    "AWDLPeerChanSeq", "AWDLPeerSocialMap", "AWDLChanSeq", "AWDLAdvertisedChanSeq",
    "AWDLCoexMode", "AWDLCoexStaDataPaused", "AWDLCoexStaLinkSuspended",
    "AWDLDataRx", "AWDLDataRxUnicast", "AWDLDataRxAmsdu", "AWDLDataRxBad", "AWDLDataRxDuplicate", "AWDLDataRxSkywalkRejected",
    "AWDLDataTx", "AWDLDataTxUnicast", "AWDLDataTxAmsdu", "AWDLDataTxDropFull",
    "AWDLDataTxHeard", "AWDLDataTxDeferred", "AWDLDataTxNotCommon",
    "AWDLCoexGateHolds", "AWDLCoexGateAway", "AWDLPeerPauses",
    "AWDLTxFwOk", "AWDLTxFwBusy", "AWDLTxFwErr", "AWDLTxCompletionFails", "AWDLTxRefused",
    "AWDLListenByChan", "AWDLListenStarted", "AWDLListenBusy",
    "AWDLRocSent", "AWDLRocStarted", "AWDLRocEnded", "AWDLRocDelayUs", "AWDLRocMaxUs",
    "AWDLBaReq", "AWDLBaRespSent", "AWDLSyncErrUs", "AWDLPeerErrUs",
    "WCLScanFirst", "WCLScanLast", "WCLScanLastCached", "WCLScanLastDirected", "WCLScanLastRestricted",
    "AirportItlwm-PcieFlrCount", "AirportItlwm-FirmwareErrorCount",
    "AirportItlwm-TxPoolSlots", "AWDLRtgActive", "AWDLBuildCheck", "AWDLCdbSeparateLmac",
    "SoftAPCreateStatus", "SoftAPState", "SoftAPSetupError", "SoftAPChannel", "SoftAPBandwidth",
    "SoftAPStationCount", "SoftAPPlaneError",
    "BlueToolReservedStatusEvents", "BlueToolReservedStatusOpcode",
    "BlueToolScanRequests", "BlueToolScanCompletions",
]


def parse_props(text):
    out = {}
    for m in re.finditer(r'"([A-Za-z0-9_-]+)" = (.+)$', text, re.M):
        k = m.group(1)
        if k.startswith(("AWDL", "WCL", "AirportItlwm-", "SoftAP", "BlueTool")):
            out[k] = m.group(2).strip()
    return out


def parse_live(text):
    s00_07, s08_15, all_rows = [], [], []
    last_slot = None
    last_ch = "?"
    last_afs = None
    for l in text.splitlines():
        if "com.apple.p2p.awdl0: start:" in l:
            m = re.search(r"sn=\d+/(\d+)\s+ch=\s*([^,]+)", l)
            if m:
                last_slot = int(m.group(1))
                last_ch = m.group(2).strip()
        elif "AFSPerSlot" in l:
            m = re.search(r"AFSPerSlot\s*:\s*(.+)$", l)
            if m:
                last_afs = m.group(1).strip()
        elif "monitorAWDLDataMode" in l:
            m = re.search(r"Prev Tx:(\d+) Rx:(\d+)", l)
            if m:
                tx, rx = int(m.group(1)), int(m.group(2))
                ts = l.split()[1] if len(l.split()) > 1 else "?"
                if tx > 20 or rx > 20:
                    all_rows.append((ts, last_slot, last_ch, tx, rx))
                    if last_slot == 8:
                        s00_07.append((tx, rx))
                    elif last_slot == 0:
                        s08_15.append((tx, rx))
    counts = {
        "ble_scan_started": text.count("Starting passive scan"),
        "ble_waiting": text.count("Waiting for scan state to settle"),
        "ble_found_logs": text.count("BLE device found:"),
        "peer_presence_logs": text.count("Peer Presence:"),
        "outside_2ghz_bubble_logs": text.count("Peer discovered(on 2.4GHz only) and is outside bubble"),
        "umi_send_errors": text.count("sendUnicastMI ERROR:"),
        "needs_clink": text.count("NeedsCLink device found:"),
        "quic_pto": len(re.findall(r"quic_migration_pto_event", text)),
        "stop_sending": len(re.findall(r"STOP_SENDING", text)),
        "airdrop_ok": len(re.findall(r"FileTransferSucceeded", text)),
        "airdrop_fail": len(re.findall(r"SFAirDrop(?:Receive|Send).*?(?:Failure|Code=[1-9])", text)),
        "aw_resync": len(re.findall(r"Data mode resync required", text)),
        "link_idle": len(re.findall(r"linkIdle 1", text)),
    }
    return s00_07, s08_15, all_rows, last_afs, counts


def tx_samples(before, after, timeline):
    """Merge rolling driver snapshots by uptime without counting a sample twice."""
    seen = set()

    def sample(key, value):
        if not key.startswith(('AWDLTxSample', 'AWDLBaSample')) or before.get(key) == value:
            return
        match = re.search(r'\bus=(\d+)', value)
        if match:
            seen.add((int(match[1]), 'BA' if key.startswith('AWDLBa') else 'TX', value.strip('"')))

    for match in re.finditer(rb'"(AWDL(?:Tx|Ba)Sample\d+)" = ("[^"\n]+")', timeline):
        sample(match[1].decode(), match[2].decode('utf-8', 'replace'))
    for key, value in after.items():
        sample(key, value)
    return sorted(seen)


def summarize_zip(path, show_timeline=False, window=None):
    name = os.path.basename(path)
    with zipfile.ZipFile(path) as z:
        names = set(z.namelist())
        print(f"================ {name} ================")
        if "after.txt" not in names:
            print(f"  [skip] no after.txt (members={len(names)})")
            return
        b = parse_props(z.read("before.txt").decode("utf-8", "replace")) if "before.txt" in names else {}
        a = parse_props(z.read("after.txt").decode("utf-8", "replace"))
        for k in KEY_PROPS:
            if k not in a:
                continue
            bv, av = b.get(k), a[k]
            if bv is not None and bv.isdigit() and av.isdigit():
                print(f"  {k:28s}: {int(bv):8d} -> {int(av):8d} (d={int(av)-int(bv):+d})")
            else:
                limit = 192 if k in ("AirportItlwm-LariProfile", "AirportItlwm-MccProfile") else 120
                print(f"  {k:28s}: {av[:limit]}")
        if a.get("AirportItlwm-StationAPI") == '"MLD"':
            profile = a.get("AirportItlwm-ChanProfile", "")
            channels = re.findall(r"\b(44|149):raw=(0x[0-9a-fA-F]+)", profile)
            if channels:
                print("  MLD channel permissions     : " + " ".join(
                    f"{ch}={raw} IBSS={int(bool(int(raw, 16) & 2))}" for ch, raw in channels))
        if show_timeline:
            timeline = z.read('timeline.txt') if 'timeline.txt' in names else b''
            samples = tx_samples(b, a, timeline)
            if samples:
                print("  --- AWDL TX totals and BA interval samples (uptime us) ---")
                for _, kind, sample in samples:
                    print(f"    {kind} {sample}")
        if "bluetooth-scan.txt" in names:
            scan = z.read("bluetooth-scan.txt").decode("utf-8", "replace")
            for label, pattern in (("last HCI timeout", "HCI expected event.*timedout"),
                                   ("last BLE transition", "Scan state change:")):
                rows = [line for line in scan.splitlines() if re.search(pattern, line)]
                if rows:
                    print(f"  {label:28s}: {rows[-1]}")
        if "live.txt" in names:
            live = z.read("live.txt").decode("utf-8", "replace")
            s00_07, s08_15, all_rows, last_afs, counts = parse_live(live)
            avg = lambda arr, i: (sum(x[i] for x in arr) / len(arr)) if arr else 0.0
            if s00_07 or s08_15:
                print(f"  slots 00..07 (n={len(s00_07):3d})       : avg Tx={avg(s00_07,0):7.1f}  Rx={avg(s00_07,1):7.1f}  maxTx={max((x[0] for x in s00_07), default=0):5d}  maxRx={max((x[1] for x in s00_07), default=0):5d}")
                print(f"  slots 08..15 (n={len(s08_15):3d})       : avg Tx={avg(s08_15,0):7.1f}  Rx={avg(s08_15,1):7.1f}  maxTx={max((x[0] for x in s08_15), default=0):5d}  maxRx={max((x[1] for x in s08_15), default=0):5d}")
            elif all_rows:
                print(f"  active 0.524s bins (n={len(all_rows):3d})  : avg Tx={avg(all_rows,3):7.1f}  Rx={avg(all_rows,4):7.1f}  maxTx={max(x[3] for x in all_rows):5d}  maxRx={max(x[4] for x in all_rows):5d}")
            if last_afs:
                print(f"  last AFSPerSlot             : {last_afs}")
            print("  live.txt events             : " + " ".join(f"{k}={v}" for k, v in counts.items()))
            if show_timeline and all_rows:
                print("  --- active monitorAWDLDataMode timeline ---")
                for ts, sl, ch, tx, rx in all_rows:
                    sl_s = f"{sl:02d}" if sl is not None else "??"
                    print(f"    {ts} [slot={sl_s} ch={ch:>3s}] Prev Tx:{tx:5d}  Rx:{rx:5d}")
            if window:
                lo, hi = window.split("-", 1)
                print(f"  --- filtered live.txt window {lo}..{hi} ---")
                shown = 0
                for l in live.splitlines():
                    parts = l.split()
                    if len(parts) < 2:
                        continue
                    ts = parts[1][:8]
                    if lo <= ts <= hi:
                        if any(k in l for k in ("Peer Presence:", "outside bubble", "sendUnicastMI", "AirDrop registration",
                                               "monitorAWDL", "programChip", "ChannelSequence", "AFSPerSlot", "AWDL ON:", "STOP_SENDING", "SFAirDrop", "FileTransfer", "quic_migration_pto", "linkIdle", "resync", "iwx_")):
                            # Some kernel peer messages bypass the capture tool's address masking.
                            line = re.sub(r"(?i)(?<![0-9a-f])((?:[0-9a-f]{2}:){3})(?:[0-9a-f]{2}:){2}[0-9a-f]{2}\b",
                                          r"\1xx:xx:xx", l)
                            print("    " + line[:240])
                            shown += 1
                            if shown >= 120:
                                print("    ... (truncated at 120 lines)")
                                break
        if "kernel-after.txt" in names:
            ka = z.read("kernel-after.txt").decode("utf-8", "replace")
            reord = len(re.findall(r"iwx_reorder_timer_expired", ka))
            roc_cmd = len(re.findall(r"Sending command \(3\.e\)", ka))
            asserts = len(re.findall(r"ADVANCED_SYSASSERT|NMI_INTERRUPT|UMAC_FATAL", ka))
            ibss = re.findall(r"AWDL (?:IBSS|GO) primary=.*", ka)
            print(f"  kernel-after.txt            : reorder_expired={reord} roc_cmd_3e={roc_cmd} fw_assert={asserts}")
            if ibss:
                print(f"  last AWDL listener line     : {ibss[-1][:120]}")
            for label in ("RX frames", "reclaim tid", "BA tid"):
                samples = re.findall(r"IWM AWDL " + label + r"=[0-9a-zA-Z= -]+", ka)
                if samples:
                    print(f"  last {samples[-1].strip()}")


def main():
    ap = argparse.ArgumentParser(description="Batch-analyze EricWirelessDiagnostics ZIP files.")
    ap.add_argument("zips", nargs="+", help="Diagnostic ZIP path(s)")
    ap.add_argument("--timeline", action="store_true", help="Print active 0.524s Tx/Rx timeline")
    ap.add_argument("--window", help="Filter live.txt key events in HH:MM:SS-HH:MM:SS")
    args = ap.parse_args()
    for p in args.zips:
        summarize_zip(p, show_timeline=args.timeline, window=args.window)


if __name__ == "__main__":
    main()
