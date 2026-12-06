#!/bin/bash

# Eric Wireless Tool: TUI health check, release helper, IO80211 ABI dumper, and anonymized diagnostics collector.
export LC_ALL=C COPYFILE_DISABLE=1
umask 077
wireless_log_level=debug

if [ "$(/usr/bin/uname -s)" != Darwin ]; then
    echo "Run this command on macOS."
    exit 1
fi

boot_build="$(/usr/bin/sw_vers -buildVersion)"
os_version="$(/usr/bin/sw_vers -productVersion)"
os_major="${os_version%%.*}"
arch_name="$(/usr/bin/uname -m)"
base="$(cd -- "$(dirname "$0")" && pwd)" || exit 1

if [ -t 1 ] && [ -z "${NO_COLOR:-}" ]; then
    C_RST=$'\033[0m'
    C_BOLD=$'\033[1m'
    C_DIM=$'\033[2m'
    # Project theme blue & colorblind-safe (Okabe-Ito inspired: blue / amber / vermilion)
    C_PRI=$'\033[1;38;5;39m'   # bold theme azure (title, action keys, [OK])
    C_INF=$'\033[38;5;38m'     # teal-blue ([INFO], subtle accents)
    C_WRN=$'\033[1;38;5;214m'  # amber-orange ([WARN], high contrast vs blue)
    C_ERR=$'\033[1;38;5;203m'  # vermilion ([CONFLICT], [ERR])
else
    C_RST='' C_BOLD='' C_DIM='' C_PRI='' C_INF='' C_WRN='' C_ERR=''
fi

clear_screen() {
    if [ -t 1 ]; then
        printf '\033[2J\033[H'
    fi
}

recommended_wifi_target() {
    case "$os_major" in
        14) echo "macOS 14.4+ (Sonoma)" ;;
        15) echo "macOS 15.4+ (Sequoia)" ;;
        26) echo "macOS 26.4+ (Tahoe)" ;;
        27) echo "macOS 27" ;;
        *)  echo "macOS $os_version (check Releases for matching build)" ;;
    esac
}

run_health_check() {
    local kexts boot_args bt_info wifi_info root_props
    local ok="${C_PRI}[OK]${C_RST}" warn="${C_WRN}[WARN]${C_RST}" bad="${C_ERR}[CONFLICT]${C_RST}" info="${C_INF}[INFO]${C_RST}"

    printf '%s=== Health Check (read-only) ===%s\n' "$C_PRI" "$C_RST"
    printf '  %s System: macOS %s (%s) | %s\n' "$info" "$os_version" "$boot_build" "$arch_name"
    printf '  %s Recommended Wi-Fi build: %s\n' "$info" "$(recommended_wifi_target)"
    printf '  %s Recommended Bluetooth:   Eric-BlueToolFixup (latest)\n' "$info"

    wifi_info="$(/usr/sbin/ioreg -r -c IOPCIDevice -d 2 2>/dev/null | /usr/bin/awk '
        /\+\-o / { intel=0; wireless=0; dev="" }
        /"vendor-id" = <86800000>/ { intel=1 }
        /"class-code" = <00800200>/ { wireless=1 }
        /"device-id" = </ {
            gsub(/.*<|>.*/, "", $0)
            dev = substr($0,3,2) substr($0,1,2)
        }
        intel && wireless && dev != "" {
            printf "8086:%s ", tolower(dev)
            intel=0; wireless=0; dev=""
        }
    ')"
    if [ -n "$wifi_info" ]; then
        printf '  %s Intel Wi-Fi PCI: %s\n' "$ok" "$wifi_info"
    else
        printf '  %s No Intel Wi-Fi PCI device (0x8086, class 0280) detected\n' "$warn"
    fi

    bt_info="$(/usr/sbin/ioreg -r -c IOUSBHostDevice -d 1 -w 0 2>/dev/null | /usr/bin/awk '
        /\+\-o / {
            if (is_intel) printf "0x8087:0x%04x port=%s\n", pid+0, (port=="" ? "unknown" : port)
            is_intel=0; pid=0; port=""
        }
        /"idVendor" = 32903/ { is_intel=1 }
        /"idProduct" = / { gsub(/.*= /, "", $0); pid=$0 }
        /"UsbConnector" = / { gsub(/.*= /, "", $0); port=$0 }
        END {
            if (is_intel) printf "0x8087:0x%04x port=%s\n", pid+0, (port=="" ? "unknown" : port)
        }
    ' | /usr/bin/head -n 1)"
    if [ -n "$bt_info" ]; then
        printf '  %s Intel Bluetooth USB: %s\n' "$ok" "$bt_info"
        case "$bt_info" in
            *port=255*) printf '  %s Bluetooth USB port is mapped as internal (Type 255)\n' "$ok" ;;
            *port=unknown*) printf '  %s Could not read UsbConnector; verify USB port is Type 255\n' "$warn" ;;
            *) printf '  %s Bluetooth USB port is NOT Type 255 (internal) — fix USBMap/UTBMap\n' "$warn" ;;
        esac
    else
        printf '  %s No Intel Bluetooth USB controller (0x8087) detected\n' "$warn"
    fi

    printf '\n%s--- Loaded Kexts & Conflicts ---%s\n' "$C_BOLD" "$C_RST"
    kexts="$(/usr/sbin/kextstat 2>/dev/null)"
    for entry in "as.vit9696.Lilu:Lilu" "com.zxystd.AirportItlwm:AirportItlwm" "com.zxystd.IntelBluetoothFirmware:IntelBluetoothFirmware" "as.acidanthera.BlueToolFixup:BlueToolFixup"; do
        local bid="${entry%%:*}" label="${entry##*:}" ver
        ver="$(printf '%s\n' "$kexts" | /usr/bin/awk -v id="$bid" '$6 == id { gsub(/[()]/, "", $7); print $7; exit }')"
        if [ -n "$ver" ]; then
            printf '  %s %-24s v%s\n' "$ok" "$label" "$ver"
        else
            printf '  %s %-24s not loaded\n' "$warn" "$label"
        fi
    done
    for conflict in "com.zxystd.IntelBTPatcher:IntelBTPatcher (conflicts with Eric-BlueToolFixup)" \
                    "com.zxystd.IntelBluetoothInjector:IntelBluetoothInjector (deprecated on macOS 12+)" \
                    "com.zxystd.itlwm:itlwm (conflicts with AirportItlwm)"; do
        local cid="${conflict%%:*}" cmsg="${conflict##*:}"
        if printf '%s\n' "$kexts" | /usr/bin/grep -q "$cid"; then
            printf '  %s %s is loaded — disable it in config.plist!\n' "$bad" "$cmsg"
        fi
    done

    printf '\n%s--- Boot Arguments & Runtime Status ---%s\n' "$C_BOLD" "$C_RST"
    boot_args="$(/usr/sbin/nvram boot-args 2>/dev/null | /usr/bin/sed 's/^boot-args[[:space:]]*//')"
    printf '  %s boot-args: %s\n' "$info" "${boot_args:-<empty>}"
    case " $boot_args " in
        *" -itlawdl "*) printf '  %s -itlawdl is active (AirDrop / Continuity Wi-Fi enabled)\n' "$ok" ;;
        *) printf '  %s -itlawdl not set (add -itlawdl if you use AirDrop / Instant Hotspot)\n' "$warn" ;;
    esac
    case " $boot_args " in
        *" -btlfxoff "*|*" -btlfxnointel "*) printf '  %s BlueToolFixup Intel patches disabled by boot-args\n' "$warn" ;;
    esac

    root_props="$(/usr/sbin/ioreg -rd1 -c IORegistryEntry 2>/dev/null | /usr/bin/grep -E '"BlueTool(AdvAddressHook|LocalKeys|IrkPatches|IrkPipeHooks|IrkAdds)"' | /usr/bin/sed 's/^[[:space:]]*/    /')"
    if [ -n "$root_props" ]; then
        printf '  %s BlueToolFixup runtime counters:\n%s\n' "$ok" "$root_props"
    fi
}

run_release_downloader() {
    if [ ! -w "$base" ]; then
        printf '%sError: %s is not writable. Move this command to a writable folder first.%s\n' "$C_ERR" "$base" "$C_RST"
        return 1
    fi
    local flavor outdir
    printf '%s=== Download Latest Releases (no EFI write) ===%s\n' "$C_PRI" "$C_RST"
    printf '  1) Release (daily use)\n  2) Debug (diagnostic logs)\n  Choose [1-2, default 1]: '
    IFS= read -r flavor || return 0
    case "${flavor:-1}" in
        1) flavor="Release" ;;
        2) flavor="Debug" ;;
        *) echo "Cancelled."; return 0 ;;
    esac
    outdir="$base/EricWireless-Downloads"
    /bin/mkdir -p "$outdir"
    /usr/bin/python3 - "$os_major" "$flavor" "$outdir" <<'PY'
import json, os, re, subprocess, sys, urllib.request

os_major, flavor, outdir = sys.argv[1], sys.argv[2], sys.argv[3]
headers = {"Accept": "application/vnd.github+json", "User-Agent": "EricWirelessTool/R21"}

def fetch_json(url):
    req = urllib.request.Request(url, headers=headers)
    with urllib.request.urlopen(req, timeout=15) as r:
        return json.loads(r.read().decode())

def pick_and_download(repo, pattern):
    try:
        rel = fetch_json(f"https://api.github.com/repos/Ersiter/{repo}/releases/latest")
    except Exception as e:
        print(f"  [WARN] Could not query {repo}: {e}")
        return
    tag = rel.get("tag_name", "?")
    assets = rel.get("assets", [])
    chosen = [a for a in assets if re.search(pattern, a["name"], re.I)]
    if not chosen:
        print(f"  [INFO] {repo} {tag}: no matching {flavor} asset for macOS {os_major}; open {rel.get('html_url')}")
        return
    a = chosen[0]
    dst = os.path.join(outdir, a["name"])
    print(f"  Downloading {repo} {tag} -> {a['name']} ...")
    rc = subprocess.run(["/usr/bin/curl", "-fL", "--progress-bar", "-o", dst, a["browser_download_url"]]).returncode
    if rc == 0 and subprocess.run(["/usr/bin/unzip", "-tq", dst], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0:
        print(f"  [OK] Saved & verified: {dst}")
    else:
        print(f"  [ERR] Download or ZIP check failed for {a['name']}")

pick_and_download("Eric-BlueToolFixup", rf"^BlueToolFixup-.*-{flavor}\.zip$")
pick_and_download("Eric-AirportItlwm", rf"macOS{os_major}.*-{flavor}\.zip$")
PY
    printf '\n%sInstall order in OpenCore Kernel -> Add:%s\n' "$C_BOLD" "$C_RST"
    printf '  1. Lilu.kext  2. IntelBluetoothFirmware.kext  3. BlueToolFixup.kext  4. AirportItlwm.kext\n'
    printf '  (Disable IntelBTPatcher.kext and IntelBluetoothInjector.kext.)\n'
}

run_abi_snapshot() {
    if [ ! -w "$base" ]; then
        printf '%sError: %s is not writable. Move this command to a writable folder first.%s\n' "$C_ERR" "$base" "$C_RST"
        return 1
    fi
    local kc="/System/Library/KernelCollections/BootKernelExtensions.kc"
    if [ ! -r "$kc" ]; then
        printf '%sError: %s not readable on this system.%s\n' "$C_ERR" "$kc" "$C_RST"
        return 1
    fi
    local outzip="$base/EricWireless-ABI-${os_version}-${boot_build}.zip"
    local tmpdir
    tmpdir="$(/usr/bin/mktemp -d "${TMPDIR:-/tmp}/EricWirelessABI.XXXXXX")" || return 1
    printf '%s=== IO80211 ABI Snapshot (no KDK, no sudo) ===%s\n' "$C_PRI" "$C_RST"
    printf '  Reading %s ...\n' "$kc"
    if /usr/bin/python3 - "$kc" "$tmpdir" "$os_version" "$boot_build" "$arch_name" <<'PY'
import bisect, os, re, struct, sys

kc_path, outdir, os_ver, build, arch = sys.argv[1:6]
kc = open(kc_path, "rb").read()

off0 = 0
if struct.unpack(">I", kc[:4])[0] == 0xcafebabe:
    n = struct.unpack(">I", kc[4:8])[0]
    for i in range(n):
        cpu, _sub, off, _size, _al = struct.unpack(">5I", kc[8 + 20 * i:28 + 20 * i])
        if cpu == 0x01000007:
            off0 = off
            break
    else:
        raise SystemExit("No x86_64 slice in BootKernelExtensions.kc")

magic, cpu, _sub, _ftype, ncmds, _sz, _fl, _res = struct.unpack_from("<8I", kc, off0)
if magic != 0xfeedfacf or cpu != 0x01000007:
    raise SystemExit("Unsupported BootKernelExtensions.kc Mach-O header")

outer_segs, entries = [], {}
p = off0 + 32
for _ in range(ncmds):
    cmd, cs = struct.unpack_from("<II", kc, p)
    if cmd == 0x19:
        name = kc[p + 8:p + 24].split(b"\0")[0].decode("utf-8", "replace")
        vm, vs, fo, fs = struct.unpack_from("<4Q", kc, p + 24)
        outer_segs.append((name, vm, vs, off0 + fo, fs))
    elif cmd == 0x80000035:
        vm, fo, stroff, _ = struct.unpack_from("<QQII", kc, p + 8)
        end = kc.index(b"\0", p + stroff)
        entries[kc[p + stroff:end].decode("utf-8", "replace")] = (vm, off0 + fo)
    p += cs

targets = {
    "com.apple.kernel",
    "com.apple.iokit.IO80211Family",
    "com.apple.iokit.IO80211FamilyLegacy",
    "com.apple.iokit.IONetworkingFamily",
    "com.apple.iokit.IOSkywalkFamily",
}
by_addr, io_syms = {}, []
for ename, (_vm, fo) in entries.items():
    if ename not in targets:
        continue
    m, _c, _s, _ft, nc, _, _, _ = struct.unpack_from("<8I", kc, fo)
    if m != 0xfeedfacf:
        continue
    q, symtab = fo + 32, None
    for _ in range(nc):
        cmd, cs = struct.unpack_from("<II", kc, q)
        if cmd == 0x2:
            symtab = struct.unpack_from("<4I", kc, q + 8)
        q += cs
    if not symtab:
        continue
    symoff, nsyms, stroff, _ = symtab
    symoff += off0
    stroff += off0
    for i in range(nsyms):
        n_strx, n_type, _n_sect, _desc, n_value = struct.unpack_from("<IBBHQ", kc, symoff + 16 * i)
        if not (n_type & 0xe0) and (n_type & 0x0e) == 0x0e and n_value:
            end = kc.index(b"\0", stroff + n_strx)
            nm = kc[stroff + n_strx:end].decode("utf-8", "replace")
            if nm:
                by_addr.setdefault(n_value, nm)
                if "IO80211Family" in ename:
                    io_syms.append((n_value, nm))

if not io_syms:
    raise SystemExit("IO80211Family not found in BootKernelExtensions.kc")

io_syms.sort()
addrs = [a for a, _ in io_syms]
base_vm = min(vm for _, vm, vs, _, _ in outer_segs if vs > 0)

def va_to_fo(va):
    for _n, vm, vs, fo, fs in outer_segs:
        if vm <= va < vm + min(vs, fs or vs):
            return fo + (va - vm)
    return None

want = re.compile(r"^IO80211(Controller|InfraProtocol|AWDLProtocol|SapProtocol|Interface|VirtualInterface)$")
dumped = 0
for a, nm in io_syms:
    if not nm.startswith("__ZTV"):
        continue
    m = re.match(r"(\d+)(\w+)", nm[5:])
    if not m:
        continue
    cname = m.group(2)[:int(m.group(1))]
    if not want.match(cname):
        continue
    idx = bisect.bisect_right(addrs, a)
    nxt = addrs[idx] if idx < len(addrs) else a + 16
    total = (nxt - a) // 8
    rows = ["-", "-"]
    unresolved = 0
    for k in range(2, total):
        fo = va_to_fo(a + 8 * k)
        if fo is None:
            rows.append("-")
            continue
        raw = struct.unpack_from("<Q", kc, fo)[0]
        if raw == 0:
            rows.append("-")
            continue
        tgt = raw if (raw >> 48) == 0xffff else (base_vm + (raw & 0x3fffffff))
        sym = by_addr.get(tgt)
        if not sym:
            unresolved += 1
            sym = f"@0x{tgt:x}"
        rows.append(sym)
    while len(rows) > 2 and rows[-1] == "-":
        rows.pop()
    with open(os.path.join(outdir, f"{cname}.vtable.txt"), "w") as f:
        f.write(f"# {cname}: {len(rows)} slots (0x{8 * len(rows):x} bytes)\n")
        for k, s in enumerate(rows):
            f.write(f"{k}\t0x{8 * k:x}\t{s}\n")
    print(f"  [OK] {cname}: {len(rows) - 2} slots (unresolved={unresolved})")
    dumped += 1

with open(os.path.join(outdir, "system.txt"), "w") as f:
    f.write(f"macOS {os_ver} ({build}) {arch}\n")
    f.write(f"classes={dumped}\n")

if dumped == 0:
    raise SystemExit("No IO80211 vtables dumped")
PY
    then
        /bin/rm -f "$outzip"
        (cd "$tmpdir" && /usr/bin/zip -qr "$outzip" .)
        /bin/rm -rf "$tmpdir"
        printf '\n  %s[OK]%s Saved: %s\n' "$C_PRI" "$C_RST" "$outzip"
        printf '  Safe to attach directly to a GitHub Issue (contains only Apple IO80211 vtable symbols).\n'
    else
        /bin/rm -rf "$tmpdir"
        printf '  %s[ERR]%s Failed to dump IO80211 ABI snapshot.\n' "$C_ERR" "$C_RST"
        return 1
    fi
}

show_tui_menu() {
    local subline
    subline="macOS $os_version ($boot_build) | $arch_name | $wireless_log_level"
    local a1 a2 a3 a4 a5 a6 a7 a8
    if [ -n "$C_PRI" ]; then
        a1=$'         \033[38;5;44m:-\033[38;5;39m+**##\033[38;5;33m###\033[38;5;27m#*\033[38;5;33m+:   \033[0m'
        a2=$'     \033[38;5;44m:=*%\033[38;5;39m%%#*\033[38;5;33m*+++\033[38;5;27m+**\033[38;5;33m##+   \033[0m'
        a3=$'  \033[38;5;44m.=#%*\033[38;5;39m+-:.    \033[38;5;44m..-\033[38;5;38m=\033[38;5;39m###\033[38;5;44m-\033[38;5;49m.  \033[0m'
        a4=$' \033[38;5;44m=%\033[38;5;39m*\033[38;5;44m-.    .-=*#%#\033[38;5;38m#\033[38;5;44m%%\033[38;5;38m##\033[38;5;43m#%\033[38;5;49m*:\033[0m'
        a5=$'\033[38;5;39m+\033[38;5;33m#\033[38;5;27m*=-:\033[38;5;39m.\033[38;5;44m=*%\033[38;5;39m%####+=:    \033[38;5;43m:#\033[38;5;49m%%\033[0m'
        a6=$'\033[38;5;33m:\033[38;5;27m=+**\033[38;5;39m#\033[38;5;44m%%\033[38;5;39m#*==-.     \033[38;5;49m.:=*%*:\033[0m'
        a7=$'    \033[38;5;39m=%##*=----\033[38;5;44m--++*%\033[38;5;49m%*=:  \033[0m'
        a8=$'     \033[38;5;39m=*#####\033[38;5;44m%%%#*+=:.     \033[0m'
    else
        a1='         :-+**######*+:   '
        a2='     :=*%%%#**++++**##+   '
        a3='  .=#%*+-:.    ..-=###-.  '
        a4=' =%*-.    .-=*#%##%%###%*:'
        a5='+#*=-:.=*%%####+=:    :#%%'
        a6=':=+**#%%#*==-.     .:=*%*:'
        a7='    =%##*=------++*%%*=:  '
        a8='     =*#####%%%#*+=:.     '
    fi
    while true; do
        clear_screen
        printf '\n'
        printf '  %s   %sEric Wireless Tool%s\n' "$a1" "$C_PRI" "$C_RST"
        printf '  %s   %s%s%s\n' "$a2" "$C_DIM" "$subline" "$C_RST"
        printf '  %s   %s--------------------------------------------------%s\n' "$a3" "$C_INF" "$C_RST"
        printf '  %s   %s1)%s Grab bug logs      %s(Wi-Fi, AirDrop, Hotspot & BT)%s\n' "$a4" "$C_PRI" "$C_RST" "$C_DIM" "$C_RST"
        printf '  %s   %s2)%s Quick pulse check  %s(read-only)%s\n' "$a5" "$C_PRI" "$C_RST" "$C_DIM" "$C_RST"
        printf '  %s   %s3)%s Fetch fresh kexts  %s(no EFI write)%s\n' "$a6" "$C_PRI" "$C_RST" "$C_DIM" "$C_RST"
        printf '  %s   %s4)%s Dump IO80211 ABI   %s(no KDK, for new macOS)%s\n' "$a7" "$C_PRI" "$C_RST" "$C_DIM" "$C_RST"
        printf '  %s   %s0)%s %sBye%s\n\n\n' "$a8" "$C_DIM" "$C_RST" "$C_DIM" "$C_RST"
        printf '  %sChoose [0-4]:%s ' "$C_INF" "$C_RST"
        IFS= read -r answer || exit 0
        case "$answer" in
            1) focus=all; break ;;
            2) clear_screen; run_health_check; printf '\nPress Enter to return to menu...'; IFS= read -r _ || exit 0 ;;
            3) clear_screen; run_release_downloader; printf '\nPress Enter to return to menu...'; IFS= read -r _ || exit 0 ;;
            4) clear_screen; run_abi_snapshot; printf '\nPress Enter to return to menu...'; IFS= read -r _ || exit 0 ;;
            0) clear_screen; exit 0 ;;
            *) printf '  %sPick 0, 1, 2, 3 or 4.%s\n' "$C_WRN" "$C_RST"; /bin/sleep 1 ;;
        esac
    done
}

focus=
case "${1:-}" in
    --all)       focus=all ;;
    --wireless)  focus=all ;;
    --bluetooth) focus=bluetooth ;;
    --check)     run_health_check; exit 0 ;;
    --abi)       run_abi_snapshot; exit 0 ;;
    "")          show_tui_menu ;;
    *)           echo "Usage: $0 [--all | --wireless | --bluetooth | --check | --abi]"; exit 1 ;;
esac

if [ "$(/usr/bin/id -u)" -ne 0 ]; then
    echo "Administrator access is used to collect wireless diagnostics."
    exec /usr/bin/sudo /bin/bash "$0" "--$focus"
fi

if [ ! -w "$base" ]; then
    echo "Move this command to a writable folder and try again."
    exit 1
fi
work="$(/usr/bin/mktemp -d "${TMPDIR:-/tmp}/EricWirelessDiagnostics.XXXXXX")" || exit 1
stream_pid=
timeline_pid=
mdns_pid=
mdns_drop_pid=
awdl_transport_pid=
hotspot_pids=()

stop_recording() {
    local pid
    local pids=()
    for pid in "${hotspot_pids[@]}"; do
        /bin/kill -TERM "$pid" 2>/dev/null
        pids+=("$pid")
    done
    for pid in "$stream_pid" "$timeline_pid" "$mdns_pid" "$mdns_drop_pid" "$awdl_transport_pid"; do
        if [ -n "$pid" ]; then
            /bin/kill "$pid" 2>/dev/null
            pids+=("$pid")
        fi
    done
    if [ "${#pids[@]}" -gt 0 ]; then
        /bin/sleep 1
        for pid in "${pids[@]}"; do
            if /bin/kill -0 "$pid" 2>/dev/null; then
                /bin/kill -KILL "$pid" 2>/dev/null
            fi
            wait "$pid" 2>/dev/null
        done
    fi
    stream_pid=
    timeline_pid=
    mdns_pid=
    mdns_drop_pid=
    awdl_transport_pid=
    hotspot_pids=()
}
trap 'stop_recording; /bin/rm -r -- "$work"' EXIT
trap 'exit 130' INT TERM

bounded() {
    (ulimit -f 512; "$@")
}
# Darwin ships Perl on the supported systems. Carry the deadline through exec.
deadline() {
    /usr/bin/perl -e 'alarm shift; exec @ARGV or die "$ARGV[0]: $!"' "$@"
}
stamp() {
    /bin/date '+%Y-%m-%d %H:%M:%S %z'
}

boot_build="$(/usr/bin/sw_vers -buildVersion)"
os_version="$(/usr/bin/sw_vers -productVersion)"
(
    ulimit -f 256
    echo "Report: $focus"
    stamp
    /usr/bin/sw_vers
    /usr/bin/uname -m -r
    /usr/sbin/sysctl kern.bootargs kern.boottime hw.model
    echo
    echo '[Loaded kext version and UUID]'
    /usr/bin/kmutil showloaded 2>&1 | /usr/bin/grep -iE 'Index|AirportItlwm|itlwm|Lilu|BlueToolFixup|BTLEAdvFixup|IntelBT|BrcmPatchRAM|IO80211|IOSkywalk|IOBluetooth'
    echo
    echo '[Boot source]'
    /usr/sbin/ioreg -p IODeviceTree -r -n chosen -d 1 -l -w 0 2>/dev/null |
        /usr/bin/grep -E '"(boot-path|boot-file|boot-device-path|boot-uuid)"'
    /usr/sbin/nvram opencore-version 2>/dev/null || :
    echo
    echo '[Wi-Fi PCI identity]'
    /usr/sbin/ioreg -p IOService -r -c IOPCIDevice -d 1 -l -w 0 2>/dev/null |
        /usr/bin/awk '
            function emit() { if (wireless) { print node; printf "%s", props } }
            /\+-o / { emit(); node=$0; props=""; wireless=0 }
            /"class-code" = <[[:xdigit:]][[:xdigit:]]800200>/ { wireless=1 }
            /"(vendor-id|device-id|subsystem-id|subsystem-vendor-id|class-code|IOName|model)"/ {
                props=props $0 "\n"
            }
            END { emit() }
        '
    echo
    echo '[System framework versions]'
    for name in IO80211Family IOSkywalkFamily IOBluetoothFamily; do
        printf '%s ' "$name"
        /usr/bin/plutil -extract CFBundleVersion raw -o - "/System/Library/Extensions/$name.kext/Contents/Info.plist" 2>/dev/null || echo unavailable
    done
    echo
    echo '[Adjacent package files]'
    for bundle in "$base"/AirportItlwm*.kext "$base"/BlueToolFixup.kext; do
        info="$bundle/Contents/Info.plist"
        [ -f "$info" ] || continue
        printf '%s ' "$(basename "$bundle")"
        /usr/bin/plutil -extract CFBundleVersion raw -o - "$info" 2>/dev/null || :
        binary="$(/usr/bin/plutil -extract CFBundleExecutable raw -o - "$info" 2>/dev/null)"
        [ -n "$binary" ] && /usr/bin/shasum -a 256 "$bundle/Contents/MacOS/$binary" | /usr/bin/awk '{ print $1 }'
    done
) > "$work/environment.txt" 2>&1

wifi_interfaces="$(/usr/sbin/networksetup -listallhardwareports 2>/dev/null |
    /usr/bin/awk '/Hardware Port: (Wi-Fi|AirPort)/ { getline; print $2 }')"

registry_state() {
    /usr/sbin/ioreg -p IOService -l -w 0 2>/dev/null |
        /usr/bin/grep -aE '"(AirportItlwm-[^"]+|AWDL[^"]*|ITLAWDL[^"]*|SoftAP[^"]*|BlueTool[^"]*|BTLEAdv[^"]*|BluetoothFirmwareVersion|WCLScanLast[^"]*)"[[:space:]]*=' |
        /usr/bin/cut -c 1-2500
}
snapshot() {
    stamp
    echo '[Wi-Fi, AWDL and SoftAP]'
    echo '[Driver properties]'
    registry_state
    if [ "$1" = after ]; then
        deadline 8 /usr/bin/wdutil info
    fi
    for interface in $wifi_interfaces awdl0 llw0 ap1; do
        /sbin/ifconfig "$interface" >/dev/null 2>&1 || continue
        deadline 3 /sbin/ifconfig -v "$interface"
        /usr/sbin/netstat -nI "$interface" -b
    done
    if [ "$focus" != bluetooth ] && /sbin/ifconfig awdl0 >/dev/null 2>&1; then
        echo '[Group memberships on awdl0]'
        deadline 3 /usr/sbin/netstat -ng -I awdl0 -v
    fi
    echo '[IPv6 neighbours, routes and AirDrop connections on awdl0/llw0]'
    /usr/sbin/ndp -an 2>&1 | /usr/bin/grep -E 'Neighbor|awdl0|llw0'
    /usr/sbin/netstat -rn -f inet6 2>&1 | /usr/bin/grep -E 'awdl0|llw0'
    /usr/sbin/ndp -np 2>&1 | /usr/bin/grep -A2 -E 'awdl0|llw0'
    /usr/sbin/netstat -an -p tcp 2>&1 | /usr/bin/grep -E '\.8770 '
    /usr/sbin/netstat -s -p tcp 2>&1 | /usr/bin/grep -E 'retransmit timeouts|connection requests|embryonic|listen queue'
    [ "$1" = before ] && return 0
    echo '[Bluetooth controller]'
    deadline 12 /usr/sbin/system_profiler -timeout 10 -detailLevel basic SPBluetoothDataType
}
save_snapshot() {
    local phase="$1" limit="$2" pid elapsed=0
    set -m
    (set +m; bounded snapshot "$phase") > "$work/$phase.txt" 2>&1 &
    pid=$!
    set +m
    while /bin/kill -0 "$pid" 2>/dev/null && [ "$elapsed" -lt "$limit" ]; do
        /bin/sleep 1
        elapsed=$((elapsed + 1))
    done
    if /bin/kill -0 "$pid" 2>/dev/null; then
        kill -KILL -- "-$pid" 2>/dev/null
        echo "Snapshot time limit reached. Partial output retained." >> "$work/$phase.txt"
    fi
    wait "$pid" 2>/dev/null
}
kernel_lines() {
    /sbin/dmesg 2>&1 | /usr/bin/grep -aiE 'itlwm|awdl|SoftAP|BlueToolFixup|btlfx|IntelBT|ibtfw|BTLEAdv|\[advsets\]|\[runtime\]|\[irklist\]|\[localkeys\]|\[spatial\]|\[a2dpcheck\]|\[pagein\]|permission|not permitted' |
        /usr/bin/tail -n 900
}

clear_screen
echo "Eric Wireless Diagnostics (R21) — outputs are automatically anonymized for GitHub Issues."
printf 'Describe the problem (and sending device for AirDrop/Hotspot): '
IFS= read -r problem
printf '%s\n' "$problem" > "$work/attempt.txt"
C_RST='' C_BOLD='' C_DIM='' C_PRI='' C_INF='' C_WRN='' C_ERR='' run_health_check > "$work/health-check.txt" 2>&1
echo "Saving initial interface state..."
save_snapshot before 5
bounded kernel_lines > "$work/kernel-before.txt" 2>&1

predicate='process IN {"bluetoothd","wifid","airportd","wifip2pd","sharingd","rapportd","nearbyd","eapolclient","IPConfiguration"} OR (process == "kernel" AND (eventMessage CONTAINS[c] "itlwm" OR eventMessage CONTAINS[c] "awdl" OR eventMessage CONTAINS[c] "btlfx" OR eventMessage CONTAINS[c] "BlueToolFixup" OR eventMessage CONTAINS[c] "IntelBT" OR eventMessage CONTAINS[c] "[advsets]" OR eventMessage CONTAINS[c] "[runtime]" OR eventMessage CONTAINS[c] "[irklist]" OR eventMessage CONTAINS[c] "[localkeys]" OR eventMessage CONTAINS[c] "[spatial]" OR eventMessage CONTAINS[c] "[pagein]"))'
stream_level="$wireless_log_level"
if [ "$focus" = bluetooth ]; then
    stream_level=info
    predicate="$predicate"' OR (process IN {"coreaudiod","Music","FL Studio"} AND (eventMessage CONTAINS[c] "route" OR eventMessage CONTAINS[c] "output" OR eventMessage CONTAINS[c] "device"))'
else
    predicate="$predicate"' OR process == "configd" OR subsystem BEGINSWITH[c] "com.apple.wifi" OR (process == "mDNSResponder" AND (eventMessage CONTAINS[c] "awdl0" OR eventMessage CONTAINS[c] "_airdrop._tcp")) OR (process == "coreaudiod" AND (eventMessage CONTAINS[c] "route" OR eventMessage CONTAINS[c] "output"))'
fi
if [ "$focus" != bluetooth ]; then
    if [ -z "$wifi_interfaces" ]; then
        echo "No Wi-Fi interface found. Saving wireless diagnostics without a host packet capture."
    fi
    for interface in $wifi_interfaces; do
        capture_log="$work/hotspot-$interface-capture.txt"
        /usr/sbin/tcpdump -p -ni "$interface" -s 0 -U \
            -w "$work/hotspot-$interface.pcap" '(udp and (port 67 or port 68)) or ether proto 0x888e' \
            > "$capture_log" 2>&1 &
        pid=$!
        hotspot_pids+=("$pid")
        for attempt in 1 2 3 4 5 6 7 8 9 10; do
            /usr/bin/grep -q 'listening on' "$capture_log" && break
            /bin/kill -0 "$pid" 2>/dev/null || break
            /bin/sleep 0.2
        done
        if ! /usr/bin/grep -q 'listening on' "$capture_log"; then
            echo "Host packet capture unavailable on $interface. Saving the other diagnostics."
        fi
    done
fi
printf 'Start: %s\n' "$(stamp)" >> "$work/attempt.txt"
/usr/bin/log stream --level "$stream_level" --style compact --predicate "$predicate" \
    > "$work/live.txt" 2>&1 &
stream_pid=$!
(
    while :; do
        stamp
        for interface in $wifi_interfaces awdl0; do
            /usr/sbin/netstat -nI "$interface" -b 2>&1 | /usr/bin/tail -n 2
        done
        registry_state | /usr/bin/grep -aE 'Listener|Peer|AirDrop|Frame|Data|AWDL(FwGroup|Rx(Group|Dropped)|Listen(Rx|ByChan)|Roc(Started|Ended|Rx|LastUs))|Status|Error|Scan|Join|Associate|Country|WCL' |
            /usr/bin/cut -c 1-250
        /bin/sleep 5
    done
) > "$work/timeline.txt" 2>&1 &
timeline_pid=$!

if [ "$focus" != bluetooth ]; then
    (
        while ! /sbin/ifconfig awdl0 >/dev/null 2>&1; do
            /bin/sleep 1
        done
        exec /usr/sbin/tcpdump -p -ni awdl0 -evl -s 0 'udp port 5353'
    ) > "$work/awdl-mdns.txt" 2>&1 &
    mdns_pid=$!
    /usr/sbin/tcpdump -ni droptap -l -k ID -Q 'if=awdl0 and dir=in' 'udp dst port 5353' \
        > "$work/awdl-mdns-drops.txt" 2>&1 &
    mdns_drop_pid=$!
    if [ "$stream_level" = debug ]; then
        (
            while ! /sbin/ifconfig awdl0 >/dev/null 2>&1; do
                /bin/sleep 1
            done
            exec /usr/sbin/tcpdump -p -ni awdl0 -tttt -el -s 128 'tcp or (udp and not port 5353)'
        ) > "$work/awdl-transport.txt" 2>&1 &
        awdl_transport_pid=$!
    fi
fi

echo "Recording now."
case "$focus" in
    bluetooth) echo "Open System Settings > Bluetooth. Put a nearby device in pairing mode and wait about 30 seconds." ;;
    *)         echo "Reproduce the problem once (Wi-Fi / AirDrop / Hotspot / Bluetooth) and wait for the result." ;;
esac
echo "Type a short event label and press Enter to timestamp it. Empty Enter finishes."
echo "Optional event labels include hotspot-selected, bluetooth-off, hotspot-gone and watch-sleep-focus-on/off."
record_end=$((SECONDS + 120))
while [ "$SECONDS" -lt "$record_end" ]; do
    IFS= read -r -t "$((record_end - SECONDS))" marker || break
    [ -n "$marker" ] || break
    printf 'Event: %s %s\n' "$(stamp)" "$marker" >> "$work/attempt.txt"
done
echo "Recording finished. Saving the final snapshot and ZIP..."
if /bin/kill -0 "$stream_pid" 2>/dev/null; then
    printf 'Unified log stream (%s) remained active through the recording window.\n' "$stream_level" >> "$work/attempt.txt"
else
    wait "$stream_pid" 2>/dev/null
    stream_status=$?
    stream_pid=
    stream_note="Unified log stream ($stream_level) ended early (exit $stream_status). Partial output retained in live.txt."
    printf '%s\n' "$stream_note" >> "$work/attempt.txt"
    printf '%s\n' "$stream_note"
fi
stop_recording
printf 'End: %s\n' "$(stamp)" >> "$work/attempt.txt"
if /usr/bin/grep -Eq 'SFAutoUnlockErrorDomain Code=204([[:space:]]|$)' "$work/live.txt"; then
    watch_note='Apple Watch approval reported error 204. Check Sleep Focus on the Watch and turn it off before retrying.'
    printf '%s\n' "$watch_note" >> "$work/attempt.txt"
    printf '%s\n' "$watch_note"
fi
save_snapshot after 25
bounded kernel_lines > "$work/kernel-after.txt" 2>&1

if [ "$focus" != bluetooth ]; then
    {
        echo 'Host DHCP/EAPOL capture on Wi-Fi interfaces'
        [ -n "$wifi_interfaces" ] || echo 'Unavailable. No Wi-Fi interface was found.'
        for interface in $wifi_interfaces; do
            pcap="$work/hotspot-$interface.pcap"
            echo "[$interface]"
            if [ -s "$pcap" ]; then
                /usr/sbin/tcpdump -tttt -nnevv -r "$pcap" > "$work/hotspot-$interface-decoded.txt" 2>&1
                /usr/bin/awk '/^[0-9][0-9][0-9][0-9]-/ { n++ } END { print n+0, "packets decoded from PCAP" }' \
                    "$work/hotspot-$interface-decoded.txt"
                /bin/rm -f -- "$pcap"
            else
                echo 'No PCAP was written.'
            fi
            /bin/cat "$work/hotspot-$interface-capture.txt"
        done
        awdl_captures=(awdl-mdns awdl-mdns-drops)
        if [ "$stream_level" = debug ]; then
            awdl_captures+=(awdl-transport)
        fi
        for capture in "${awdl_captures[@]}"; do
            echo "[$capture]"
            if [ -s "$work/$capture.txt" ]; then
                /usr/bin/grep -E 'listening on|packets? (captured|received|dropped)|tcpdump:' "$work/$capture.txt"
            else
                echo 'Capture did not start during the recording window.'
            fi
        done
    } > "$work/capture-status.txt" 2>&1
    # ioreg renders each firmware trace as one long line.
    /usr/sbin/ioreg -p IOService -l -w 0 2>/dev/null |
        /usr/bin/grep -aE '"AirportItlwm-(Hotspot(Tx|Rx149)|AssocTx)"[[:space:]]*=' > "$work/hotspot-frames.txt"
fi

patch_predicate='eventMessage CONTAINS[c] "[advsets]" OR eventMessage CONTAINS[c] "[runtime]" OR eventMessage CONTAINS[c] "[irklist]" OR eventMessage CONTAINS[c] "[localkeys]" OR eventMessage CONTAINS[c] "[spatial]" OR eventMessage CONTAINS[c] "[a2dpcheck]" OR eventMessage CONTAINS[c] "[pagein]" OR eventMessage CONTAINS[c] "BlueToolFixup" OR eventMessage CONTAINS[c] "enableExtendedAdvertising" OR eventMessage CONTAINS[c] "support for extended scans"'
bounded deadline 15 /usr/bin/log show --last boot --info --style compact --predicate "$patch_predicate" > "$work/patches.txt" 2>&1

if [ "$focus" != bluetooth ] && { [ -z "$wifi_interfaces" ] ||
    /usr/bin/grep -qi 'No Wi-Fi hardware installed' "$work/after.txt" ||
    ! /usr/bin/grep -qi 'com.zxystd.AirportItlwm' "$work/environment.txt"; }; then
    load_predicate='eventMessage CONTAINS[c] "itlwm" OR eventMessage CONTAINS[c] "IOPCIEDeviceWrapper" OR eventMessage CONTAINS[c] "IO80211Family" OR eventMessage CONTAINS[c] "IOSkywalkFamily" OR (process == "kernel" AND eventMessage CONTAINS[c] "iwm:")'
    bounded deadline 15 /usr/bin/log show --last boot --info --debug --style compact --predicate "$load_predicate" > "$work/kext-load.txt" 2>&1
    /usr/sbin/ioreg -p IOService -r -c IOPCIEDeviceWrapper -d 2 -w 0 > "$work/wifi-binding.txt" 2>&1
fi

bounded deadline 8 /usr/sbin/system_profiler -timeout 6 -detailLevel basic SPAudioDataType > "$work/audio-devices.txt" 2>&1
/usr/bin/find /Library/Logs/DiagnosticReports -maxdepth 2 -type f -mtime -2 \
        -iname '*bluetoothd*.ips' -exec /usr/bin/stat -f '%m %N' {} + 2>/dev/null |
    /usr/bin/sort -rn | /usr/bin/head -n 3 | while IFS= read -r row; do
        report="${row#* }"
        printf '\n--- %s ---\n' "$(basename "$report")"
        /usr/bin/head -c 131072 "$report"
    done > "$work/bluetoothd-crashes.txt"
/usr/bin/find /Library/Logs/DiagnosticReports -maxdepth 2 -type f -mtime -2 \
        \( -name '*.panic' -o -name 'panic-full*.ips' \) -exec /usr/bin/stat -f '%m %N' {} + 2>/dev/null |
    /usr/bin/sort -rn | /usr/bin/head -n 3 | while IFS= read -r row; do
        report="${row#* }"
        if /usr/bin/grep -aqiE 'AirportItlwm|BlueToolFixup|IntelBTPatcher|IO80211AWDL' "$report"; then
            printf '\n--- %s ---\n' "$(basename "$report")"
            /usr/bin/head -c 131072 "$report"
        fi
    done > "$work/wireless-panics.txt"

anonymize_diagnostics() {
    local user_name comp_name local_host
    user_name="${SUDO_USER:-$(/usr/bin/id -un 2>/dev/null)}"
    comp_name="$(/usr/sbin/scutil --get ComputerName 2>/dev/null || :)"
    local_host="$(/usr/sbin/scutil --get LocalHostName 2>/dev/null || :)"
    /usr/bin/python3 - "$work" "$user_name" "$comp_name" "$local_host" <<'PY'
import pathlib, re, sys

work = pathlib.Path(sys.argv[1])
user_name, comp_name, local_host = sys.argv[2], sys.argv[3], sys.argv[4]

# Preserve OUI (first 3 octets) so vendor / random-address semantics stay debuggable,
# and preserve the well-known AWDL BSSID 00:25:00:ff:94:73.
mac_re = re.compile(r'\b([0-9a-fA-F]{2}:[0-9a-fA-F]{2}:[0-9a-fA-F]{2}):([0-9a-fA-F]{2}:[0-9a-fA-F]{2}:[0-9a-fA-F]{2})\b')
ssid_re = re.compile(r'(?i)(\b(?:SSID|BSSID|Network Name)\s*[:=]\s*)([^\r\n]+)')
users_re = re.compile(r'/Users/[^/\s"\']+');

def mask_mac(m):
    full = m.group(0).lower()
    if full in ("00:25:00:ff:94:73", "ff:ff:ff:ff:ff:ff", "00:00:00:00:00:00"):
        return m.group(0)
    return m.group(1) + ":xx:xx:xx"

for p in work.glob("*.txt"):
    try:
        txt = p.read_text(errors="replace")
    except Exception:
        continue
    txt = users_re.sub("/Users/<USER>", txt)
    if user_name and len(user_name) >= 3:
        txt = txt.replace(user_name, "<USER>")
    for host in (comp_name, local_host):
        if host and len(host) >= 3:
            txt = txt.replace(host, "<HOST>")
    txt = ssid_re.sub(lambda m: m.group(1) + "<REDACTED>", txt)
    txt = mac_re.sub(mask_mac, txt)
    p.write_text(txt)
PY
}
anonymize_diagnostics

split_for_upload() {
    local source="$1" name="${1##*/}" chunk part
    # Wrap each piece as a standard ZIP so issue attachments accept every part.
    /usr/bin/split -b 23000000 -a 3 "$source" "$work/$name.chunk-" || return 1
    for chunk in "$work/$name".chunk-*; do
        part="$work/${name%.zip}-part-${chunk##*-}.zip"
        /usr/bin/zip -q -0 -X -j "$part" "$chunk" || return 1
        [ "$(/usr/bin/stat -f %z "$part")" -lt 24000000 ] || return 1
        /usr/bin/unzip -tq "$part" >/dev/null || return 1
        if [ -n "${SUDO_UID:-}" ]; then
            /usr/sbin/chown "$SUDO_UID:${SUDO_GID:-0}" "$part" || return 1
        fi
    done
    for part in "$work/${name%.zip}"-part-*.zip; do
        /bin/mv -- "$part" "$base/" || return 1
        printf 'Ready to attach to GitHub Issues: %s\n' "$base/${part##*/}"
    done
}

archive="$base/EricWirelessDiagnostics-$boot_build-$(/bin/date +%Y%m%d-%H%M%S)-${work##*.}.zip"
if ! /usr/bin/zip -q -9 -X -j "$archive" "$work"/*; then
    echo "Archive could not be written."
    exit 1
fi
bytes="$(/usr/bin/stat -f %z "$archive")"
/bin/chmod 600 "$archive"
if [ -n "${SUDO_UID:-}" ]; then
    /usr/sbin/chown "$SUDO_UID:${SUDO_GID:-0}" "$archive"
fi
if [ "$bytes" -ge 24000000 ]; then
    if split_for_upload "$archive"; then
        /bin/rm -f -- "$archive"
        echo "Attach every ZIP part together in your GitHub Issue."
        exit 0
    fi
    echo "Could not create all upload parts. The complete ZIP is saved below."
fi
printf 'Ready to attach to GitHub Issues: %s (%s bytes)\n' "$archive" "$bytes"
