#!/usr/bin/env python3
"""Check the bundled IWX firmware against all four driver role contracts."""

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


ROLES = ("Station", "AWDL", "SoftAP", "WFD")
APIS = (77, 89, 100, 107, 110)


def contracts():
    commands = {"Legacy": {}, "Mld": {}}
    limits = {}
    for number, line in enumerate((HAL / "iwx_role_fw.def").read_text().splitlines(), 1):
        line = line.partition("//")[0].strip()
        if not line:
            continue
        match = re.fullmatch(r"FW_(ROLE|LIMIT)\((.*)\)", line)
        if not match:
            raise ValueError(f"bad contract line {number}")
        backend, name, *fields = (s.strip() for s in match[2].split(","))
        rows = commands[backend]
        if match[1] == "LIMIT":
            if name not in ROLES or len(fields) != 3 or (backend, name) in limits:
                raise ValueError(f"invalid limit at line {number}")
            limits[backend, name] = tuple(map(int, fields))
            continue
        key = tuple(int(v, 0) for v in fields[:2])
        policies = fields[2:6]
        versions = tuple(map(int, fields[6:]))
        if (key in rows or len(policies) != 4 or
                set(policies) - {"REQUIRED", "OPTIONAL", "SKIP"} or
                len(versions) not in ((1, 6) if backend == "Legacy" else (5, 6))):
            raise ValueError(f"invalid command at line {number}")
        rows[key] = name, policies, versions
    if len(limits) != 8 or not all(commands.values()):
        raise ValueError("incomplete contract")
    return commands, limits


def admission(api, capable, counts, table, contract):
    if api not in APIS or (api != 77 and not capable):
        raise ValueError(f"unsupported API/capability {api}/{int(capable)}")
    backend = "Legacy" if api == 77 else "Mld"
    commands, limits = contract
    reasons = {role: [] for role in ROLES}
    for role in ROLES:
        for field, have, need in zip(("stations", "links", "beacons"), counts,
                                     limits[backend, role]):
            if have < need:
                reasons[role].append(f"{field}={have}<{need}")
    for key, (name, policies, versions) in commands[backend].items():
        allowed = {versions[APIS.index(api)]}
        if len(versions) == 6 and versions[int(backend == "Mld")] in allowed:
            allowed.add(versions[5])
        actual = table.get(key, UNKNOWN)
        if actual in allowed:
            continue
        if actual != UNKNOWN:
            raise ValueError(f"unsupported {name} v{actual}, expected {sorted(allowed)}")
        for role, policy in zip(ROLES, policies):
            if policy == "REQUIRED":
                reasons[role].append(f"missing {name}")
    if reasons["Station"]:
        raise ValueError("unsupported Station profile: " + ", ".join(reasons["Station"]))
    return backend, reasons


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="fail on invalid or incomplete bundle")
    args = parser.parse_args()
    contract = contracts()
    paths = sorted((ROOT / "firmware").glob("*.ucode"))
    groups = {}
    invalid = available = 0
    seen = set()
    for path in paths:
        try:
            api, capable, counts, table = firmware(path)
            backend, reasons = admission(api, capable, counts, table, contract)
        except (ValueError, struct.error) as exc:
            invalid += 1
            print(f"{path.name}: INVALID: {exc}", file=sys.stderr)
            continue
        seen.add(api)
        status = tuple("N/A" if reasons[r] else "PASS" for r in ROLES)
        available += status.count("PASS")
        for role, why in reasons.items():
            if why:
                print(f"{path.name}: {role} unavailable: {', '.join(why)}")
        group = api, backend, tuple(counts), status
        groups[group] = groups.get(group, 0) + 1
    print("API  Backend  Images  STA/LINK/BCN  Station  AWDL  SoftAP  WFD")
    for (api, backend, counts, status), n in sorted(groups.items()):
        resources = "/".join(map(str, counts))
        print(f"{api:3}  {backend:7}  {n:6}  {resources:12}  {status[0]:7}  "
              f"{status[1]:4}  {status[2]:6}  {status[3]}")
    print(f"{len(paths) - invalid}/{len(paths)} images verified, "
          f"{available}/{4 * len(paths)} roles available, {invalid} invalid")
    if args.check and (invalid or len(paths) != 24 or seen != set(APIS)):
        sys.exit("expected 24 valid images covering all five APIs")


if __name__ == "__main__":
    sys.exit(main())
