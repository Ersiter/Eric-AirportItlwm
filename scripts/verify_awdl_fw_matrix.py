#!/usr/bin/env python3
"""Inspect the bundled IWX TLVs against the driver's AWDL wire contracts."""

import argparse
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / "itlwm"
HAL = ROOT / "hal_iwx"


def constant(header, name):
    match = re.search(rf"^#define\s+{name}\s+(\d+)\b", (HAL / header).read_text(), re.M)
    if not match:
        raise ValueError(f"missing integer definition for {name}")
    return int(match[1])


UNKNOWN = constant("if_iwxreg.h", "IWX_FW_CMD_VER_UNKNOWN")
LINK_ID = constant("if_iwxvar.h", "IWX_LISTENER_LINK_ID")
MCAST_ID = constant("if_iwxvar.h", "IWX_AWDL_MCAST_STA_ID")


def firmware(path):
    data = path.read_bytes()
    if len(data) < 88 or struct.unpack_from("<II", data) != (0, 0x0A4C5749):
        raise ValueError("invalid TLV header")
    pos, caps, api = 88, 0, 0
    resources = [16, 0, 1]
    commands = {}
    while pos < len(data):
        kind, size = struct.unpack_from("<II", data, pos)
        pos += 8
        body = data[pos:pos + size]
        pos += (size + 3) & ~3
        if pos > len(data):
            raise ValueError(f"truncated TLV {kind}")
        if kind == 36:
            api, _, _ = struct.unpack("<III", body)
        elif kind == 30:
            index, bits = struct.unpack("<II", body)
            if index < 4:
                caps |= bits << (32 * index)
        elif 256 <= kind <= 258:
            resources[kind - 256], = struct.unpack("<I", body)
        elif kind == 48:
            if commands or size > 800 * 4:
                raise ValueError("duplicate or oversized command table")
            for cmd, group, version, _ in struct.iter_unpack("<BBBB", body):
                commands.setdefault((group, cmd), version)
    if not api or not commands or not 0 < resources[0] <= 16 or resources[1] > 4:
        raise ValueError("invalid API, command table or resource count")
    return api, bool(caps & (1 << 110)), resources, commands


def contracts():
    rows = {}
    for line in (HAL / "iwx_awdl_fw.def").read_text().splitlines():
        if not line or line.startswith("//"):
            continue
        kind, fields = line.rstrip(")").split("(")
        name, group, cmd, *versions = fields.split(", ")
        key = (int(group, 0) or 1, int(cmd, 0))
        if kind not in ("REQUIRED", "OPTIONAL") or key in rows or not 1 <= len(versions) <= 5:
            raise ValueError(line)
        rows[key] = name, kind == "REQUIRED", set(map(int, versions))
    if not rows:
        raise ValueError("empty AWDL contract")
    return rows


def admission(table, counts, rows):
    # iwx_read_firmware_file: API 77 also advertises bit 110. Its ADD_STA
    # and scan ABI select the legacy backend even with that capability set.
    if (table.get((1, 0x18)) == 12 and table.get((1, 0x0d)) == 15
            and table.get((3, 9), UNKNOWN) == UNKNOWN):
        return "legacy", []
    failures = []
    # Additional prerequisites of iwx_be::compatible, before listener setup.
    for key, name, versions in (((5, 0x18), "KEY", (1, 2)),
                                ((1, 0x0d), "SCAN", (17, 18))):
        if table.get(key, UNKNOWN) not in versions:
            failures.append(f"{name}={table.get(key, UNKNOWN)} expected {versions}")
    if table.get((3, 10), UNKNOWN) == UNKNOWN and table.get((3, 9)) != 2:
        failures.append("implicit STA v1 requires LINK v2")
    for key, (name, required, versions) in rows.items():
        version = table.get(key, UNKNOWN)
        if required and version not in versions:
            failures.append(f"{name}={version} expected {sorted(versions)}")
    if counts[0] <= MCAST_ID:
        failures.append(f"stations<={MCAST_ID}")
    if counts[1] <= LINK_ID:
        failures.append(f"links<={LINK_ID}")
    return "MLD" if not failures else "blocked", failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="fail on any rejected MLD image")
    args = parser.parse_args()
    rows = contracts()
    paths = sorted((ROOT / "firmware").glob("*.ucode"))
    print("firmware API CAP110 STA/LINK/BCN", *(r[0] for r in rows.values()), "vSTA")
    passed = mld = 0
    for path in paths:
        try:
            api, capable, counts, table = firmware(path)
        except (ValueError, struct.error) as exc:
            sys.exit(f"{path.name}: {exc}")
        backend, failures = admission(table, counts, rows) if capable else ("legacy", [])
        cells = []
        for key, (name, required, versions) in rows.items():
            version = table.get(key, UNKNOWN)
            value = "?" if version == UNKNOWN else str(version)
            if backend != "legacy" and name == "STA" and version == UNKNOWN:
                value = "?->1"
            if name == "RLC" and version == 3:
                value = "3/skip"
            cells.append(value if required or version in versions else value + "/unsupported")
        mld += backend != "legacy"
        passed += backend == "MLD"
        print(path.name, api, int(capable), "/".join(map(str, counts)), *cells,
              backend, ", ".join(failures) or ("PASS" if backend == "MLD" else "-"))
    print(f"{len(paths)} images, {passed}/{mld} MLD admitted, ?=UNKNOWN")
    return int(args.check and (not mld or passed != mld))


if __name__ == "__main__":
    sys.exit(main())
