#!/usr/bin/env python3
"""verify_abi_vtable.py — KDK / symbol-driven C++ vtable ABI gate for Eric-AirportItlwm.

Build-chain mode (invoked by Xcode Run Script Build Phase or CLI):
  verify_abi_vtable.py --target AirportItlwm-Tahoe --kext path/to/AirportItlwm

New-KDK extraction & diff mode:
  verify_abi_vtable.py --extract /path/to/IO80211Family --out scripts/abi/baselines/27X000 \
      [--diff-against scripts/abi/baselines/26B131]
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
ABI_DIR = os.path.join(SCRIPT_DIR, "abi")
KEXTVTAB = os.path.join(ABI_DIR, "kextvtab.py")
VTCHECK = os.path.join(ABI_DIR, "vtcheck.py")
VTDIFF = os.path.join(ABI_DIR, "vtdiff.py")
BASELINES_DIR = os.path.join(ABI_DIR, "baselines")

TARGET_BASELINE = {
    "AirportItlwm-Sequoia": "24H326",
    "AirportItlwm-Sonoma14.4": "23J631",
    "AirportItlwm-Tahoe": "25E246",
    "AirportItlwm-GoldenGate": "26B131",
}

# Candidate derived-class -> Apple parent-class pairs checked whenever both
# exist in the built kext and the KDK baseline.
CLASS_PAIRS = [
    ("AirportItlwm", "IO80211Controller"),
    ("AirportItlwmSkywalkInterface", "IO80211InfraProtocol"),
    ("AirportItlwmAWDLInterface", "IO80211AWDLProtocol"),
    ("AirportItlwmSapInterface", "IO80211SapProtocol"),
    ("AirportItlwmInterface", "IO80211Interface"),
]

PARENT_REGEX = "^(IO80211Controller|IO80211InfraProtocol|IO80211AWDLProtocol|IO80211SapProtocol|IO80211Interface|IO80211VirtualInterface|IO80211InfraInterface)$"


def run_verify(target: str, kext_bin: str, baseline_override: str = "") -> int:
    if not os.path.isfile(kext_bin):
        print(f"[abi-vtable] INCOMPLETE: kext binary not found: {kext_bin}", file=sys.stderr)
        return 2

    flags = {f.split("=")[0] for f in os.environ.get("OTHER_CPLUSPLUSFLAGS", "").split()}
    if target == "AirportItlwm-Sequoia" and not baseline_override and "-DITL_SEQUOIA_24D_ABI" in flags:
        print("[abi-vtable] SKIP: no 24D baseline for 15.2–15.3")
        return 0

    baseline_name = baseline_override or TARGET_BASELINE.get(target, "")
    if not baseline_name:
        print(f"[abi-vtable] SKIP: no baseline mapped for {target}")
        return 0

    baseline_dir = (
        baseline_name
        if os.path.isdir(baseline_name)
        else os.path.join(BASELINES_DIR, baseline_name)
    )
    if not os.path.isdir(baseline_dir):
        print(f"[abi-vtable] INCOMPLETE: missing baseline {baseline_dir}", file=sys.stderr)
        return 2

    tmp = tempfile.mkdtemp(prefix="airportitlwm-vt-")
    try:
        dump = subprocess.run(
            [sys.executable, KEXTVTAB, kext_bin, tmp, "^AirportItlwm"],
            capture_output=True,
            text=True,
        )
        if dump.returncode != 0:
            sys.stderr.write(dump.stderr)
            print(f"[abi-vtable] INCOMPLETE: kextvtab failed for {kext_bin}", file=sys.stderr)
            return 2

        active_pairs = []
        for ours, apple in CLASS_PAIRS:
            ours_vt = os.path.join(tmp, f"{ours}.vtable.txt")
            apple_vt = os.path.join(baseline_dir, f"{apple}.vtable.txt")
            if os.path.isfile(ours_vt) and os.path.isfile(apple_vt):
                active_pairs.append(f"{ours}={apple}")

        if not baseline_override:
            required = {"IO80211Controller", "IO80211InfraProtocol", "IO80211AWDLProtocol"}
            if target in ("AirportItlwm-Tahoe", "AirportItlwm-GoldenGate"):
                required.add("IO80211SapProtocol")
            missing = required - {pair.split("=")[1] for pair in active_pairs}
            if missing:
                print(f"[abi-vtable] INCOMPLETE: missing comparisons: {sorted(missing)}", file=sys.stderr)
                return 2
        if not active_pairs:
            print("[abi-vtable] INCOMPLETE: no matching vtables", file=sys.stderr)
            return 2

        vt_cmd = [sys.executable, VTCHECK]
        layout = os.path.basename(baseline_dir)
        if target == "AirportItlwm-Tahoe" and not baseline_override and "-DITL_TAHOE_25D2140" in flags:
            layout += " with 25D2140 slot adjustments"
            vt_cmd.append("--tahoe-25d2140")
        if target == "AirportItlwm-Sonoma14.4":
            vt_cmd.append("--allow-inherited-drift")
        vt_cmd.extend([tmp, baseline_dir, baseline_dir, *active_pairs])
        chk = subprocess.run(vt_cmd, text=True)
        status = {0: "PASS", 2: "INCOMPLETE"}.get(chk.returncode, "FAIL")
        print(f"[abi-vtable] {status}: {target} against {layout} ({len(active_pairs)} classes)")
        return chk.returncode
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def run_extract(io80211_bin: str, out_dir: str, diff_against: str = "") -> int:
    os.makedirs(out_dir, exist_ok=True)
    res = subprocess.run(
        [sys.executable, KEXTVTAB, io80211_bin, out_dir, PARENT_REGEX],
        text=True,
    )
    if res.returncode != 0:
        return res.returncode
    if diff_against:
        print(f"\n[abi-vtable] diffing {diff_against} -> {out_dir}:")
        subprocess.run([sys.executable, VTDIFF, diff_against, out_dir], check=False)
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Verify or extract AirportItlwm C++ vtable ABI.")
    ap.add_argument("--target", default="", help="Xcode target name (e.g. AirportItlwm-Tahoe)")
    ap.add_argument("--kext", default="", help="Path to built AirportItlwm Mach-O binary")
    ap.add_argument("--baseline", default="", help="Optional baseline name or directory override")
    ap.add_argument("--extract", default="", help="Extract parent vtables from an Apple IO80211Family Mach-O")
    ap.add_argument("--out", default="", help="Output directory for --extract")
    ap.add_argument("--diff-against", default="", help="Optional previous baseline directory to diff against")
    args = ap.parse_args()

    if args.extract:
        if not args.out:
            ap.error("--extract requires --out")
        return run_extract(args.extract, args.out, args.diff_against)
    if not args.kext:
        ap.error("provide --kext (verify mode) or --extract (extract mode)")
    return run_verify(args.target, args.kext, args.baseline)


if __name__ == "__main__":
    sys.exit(main())
