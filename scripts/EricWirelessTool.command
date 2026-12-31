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

ui_header() {
    local title="$1" sub="$2"
    printf '\n'
    printf '  %sEric Wireless Tool%s  %s/%s  %s%s%s\n' "$C_PRI" "$C_RST" "$C_DIM" "$C_RST" "$C_BOLD" "$title" "$C_RST"
    if [ -n "$sub" ]; then
        printf '  %s%s%s\n' "$C_DIM" "$sub" "$C_RST"
    fi
    printf '  %s--------------------------------------------------------------------%s\n\n' "$C_INF" "$C_RST"
}

ui_section() {
    printf '\n  %s[%s]%s\n' "$C_INF" "$1" "$C_RST"
}

ui_pause() {
    printf '\n  %sPress Enter to return to menu...%s' "$C_INF" "$C_RST"
    IFS= read -r _ || exit 0
}

# Read a line while allowing ESC to cancel immediately (returns 2 on ESC, 0 on Enter).
# Uses Python termios + select so macOS Bash 3.2 never leaves TTY echo disabled or rejects 0.05s timeout.
read_line_or_esc() {
    REPLY_LINE=""
    if [ ! -t 0 ]; then
        IFS= read -r REPLY_LINE || return 1
        [ "$REPLY_LINE" = $'\x1b' ] && return 2
        return 0
    fi
    local out rc=0
    out="$(/usr/bin/python3 - <<'PY' 3>&1
import os, select, sys, termios, tty

fd = os.open("/dev/tty", os.O_RDWR)
old = termios.tcgetattr(fd)
buf = []
try:
    # Keep a Return queued while the Python interpreter was starting.
    tty.setraw(fd, termios.TCSANOW)
    while True:
        b = os.read(fd, 1)
        if not b:
            sys.exit(1)
        if b == b"\x1b":
            # Drain arrow/function key sequences if another byte arrives within 50ms
            if select.select([fd], [], [], 0.05)[0]:
                os.read(fd, 8)
                continue
            os.write(fd, b"\r\n")
            sys.exit(2)
        if b in (b"\r", b"\n"):
            os.write(fd, b"\r\n")
            break
        if b == b"\x03":
            os.write(fd, b"\r\n")
            sys.exit(2)
        if b in (b"\x7f", b"\x08"):
            if buf:
                buf.pop()
                os.write(fd, b"\b \b")
            continue
        # Decode UTF-8 multi-byte characters cleanly
        first = b[0]
        if first >= 0x80:
            need = 1 if (first & 0xE0) == 0xC0 else (2 if (first & 0xF0) == 0xE0 else 3)
            b += os.read(fd, need)
        ch = b.decode("utf-8", "ignore")
        if ch and ch >= " ":
            buf.append(ch)
            os.write(fd, ch.encode("utf-8"))
finally:
    termios.tcsetattr(fd, termios.TCSADRAIN, old)
    os.close(fd)

os.write(3, "".join(buf).encode("utf-8"))
PY
)" || rc=$?
    REPLY_LINE="$out"
    return "$rc"
}

detect_airportitlwm_build() {
    local cls out
    for cls in AirportItlwmSkywalkInterface IO80211Interface AirportItlwm; do
        out="$(/usr/sbin/ioreg -rc "$cls" -d 1 -w 0 2>/dev/null | /usr/bin/sed -En 's/.*"IO80211DriverVersion" = "[^"]*_(FIX[0-9]+[-_][0-9]{8}|[0-9]{8}-[[:xdigit:]]{7,40}).*/\1/p' | /usr/bin/head -n 1)"
        if [ -n "$out" ]; then
            printf '%s\n' "$out"
            return 0
        fi
    done
}

case "$os_version." in
    14.[0-3].*) wifi_range=14.0-14.3 ;;
    14.*)       wifi_range=14.4-14.x ;;
    15.[01].*)  wifi_range=unsupported ;;
    15.[23].*)  wifi_range=15.2-15.3 ;;
    15.*)       wifi_range=15.4-15.x ;;
    26.[0-3].*) wifi_range=26.0-26.3 ;;
    26.*)       wifi_range=26.4-26.x ;;
    27.*)       wifi_range=27.x ;;
    *)          wifi_range=unknown ;;
esac

recommended_wifi_target() {
    case "$wifi_range" in
        unsupported) echo "Unsupported macOS $os_version (Sequoia requires 15.2+)" ;;
        unknown) echo "macOS $os_version (check Releases for matching build)" ;;
        *) echo "macOS $wifi_range" ;;
    esac
}

masked_intel_wifi() {
    # DNET replaces PCI properties. In compatible, the subsystem ID precedes the device ID.
    /usr/sbin/ioreg -p IODeviceTree -r -c IOPCIDevice -d 1 -lw0 2>/dev/null | /usr/bin/awk '
        function emit() {
            if (vendor && device && masked && id && path)
                print id, path
        }
        /\+-o / { emit(); vendor=device=masked=0; id=path="" }
        /"vendor-id" = <ffff0000>/ { vendor=1 }
        /"device-id" = <ffff0000>/ { device=1 }
        /"class-code" = <ffffffff>/ { masked=1 }
        /"compatible" = / {
            line=tolower($0)
            if (match(line, /"pci8086,[0-9a-f]{1,4}","pciclass,0280[0-9a-f]{2}"/)) {
                id=substr(line,RSTART+9,4)
                sub(/".*/, "", id)
            }
        }
        /"acpi-path" = "IOACPIPlane:\/_SB\// {
            path=$NF
            sub(/^"IOACPIPlane:\//, "", path)
            gsub(/@[[:xdigit:],]+|"/, "", path)
            gsub(/\//, ".", path)
        }
        END { emit() }
    '
}

run_health_check() {
    local kexts boot_args bt_info wifi_info root_props drv_build masked_wifi dev path
    local ok="${C_PRI}[OK]${C_RST}" warn="${C_WRN}[WARN]${C_RST}" bad="${C_ERR}[CONFLICT]${C_RST}" info="${C_INF}[INFO]${C_RST}"
    health_issues=0

    ui_header "Quick Pulse Check" "macOS $os_version ($boot_build) | $arch_name | read-only"
    printf '  %s System: macOS %s (%s) | %s\n' "$info" "$os_version" "$boot_build" "$arch_name"
    printf '  %s Recommended Wi-Fi build: %s\n' "$info" "$(recommended_wifi_target)"
    printf '  %s Recommended Bluetooth:   Eric-BlueToolFixup (latest)\n' "$info"

    ui_section "Hardware"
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
    masked_wifi="$(masked_intel_wifi)"
    if [ -n "$masked_wifi" ]; then
        while read -r dev path; do
            printf '  %s Intel Wi-Fi 8086:%s at %s is masked (ffff:ffff). Check ACPI > Add for a network disable SSDT in the boot EFI.\n' "$bad" "$dev" "$path"
        done <<< "$masked_wifi"
        health_issues=$((health_issues + 1))
    fi
    if [ -n "$wifi_info" ]; then
        printf '  %s Intel Wi-Fi PCI: %s\n' "$ok" "$wifi_info"
    elif [ -z "$masked_wifi" ]; then
        printf '  %s No Intel Wi-Fi PCI device (0x8086, class 0280) detected\n' "$warn"
    fi

    bt_info="$(/usr/sbin/ioreg -r -c IOUSBHostDevice -d 1 -w 0 2>/dev/null | /usr/bin/awk '
        function emit() {
            if (is_intel) printf "0x8087:0x%04x %s\n", pid+0, (loc=="" ? "none" : loc)
        }
        /\+\-o / { emit(); is_intel=0; pid=0; loc="" }
        /"idVendor" = 32903/ { is_intel=1 }
        /"idProduct" = / { v=$0; gsub(/.*= /, "", v); pid=v }
        /"locationID" = / { v=$0; gsub(/.*= /, "", v); loc=v }
        END { emit() }
    ' | /usr/bin/head -n 1)"
    if [ -n "$bt_info" ]; then
        bt_id="${bt_info%% *}"
        bt_loc="${bt_info#* }"
        bt_port="unknown"
        bt_port_name=""
        if [ -n "$bt_loc" ] && [ "$bt_loc" != "none" ]; then
            bt_port_hit="$(for cls in AppleUSB20XHCIPort AppleUSBXHCIPort AppleUSB30XHCIPort; do
                /usr/sbin/ioreg -r -c "$cls" -d 1 -w 0 2>/dev/null
            done | /usr/bin/awk -v target="$bt_loc" '
                function emit() {
                    if (loc == target) {
                        val = (conn != "" ? conn : ptype)
                        print name "|" (val == "" ? "unknown" : val)
                    }
                }
                /\+\-o / {
                    emit()
                    name=$2; sub(/@.*/, "", name)
                    loc=""; conn=""; ptype=""
                }
                /"locationID" = / { v=$0; gsub(/.*= /, "", v); loc=v }
                /"UsbConnector" = / { v=$0; gsub(/.*= /, "", v); conn=v }
                /"usb-port-type" = / { v=$0; gsub(/.*= /, "", v); ptype=v }
                END { emit() }
            ' | /usr/bin/head -n 1)"
            if [ -n "$bt_port_hit" ]; then
                bt_port_name="${bt_port_hit%%|*}"
                bt_port="${bt_port_hit#*|}"
            fi
        fi
        if [ -n "$bt_port_name" ]; then
            printf '  %s Intel Bluetooth USB: %s %s port=%s\n' "$ok" "$bt_id" "$bt_port_name" "$bt_port"
        else
            printf '  %s Intel Bluetooth USB: %s port=%s\n' "$ok" "$bt_id" "$bt_port"
        fi
        case "$bt_port" in
            255) printf '  %s Bluetooth USB port is mapped as internal (Type 255)\n' "$ok" ;;
            unknown) printf '  %s Could not read UsbConnector from parent USB port; verify Type 255\n' "$warn" ;;
            *) printf '  %s Bluetooth USB port is NOT Type 255 (internal) — fix USBMap/UTBMap\n' "$warn" ;;
        esac
    else
        printf '  %s No Intel Bluetooth USB controller (0x8087) detected\n' "$warn"
    fi

    ui_section "Loaded Kexts & Conflicts"
    kexts="$(/usr/sbin/kextstat 2>/dev/null)"
    drv_build="$(detect_airportitlwm_build)"
    for entry in "as.vit9696.Lilu:Lilu" "com.zxystd.AirportItlwm:AirportItlwm" "com.zxystd.IntelBluetoothFirmware:IntelBluetoothFirmware" "as.acidanthera.BlueToolFixup:BlueToolFixup"; do
        local bid="${entry%%:*}" label="${entry##*:}" ver extra=""
        ver="$(printf '%s\n' "$kexts" | /usr/bin/awk -v id="$bid" '$6 == id { gsub(/[()]/, "", $7); print $7; exit }')"
        if [ "$label" = "AirportItlwm" ] && [ -n "$drv_build" ]; then
            extra=" ${C_DIM}(${drv_build})${C_RST}"
        fi
        if [ -n "$ver" ]; then
            printf '  %s %-24s v%s%s\n' "$ok" "$label" "$ver" "$extra"
        else
            printf '  %s %-24s %snot loaded%s\n' "$warn" "$label" "$C_DIM" "$C_RST"
            health_issues=$((health_issues + 1))
        fi
    done
    for conflict in "com.zxystd.IntelBTPatcher:IntelBTPatcher (conflicts with Eric-BlueToolFixup)" \
                    "com.zxystd.IntelBluetoothInjector:IntelBluetoothInjector (deprecated on macOS 12+)" \
                    "com.zxystd.itlwm:itlwm (conflicts with AirportItlwm)" \
                    "BTLEAdvFixup:BTLEAdvFixup (conflicts with Eric-BlueToolFixup)" \
                    "as.lvs1974.BT4LEContinuityFixup:BT4LEContinuityFixup (conflicts with Eric-BlueToolFixup)" \
                    "as.acidanthera.BrcmPatchRAM:BrcmPatchRAM (Broadcom BT stack)" \
                    "as.acidanthera.BrcmFirmwareStore:BrcmFirmwareData/Repo (Broadcom BT stack)" \
                    "as.acidanthera.BrcmBluetoothInjector:BrcmBluetoothInjector (deprecated Broadcom BT)" \
                    "as.lvs1974.AirportBrcmFixup:AirportBrcmFixup (Broadcom Wi-Fi stack)" \
                    "com.apple.iokit.IO80211FamilyLegacy:IO80211FamilyLegacy (OCLP legacy Wi-Fi stack)" \
                    "ForbiddenItlwm:ForbiddenItlwm (conflicts with Eric-AirportItlwm)"; do
        local cid="${conflict%%:*}" cmsg="${conflict##*:}"
        if printf '%s\n' "$kexts" | /usr/bin/grep -qi "$cid"; then
            printf '  %s %s is loaded — disable it in config.plist!\n' "$bad" "$cmsg"
            health_issues=$((health_issues + 1))
        fi
    done

    ui_section "Boot Arguments & Runtime Status"
    boot_args="$(/usr/sbin/nvram boot-args 2>/dev/null | /usr/bin/sed 's/^boot-args[[:space:]]*//')"
    printf '  %s boot-args: %s%s%s\n' "$info" "$C_DIM" "${boot_args:-<empty>}" "$C_RST"
    case " $boot_args " in
        *" -itlawdl "*) printf '  %s -itlawdl is active (AirDrop / Continuity Wi-Fi enabled)\n' "$ok" ;;
        *) printf '  %s -itlawdl not set (add -itlawdl if you use AirDrop / Instant Hotspot)\n' "$warn" ;;
    esac
    case " $boot_args " in
        *" -btlfxoff "*|*" -btlfxnointel "*) printf '  %s BlueToolFixup Intel patches disabled by boot-args\n' "$warn" ;;
    esac

    root_props="$(/usr/sbin/ioreg -rd1 -c IORegistryEntry 2>/dev/null | /usr/bin/grep -E '"BlueTool(AdvAddressHook|LocalKeys|IrkPatches|IrkPipeHooks|IrkAdds|ReservedStatusEvents|ReservedStatusOpcode|ScanRequests|ScanCompletions)"' | /usr/bin/sed 's/^[[:space:]]*/    /')"
    if [ -n "$root_props" ]; then
        printf '  %s BlueToolFixup runtime counters:\n%s%s%s\n' "$ok" "$C_DIM" "$root_props" "$C_RST"
    fi
}

run_efi_installer() {
    ui_header "Install / Update Kexts" "macOS $os_version ($boot_build) | version-aware | smart EFI"
    if [ ! -w "$base" ]; then
        printf '  %s[ERR]%s %s is not writable. Move this command to a writable folder first.\n' "$C_ERR" "$C_RST" "$base"
        return 1
    fi
    local kexts wifi_ver wifi_build bt_ver outdir py_rc=0
    kexts="$(/usr/sbin/kextstat 2>/dev/null)"
    wifi_ver="$(printf '%s\n' "$kexts" | /usr/bin/awk '$6 == "com.zxystd.AirportItlwm" { gsub(/[()]/, "", $7); print $7; exit }')"
    wifi_build="$(detect_airportitlwm_build)"
    bt_ver="$(printf '%s\n' "$kexts" | /usr/bin/awk '$6 == "as.acidanthera.BlueToolFixup" { gsub(/[()]/, "", $7); print $7; exit }')"
    outdir="$base/EricWireless-Downloads"

    printf '  %sChecking installed kexts against GitHub Releases ...%s\n\n' "$C_DIM" "$C_RST"
    C_RST="$C_RST" C_BOLD="$C_BOLD" C_DIM="$C_DIM" C_PRI="$C_PRI" C_INF="$C_INF" C_WRN="$C_WRN" C_ERR="$C_ERR" \
    /usr/bin/python3 - "$os_major" "$os_version" "$boot_build" "$base" "$outdir" "$wifi_ver" "$wifi_build" "$bt_ver" "$(masked_intel_wifi)" "$wifi_range" 3<&0 <<'PY'
import datetime, glob, json, os, plistlib, re, shutil, subprocess, sys, tempfile, urllib.request, zipfile

os_major, os_ver, boot_build, base_dir, outdir, wifi_ver, wifi_build, bt_ver = sys.argv[1:9]
C_RST  = os.environ.get("C_RST", "")
C_BOLD = os.environ.get("C_BOLD", "")
C_DIM  = os.environ.get("C_DIM", "")
C_PRI  = os.environ.get("C_PRI", "")
C_INF  = os.environ.get("C_INF", "")
C_WRN  = os.environ.get("C_WRN", "")
C_ERR  = os.environ.get("C_ERR", "")

headers = {"Accept": "application/vnd.github+json", "User-Agent": "EricWirelessTool"}
tty_in = os.fdopen(3, "r")

def prompt_line(msg):
    sys.stdout.write(msg)
    sys.stdout.flush()
    line = tty_in.readline()
    return line.strip() if line else ""

def prompt_choice(msg, valid, default=None):
    valid_set = set(valid)
    while True:
        sys.stdout.write(msg)
        sys.stdout.flush()
        raw = tty_in.readline()
        if raw == "":
            return default if default is not None else "0"
        val = raw.strip()
        if val == "" and default is not None:
            return default
        if val in valid_set:
            return val
        opts = ", ".join(valid)
        print(f"  {C_WRN}[WARN]{C_RST} Invalid choice — pick one of: {opts}")

def fetch_latest(owner_repo):
    req = urllib.request.Request(f"https://api.github.com/repos/{owner_repo}/releases/latest", headers=headers)
    with urllib.request.urlopen(req, timeout=15) as r:
        return json.loads(r.read().decode())

BUILD_PATTERN = re.compile(rb"(?<![a-z0-9])(?:FIX[0-9]+(?:[-_][0-9]{8})?|[0-9]{8}-[a-f0-9]{7,40})(?![a-z0-9])", re.I)

def parse_build(value):
    m = BUILD_PATTERN.search(value.encode())
    if not m:
        return None
    marker = m[0].decode().lower().replace("_", "-")
    first, _, second = marker.partition("-")
    if first.startswith("fix"):
        return second, int(first[3:]), ""
    return first, None, second

def show_version(version, build):
    return f"{version} ({build})" if build else version or "not loaded"

def parse_semver(s):
    m = re.search(r"(\d+)\.(\d+)(?:\.(\d+))?", s or "")
    return (int(m.group(1)), int(m.group(2)), int(m.group(3) or 0)) if m else None

def compare_versions(local_ver, local_build, remote_tag):
    if not local_ver and not local_build:
        return "INSTALL", True
    local, remote = parse_build(local_build), parse_build(remote_tag)
    if local and remote:
        ld, lf, lc = local
        rd, rf, rc = remote
        if lf is not None and rf is not None:
            if lf != rf:
                return ("LOCAL NEWER", False) if lf > rf else ("UPDATE", True)
            if not ld or not rd or ld == rd:
                return "UP TO DATE", False
        elif lc and rc and (lc.startswith(rc) or rc.startswith(lc)):
            return "UP TO DATE", False
        # Commit prefixes identify a build but have no chronological order.
        if ld and rd and ld != rd:
            return ("LOCAL NEWER", False) if ld > rd else ("UPDATE", True)
        return "CHECK MANUALLY", False
    if remote:
        return "CHECK MANUALLY", False
    ls, rs = parse_semver(local_ver), parse_semver(remote_tag)
    if ls and rs:
        if ls == rs:
            return "UP TO DATE", False
        return ("LOCAL NEWER", False) if ls > rs else ("UPDATE", True)
    return "CHECK MANUALLY", False

def download_file(url, dst, label):
    print(f"  {C_INF}[GET]{C_RST}  {label} ...")
    rc = subprocess.run(["/usr/bin/curl", "-fL", "--progress-bar", "-o", dst, url]).returncode
    if rc == 0 and zipfile.is_zipfile(dst):
        return True
    print(f"  {C_ERR}[ERR]{C_RST}  Download or ZIP check failed for {label}")
    return False

def find_kext(directory, kext_name):
    names = [kext_name]
    # The FIX31 archives use platform-specific bundle names.
    platform = {"15": "Sequoia", "26": "Tahoe"}.get(os_major)
    if kext_name == "AirportItlwm.kext" and platform:
        names.append(f"AirportItlwm-{platform}-BE200.kext")
    for name in names:
        path = os.path.join(directory, name)
        if os.path.isfile(os.path.join(path, "Contents", "Info.plist")):
            return path
    return None

def extract_kext_from_zip(zip_path, kext_name, tmp_root):
    stage = tempfile.mkdtemp(dir=tmp_root)
    subprocess.run(["/usr/bin/ditto", "-xk", zip_path, stage], check=True)
    for root, dirs, files in os.walk(stage):
        candidate = find_kext(root, kext_name)
        if candidate:
            return candidate
    return None

def find_local_kext(kext_name):
    return find_kext(base_dir, kext_name)

def read_bundle_meta(kdir):
    try:
        with open(os.path.join(kdir, "Contents", "Info.plist"), "rb") as f:
            ipd = plistlib.load(f)
    except Exception:
        return "", ""
    ver = str(ipd.get("CFBundleShortVersionString") or ipd.get("CFBundleVersion") or "")
    build = str(ipd.get("AirportItlwmBuild") or "").lstrip("_")
    return ver, build

# 1. Check versions against bundled package & GitHub Releases
bundled_paths = {
    "AirportItlwm":  find_local_kext("AirportItlwm.kext"),
    "BlueToolFixup": find_local_kext("BlueToolFixup.kext"),
}

wifi_range = sys.argv[10]
wifi_pattern = rf"macOS{re.escape(wifi_range)}-(?:.*-)?{{flavor}}\.zip$"
if wifi_range in ("15.4-15.x", "26.4-26.x"):
    # FIX31 predates explicit minor ranges.
    legacy = {"15": "Sequoia", "26": "Tahoe"}[os_major]
    wifi_pattern = rf"(?:{wifi_pattern}|macOS{os_major}-{legacy}-20261109-Fix31-{{flavor}}\.zip$)"

items = [
    ("AirportItlwm",  "Ersiter/Eric-AirportItlwm",  wifi_ver, wifi_build, wifi_pattern),
    ("BlueToolFixup", "Ersiter/Eric-BlueToolFixup", bt_ver,   "",       rf"^BlueToolFixup-.*-{{flavor}}\.zip$"),
]

releases = {}
need_map = {}
preferred_source = {}
wifi_os_unsupported = False

print(f"  {C_BOLD}{'Kext':<15} {'Local':<21}    {'Latest':<16} {'Status'}{C_RST}")
print(f"  {C_INF}{'-' * 68}{C_RST}")

for label, repo, lver, lbuild, pat in items:
    local_disp = show_version(lver, lbuild)
    bpath = bundled_paths.get(label)
    bver, bbuild = read_bundle_meta(bpath) if bpath else ("", "")
    rel = None
    tag = ""
    fetch_err = None
    os_missing = False
    try:
        rel = fetch_latest(repo)
        releases[label] = (rel, pat)
        tag = rel.get("tag_name", "?")
        if label == "AirportItlwm":
            assets = rel.get("assets", [])
            if not any(re.search(wifi_pattern.format(flavor="(?:Release|Debug)"), a["name"], re.I) for a in assets):
                os_missing = True
    except Exception as e:
        fetch_err = e

    use_pkg = False
    pkg_newer_than_gh = False
    if bpath:
        if rel is None or os_missing:
            use_pkg = True
        else:
            b_vs_gh, _ = compare_versions(bver, bbuild, tag)
            if b_vs_gh == "LOCAL NEWER":
                use_pkg = True
                pkg_newer_than_gh = True
            elif b_vs_gh in ("UP TO DATE", "CHECK MANUALLY"):
                use_pkg = True

    if use_pkg:
        preferred_source[label] = "package"
        pkg_target = bbuild or bver
        status, _ = compare_versions(lver, lbuild, pkg_target)
        need_map[label] = False
        latest_disp = show_version(bver, bbuild)
        if status == "UP TO DATE":
            badge = f"{C_PRI}[UP TO DATE]{C_RST} {C_DIM}package{C_RST}"
        elif status == "LOCAL NEWER":
            badge = f"{C_PRI}[LOCAL NEWER]{C_RST} {C_DIM}skip{C_RST}"
        elif status == "CHECK MANUALLY":
            badge = f"{C_WRN}[{status}]{C_RST} {C_DIM}package{C_RST}"
        elif pkg_newer_than_gh:
            badge = f"{C_PRI}[PACKAGE NEWER]{C_RST} {C_INF}ready{C_RST}"
        else:
            src_note = "offline pkg" if fetch_err else "package"
            badge = f"{C_PRI}[{status}]{C_RST} {C_INF}{src_note}{C_RST}"
        print(f"  {label:<15} {local_disp:<21} {C_INF}->{C_RST} {latest_disp:<16} {badge}")
        continue

    if fetch_err is not None:
        print(f"  {label:<15} {local_disp:<21} -> {'?':<16} {C_ERR}[ERR]{C_RST} {C_DIM}{fetch_err}{C_RST}")
        continue

    preferred_source[label] = "github"
    status, need = compare_versions(lver, lbuild, tag)
    if os_missing:
        wifi_os_unsupported = True
        status = "NEW MACOS"
        need = False
    need_map[label] = need
    if status in ("UP TO DATE", "LOCAL NEWER"):
        badge = f"{C_PRI}[{status}]{C_RST} {C_DIM}skip{C_RST}"
    elif status == "CHECK MANUALLY":
        badge = f"{C_WRN}[{status}]{C_RST} {C_DIM}skip{C_RST}"
    elif status == "NEW MACOS":
        badge = f"{C_WRN}[NO BUILD YET]{C_RST} {C_DIM}macOS {os_ver}{C_RST}"
    else:
        badge = f"{C_WRN}[{status}]{C_RST} {C_INF}ready{C_RST}"
    print(f"  {label:<15} {local_disp:<21} {C_INF}->{C_RST} {tag:<16} {badge}")

if wifi_os_unsupported:
    print(f"\n  {C_WRN}[WARN]{C_RST} macOS {os_ver} ({boot_build}) has no matching AirportItlwm Release yet.")
    ans = prompt_line(f"  {C_INF}Dump local IO80211 ABI snapshot now for a GitHub Issue? [Y/n]:{C_RST} ").lower()
    if ans in ("", "y", "yes"):
        sys.exit(42)

# 2. Choose action: Smart EFI install/repair vs Download ZIPs only
print(f"\n  {C_PRI}1){C_RST} Smart install / repair to EFI  {C_DIM}(backup + order + conflicts + boot-args){C_RST}")
print(f"  {C_PRI}2){C_RST} Download ZIPs only             {C_DIM}(no EFI write){C_RST}")
print(f"  {C_DIM}0) Cancel{C_RST}")
mode = prompt_choice(f"  {C_INF}Choose action [0-2, default 1]:{C_RST} ", ["0", "1", "2"], default="1")
if mode == "0":
    print(f"  {C_DIM}Cancelled.{C_RST}")
    sys.exit(0)
install_to_efi = (mode == "1")

# 3. If Download ZIPs only
if not install_to_efi:
    to_dl = [k for k in ("AirportItlwm", "BlueToolFixup") if need_map.get(k)]
    if not to_dl:
        print(f"\n  {C_PRI}[OK]{C_RST} No automatic downloads selected.")
        ans = prompt_line(f"  {C_INF}Force download anyway? [y/N]:{C_RST} ").lower()
        if ans not in ("y", "yes"):
            sys.exit(0)
        to_dl = [k for k in ("AirportItlwm", "BlueToolFixup") if k in releases]
    print(f"\n  {C_PRI}1){C_RST} Release {C_DIM}(daily use){C_RST}    {C_PRI}2){C_RST} Debug {C_DIM}(diagnostic logs){C_RST}    {C_DIM}0) Cancel{C_RST}")
    fc = prompt_choice(f"  {C_INF}Choose build flavor [0-2, default 1]:{C_RST} ", ["0", "1", "2"], default="1")
    if fc == "0":
        print(f"  {C_DIM}Cancelled.{C_RST}")
        sys.exit(0)
    flavor = "Debug" if fc == "2" else "Release"
    os.makedirs(outdir, exist_ok=True)
    print()
    for label in to_dl:
        rel, pat_tmpl = releases[label]
        pat = pat_tmpl.format(flavor=flavor)
        chosen = [a for a in rel.get("assets", []) if re.search(pat, a["name"], re.I)]
        if not chosen:
            print(f"  {C_WRN}[WARN]{C_RST} {label}: no matching {flavor} ZIP for macOS {os_ver}")
            continue
        a = chosen[0]
        dst = os.path.join(outdir, a["name"])
        if download_file(a["browser_download_url"], dst, a["name"]):
            print(f"  {C_PRI}[OK]{C_RST}   Saved & verified: {C_DIM}{dst}{C_RST}")
    sys.exit(0)

# 4. Smart EFI install / repair: pick target OpenCore EFI
print(f"\n  {C_INF}[Select Target OpenCore EFI]{C_RST}")
efi_candidates = sorted(glob.glob("/Volumes/*/EFI/OC/config.plist"))
for i, cfg in enumerate(efi_candidates, 1):
    vol = cfg.split("/")[2]
    print(f"  {C_PRI}{i}){C_RST} /Volumes/{vol}/EFI/OC/config.plist")
mount_opt = len(efi_candidates) + 1
path_opt = len(efi_candidates) + 2
print(f"  {C_PRI}{mount_opt}){C_RST} Mount an unmounted EFI partition {C_DIM}(diskutil){C_RST}")
print(f"  {C_PRI}{path_opt}){C_RST} Enter custom path to EFI/OC/config.plist")
print(f"  {C_DIM}0) Cancel{C_RST}")
pick = prompt_choice(f"  {C_INF}Choose [0-{path_opt}]:{C_RST} ", [str(i) for i in range(0, path_opt + 1)], default="0")
cfg_path = ""
if pick == "0":
    print(f"  {C_DIM}Cancelled.{C_RST}")
    sys.exit(0)
pick_n = int(pick)
if 1 <= pick_n <= len(efi_candidates):
    cfg_path = efi_candidates[pick_n - 1]
elif pick_n == mount_opt:
    out = subprocess.run(["/usr/sbin/diskutil", "list"], capture_output=True, text=True).stdout
    esps = re.findall(r"EFI\s+.*?(\bdisk\d+s\d+)\b", out)
    if not esps:
        print(f"  {C_WRN}[WARN]{C_RST} No EFI partitions found via diskutil.")
        sys.exit(1)
    for i, dev in enumerate(esps, 1):
        print(f"  {C_PRI}{i}){C_RST} /dev/{dev}")
    dp = prompt_choice(f"  {C_INF}Mount which EFI partition [0-{len(esps)}, 0=Cancel]:{C_RST} ", [str(i) for i in range(0, len(esps) + 1)], default="0")
    if dp == "0":
        print(f"  {C_DIM}Cancelled.{C_RST}")
        sys.exit(0)
    dev = esps[int(dp) - 1]
    rc = subprocess.run(["/usr/bin/sudo", "/usr/sbin/diskutil", "mount", dev]).returncode
    if rc != 0:
        print(f"  {C_ERR}[ERR]{C_RST} Failed to mount /dev/{dev}")
        sys.exit(1)
    info = subprocess.run(["/usr/sbin/diskutil", "info", dev], capture_output=True, text=True).stdout
    m = re.search(r"Mount Point:\s+(.+)", info)
    if not m:
        print(f"  {C_ERR}[ERR]{C_RST} Could not determine mount point for /dev/{dev}")
        sys.exit(1)
    cfg_path = os.path.join(m.group(1).strip(), "EFI", "OC", "config.plist")
elif pick_n == path_opt:
    raw_p = prompt_line(f"  {C_INF}Path to config.plist (or EFI folder):{C_RST} ").strip().strip("'\"")
    if os.path.isdir(raw_p):
        for cand in (os.path.join(raw_p, "OC", "config.plist"), os.path.join(raw_p, "EFI", "OC", "config.plist"), os.path.join(raw_p, "config.plist")):
            if os.path.isfile(cand):
                cfg_path = cand
                break
    else:
        cfg_path = raw_p
else:
    print(f"  {C_DIM}Cancelled.{C_RST}")
    sys.exit(0)

if not cfg_path or not os.path.isfile(cfg_path):
    print(f"  {C_ERR}[ERR]{C_RST} config.plist not found: {cfg_path}")
    sys.exit(1)

oc_dir = os.path.dirname(cfg_path)
kexts_dir = os.path.join(oc_dir, "Kexts")
os.makedirs(kexts_dir, exist_ok=True)

try:
    with open(cfg_path, "rb") as f:
        plist = plistlib.load(f)
except Exception as e:
    print(f"  {C_ERR}[ERR]{C_RST} Failed to parse config.plist: {e}")
    sys.exit(1)

kernel_add = plist.setdefault("Kernel", {}).setdefault("Add", [])

REQUIRED = ["Lilu.kext", "IntelBluetoothFirmware.kext", "BlueToolFixup.kext", "AirportItlwm.kext"]
EXPECTED_BUNDLE_IDS = {
    "Lilu.kext": "as.vit9696.Lilu",
    "IntelBluetoothFirmware.kext": "com.zxystd.IntelBluetoothFirmware",
    "BlueToolFixup.kext": "as.acidanthera.BlueToolFixup",
    "AirportItlwm.kext": "com.zxystd.AirportItlwm",
}
# Bundle IDs of wireless/Bluetooth kexts that conflict with Eric-AirportItlwm + Eric-BlueToolFixup
# (matches even when users rename kext folders, e.g. IntelBTPatcher-BE200-25x.kext)
CONFLICT_BUNDLE_IDS = {
    "com.zxystd.IntelBTPatcher",
    "com.zxystd.IntelBluetoothInjector",
    "com.zxystd.itlwm",
    "as.acidanthera.BTLEAdvFixup",
    "com.ersiter.BTLEAdvFixup",
    "as.lvs1974.BT4LEContinuityFixup",
    "as.acidanthera.BrcmPatchRAM",
    "as.acidanthera.BrcmPatchRAM2",
    "as.acidanthera.BrcmPatchRAM3",
    "as.acidanthera.BrcmFirmwareStore",
    "as.acidanthera.BrcmBluetoothInjector",
    "as.acidanthera.BrcmNonPatchRAM",
    "as.acidanthera.BrcmNonPatchRAM2",
    "as.lvs1974.AirportBrcmFixup",
    "com.apple.iokit.IOSkywalkFamily",
    "com.apple.iokit.IO80211FamilyLegacy",
    "com.apple.driver.AirPort.BrcmNIC",
    "com.apple.iokit.IO80211ElCap",
}
# Name-prefix fallback when on-disk Info.plist is absent
CONFLICT_NAME_PREFIXES = (
    "intelbtpatcher",
    "intelbluetoothinjector",
    "forbiddenitlwm",
    "btleadvfixup",
    "bt4lecontinuityfixup",
    "brcmpatchram",
    "brcmfirmware",
    "brcmbluetoothinjector",
    "brcmnonpatchram",
    "ath3kbt",
    "airportbrcm",
    "io80211familylegacy",
    "ioskywalkfamily",
    "io80211elcap",
    "hs80211family",
    "airportatheros40",
)
CONFLICT_BLOCKS = {
    "com.apple.iokit.IOSkywalkFamily",
}

cur_darwin = tuple(int(x) for x in re.findall(r"\d+", os.uname().release)[:3])
while len(cur_darwin) < 3:
    cur_darwin += (0,)

def parse_kver(s):
    if not s or not isinstance(s, str) or not s.strip():
        return None
    nums = [int(x) for x in re.findall(r"\d+", s)[:3]]
    if not nums:
        return None
    while len(nums) < 3:
        nums.append(0)
    return tuple(nums)

def kernel_bounds_match(entry, kver=cur_darwin):
    min_k = parse_kver(entry.get("MinKernel", ""))
    max_k = parse_kver(entry.get("MaxKernel", ""))
    if min_k and kver < min_k:
        return False
    if max_k and kver > max_k:
        return False
    return True

_bid_cache = {}
def read_bundle_id(rel_bp):
    if not rel_bp:
        return ""
    if rel_bp in _bid_cache:
        return _bid_cache[rel_bp]
    ip = os.path.join(kexts_dir, rel_bp, "Contents", "Info.plist")
    bid = ""
    if os.path.isfile(ip):
        try:
            with open(ip, "rb") as f:
                bid = str(plistlib.load(f).get("CFBundleIdentifier", "") or "")
        except Exception:
            bid = ""
    _bid_cache[rel_bp] = bid
    return bid

def inspect_efi_kext(role_k, rel_bp):
    """Statically inspect an on-disk kext bundle in EFI/OC/Kexts by role and actual BundlePath."""
    kdir = os.path.join(kexts_dir, rel_bp)
    info = {
        "exists": False,
        "valid": False,
        "ver": "",
        "build": "",
        "exe_rel": "",
        "problem": "",
        "bp": rel_bp,
    }
    if not os.path.isdir(kdir):
        info["problem"] = "missing"
        return info
    info["exists"] = True
    ip = os.path.join(kdir, "Contents", "Info.plist")
    if not os.path.isfile(ip):
        info["problem"] = "missing Info.plist"
        return info
    try:
        with open(ip, "rb") as f:
            ipd = plistlib.load(f)
    except Exception:
        info["problem"] = "corrupt Info.plist"
        return info
    bid = str(ipd.get("CFBundleIdentifier", "") or "")
    exp_bid = EXPECTED_BUNDLE_IDS.get(role_k, "")
    if exp_bid and bid != exp_bid and (bid or role_k == "AirportItlwm.kext"):
        info["problem"] = f"wrong bundle ID ({bid})"
        return info
    info["ver"] = str(ipd.get("CFBundleShortVersionString") or ipd.get("CFBundleVersion") or "")
    ce = str(ipd.get("CFBundleExecutable", "") or "")
    if role_k == "AirportItlwm.kext" and not ce:
        info["problem"] = "missing AirportItlwm executable name"
        return info
    if role_k == "AirportItlwm.kext":
        info["pci_matches"] = {token.lower() for p in ipd.get("IOKitPersonalities", {}).values()
                               for token in p.get("IOPCIMatch", "").split()}
    if ce:
        exe_rel = f"Contents/MacOS/{ce}"
        exe_path = os.path.join(kdir, exe_rel)
        if not os.path.isfile(exe_path):
            info["problem"] = f"missing binary ({ce})"
            return info
        info["exe_rel"] = exe_rel
        try:
            with open(exe_path, "rb") as f:
                head = f.read(4)
                if head not in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca", b"\xce\xfa\xed\xfe"):
                    info["problem"] = "invalid Mach-O binary"
                    return info
                if role_k == "AirportItlwm.kext":
                    blob = head + f.read()
                    marker = str(ipd.get("AirportItlwmBuild", "")).lstrip("_").encode()
                    match = BUILD_PATTERN.fullmatch(marker) or BUILD_PATTERN.search(blob)
                    if match:
                        info["build"] = match[0].decode()
                    m_os = re.search(rb"within macOS (\d+) required", blob)
                    if m_os and m_os.group(1).decode() != str(os_major):
                        info["problem"] = f"wrong macOS build (for macOS {m_os.group(1).decode()}, running {os_major})"
                        return info
                    if os_major.isdigit() and int(os_major) >= 26 and b"AirportItlwmSkywalkInterface" not in blob:
                        info["problem"] = f"legacy non-Skywalk build (need macOS {os_major} build)"
                        return info
        except Exception:
            info["problem"] = "unreadable binary"
            return info
    info["valid"] = True
    return info

# Resolve each core role robustly by CFBundleIdentifier (tolerates renamed bundles like IntelBluetoothFirmware-2.5.1.kext)
resolved_entry = {}
resolved_bp = {}
duplicate_core_entry_ids = set()

# Pre-scan top-level *.kext bundles on disk by CFBundleIdentifier
disk_by_bid = {}
try:
    for name in sorted(os.listdir(kexts_dir)):
        if name.endswith(".kext") and os.path.isdir(os.path.join(kexts_dir, name)):
            bid = read_bundle_id(name)
            if bid:
                disk_by_bid.setdefault(bid, []).append(name)
except Exception:
    pass

for role_k in REQUIRED:
    exp_bid = EXPECTED_BUNDLE_IDS[role_k]
    role_stem = role_k[:-5].lower()
    matches = []
    for e in kernel_add:
        bp = e.get("BundlePath", "")
        if not bp:
            continue
        bid = read_bundle_id(bp)
        bn = os.path.basename(bp)
        if bid == exp_bid or (not bid and (bn == role_k or bn.lower().startswith(role_stem + "-") or bn.lower().startswith(role_stem + "_"))):
            matches.append(e)
    if matches:
        # Prefer: valid on-disk & enabled > valid on-disk > canonical name > first entry
        def _rank(e):
            bp = e.get("BundlePath", "")
            di = inspect_efi_kext(role_k, bp)
            return (
                1 if di["valid"] else 0,
                1 if e.get("Enabled", False) else 0,
                1 if os.path.basename(bp) == role_k else 0,
            )
        matches_sorted = sorted(matches, key=_rank, reverse=True)
        primary = matches_sorted[0]
        resolved_entry[role_k] = primary
        resolved_bp[role_k] = primary.get("BundlePath", role_k)
        for dup in matches_sorted[1:]:
            duplicate_core_entry_ids.add(id(dup))
    else:
        cands = disk_by_bid.get(exp_bid, [])
        if cands:
            chosen_bp = role_k if role_k in cands else cands[0]
            resolved_bp[role_k] = chosen_bp
        else:
            resolved_bp[role_k] = role_k

def is_conflicting_add(entry):
    if not kernel_bounds_match(entry):
        return False
    if id(entry) in duplicate_core_entry_ids:
        return True
    if any(entry is resolved_entry.get(rk) for rk in REQUIRED):
        return False
    bp = entry.get("BundlePath", "")
    bid = read_bundle_id(bp)
    if bid in CONFLICT_BUNDLE_IDS:
        return True
    bn = os.path.basename(bp)
    bn_low = bn.lower()
    if any(bn_low.startswith(p) for p in CONFLICT_NAME_PREFIXES):
        return True
    if (bn_low.startswith("itlwm") or "-itlwm" in bn_low) and "airportitlwm" not in bn_low:
        return True
    # Sub-plugins inside legacy/Broadcom Wi-Fi bundles (e.g. IO80211FamilyLegacy.kext/Contents/PlugIns/...)
    if any(parent in bp.lower() for parent in ("io80211familylegacy.kext/", "airportbrcmfixup.kext/")):
        return True
    return False

disk_info = {k: inspect_efi_kext(k, resolved_bp[k]) for k in REQUIRED}
present_on_disk = {k: disk_info[k]["valid"] for k in REQUIRED}

# Classify config.plist state for each core kext
disabled_in_cfg = []
missing_in_cfg = []
bad_exec_in_cfg = []
kbound_mismatches = []
for k in REQUIRED:
    if k not in resolved_entry:
        if disk_info[k]["valid"]:
            missing_in_cfg.append(resolved_bp[k])
        continue
    ent = resolved_entry[k]
    bp = resolved_bp[k]
    if not ent.get("Enabled", False):
        disabled_in_cfg.append(bp)
    if not kernel_bounds_match(ent):
        mk = ent.get("MinKernel", "") or "*"
        xk = ent.get("MaxKernel", "") or "*"
        kbound_mismatches.append(f"{bp} ({mk}..{xk})")
    if disk_info[k]["valid"] and disk_info[k]["exe_rel"]:
        cfg_exe = str(ent.get("ExecutablePath", "") or "")
        if not cfg_exe or not os.path.isfile(os.path.join(kexts_dir, bp, cfg_exe)):
            bad_exec_in_cfg.append(bp)

# Compare on-disk wireless kexts against whichever source is newer (bundled package vs GitHub Releases)
adjacent_wifi = bundled_paths.get("AirportItlwm") if preferred_source.get("AirportItlwm") == "package" else None
adjacent_bt = bundled_paths.get("BlueToolFixup") if preferred_source.get("BlueToolFixup") == "package" else None
adjacent = None
disk_update_status = {}
for k, label in (("BlueToolFixup.kext", "BlueToolFixup"), ("AirportItlwm.kext", "AirportItlwm")):
    di = disk_info[k]
    if not di["valid"]:
        disk_update_status[k] = ("MUST_INSTALL", di["problem"])
    elif k == "AirportItlwm.kext" and adjacent_wifi:
        adjacent = inspect_efi_kext(k, adjacent_wifi)
        candidate = adjacent["build"] or adjacent["ver"] or "unknown build"
        status, _ = compare_versions(di["ver"], di["build"], candidate)
        disk_update_status[k] = (status if adjacent["valid"] else "CHECK MANUALLY", candidate)
    elif k == "BlueToolFixup.kext" and adjacent_bt:
        bt_adj = inspect_efi_kext(k, adjacent_bt)
        candidate = bt_adj["ver"] or "unknown"
        status, _ = compare_versions(di["ver"], di["build"], candidate)
        disk_update_status[k] = (status if bt_adj["valid"] else "CHECK MANUALLY", candidate)
    elif label in releases:
        rel, _pat = releases[label]
        tag = rel.get("tag_name", "?")
        if k == "AirportItlwm.kext" and wifi_os_unsupported:
            disk_update_status[k] = ("NEW_MACOS", tag)
        else:
            st, need = compare_versions(di["ver"], di["build"], tag)
            disk_update_status[k] = (st, tag)
    else:
        disk_update_status[k] = ("OK_OFFLINE", "")

def page_header(title, sub=""):
    if sys.stdout.isatty():
        sys.stdout.write("\033[2J\033[H")
    print(f"\n  {C_PRI}Eric Wireless Tool{C_RST}  {C_DIM}/{C_RST}  {C_BOLD}{title}{C_RST}")
    if sub:
        print(f"  {C_DIM}{sub}{C_RST}")
    print(f"  {C_INF}{'-' * 68}{C_RST}\n")

page_header("EFI Inspection", f"macOS {os_ver} ({boot_build}) | {cfg_path}")
print(f"  {C_BOLD}{'Kext':<32} {'On Disk':<18} {'Config':<10} {'Status'}{C_RST}")
print(f"  {C_INF}{'-' * 76}{C_RST}")
for k in REQUIRED:
    di = disk_info[k]
    bp = resolved_bp[k]
    disp_name = bp if len(bp) <= 31 else (bp[:28] + "...")
    if not di["exists"]:
        d_col = "missing"
    elif not di["valid"]:
        d_col = "invalid"
    else:
        d_col = show_version(di["ver"] or "present", di["build"])
    if k not in resolved_entry:
        c_col = "missing"
    elif not resolved_entry[k].get("Enabled", False):
        c_col = "DISABLED"
    elif bp in bad_exec_in_cfg:
        c_col = "bad exec"
    else:
        c_col = "Enabled"

    if not di["valid"]:
        st_col = f"{C_ERR}[{di['problem']}]{C_RST}"
    elif k in disk_update_status:
        st, tag = disk_update_status[k]
        if st == "CHECK MANUALLY":
            st_col = f"{C_WRN}[{st}]{C_RST} {tag}"
        elif st in ("UP TO DATE", "LOCAL NEWER", "OK_OFFLINE", "NEW_MACOS"):
            if c_col != "Enabled":
                st_col = f"{C_WRN}[{st}]{C_RST} {C_INF}will enable{C_RST}"
            else:
                st_col = f"{C_PRI}[{st}]{C_RST}"
        else:
            extra = " + enable" if c_col != "Enabled" else ""
            st_col = f"{C_WRN}[UPDATE -> {tag}]{C_RST}{C_DIM}{extra}{C_RST}"
    else:
        st_col = f"{C_WRN}[OK]{C_RST} {C_INF}will enable{C_RST}" if c_col != "Enabled" else f"{C_PRI}[OK]{C_RST}"
    print(f"  {disp_name:<32} {d_col:<18} {c_col:<10} {st_col}")

enable_targets = sorted(set(disabled_in_cfg + missing_in_cfg + bad_exec_in_cfg))
if enable_targets:
    print(f"\n  {C_WRN}[CONFIG]{C_RST} Present on EFI but inactive/incomplete in config.plist: {', '.join(enable_targets)} (will enable & fix)")

if kbound_mismatches:
    print(f"  {C_WRN}[KERNEL]{C_RST} MinKernel/MaxKernel blocks Darwin {'.'.join(map(str, cur_darwin))}: {', '.join(kbound_mismatches)} (will clear mismatched bound)")

# Check conflicts in Kernel -> Add and Kernel -> Block (active on current Darwin kernel only)
active_conflicts = [e.get("BundlePath", "") for e in kernel_add if is_conflicting_add(e) and e.get("Enabled", False)]
kernel_block = plist.get("Kernel", {}).get("Block", [])
active_blocks = [e.get("Identifier", "") for e in kernel_block if e.get("Identifier", "") in CONFLICT_BLOCKS and e.get("Enabled", False) and kernel_bounds_match(e)]
if active_conflicts:
    print(f"  {C_ERR}[CONFLICT]{C_RST} Will disable Kernel->Add: {', '.join(active_conflicts)}")
if active_blocks:
    print(f"  {C_ERR}[CONFLICT]{C_RST} Will disable Kernel->Block: {', '.join(active_blocks)}")

cur_idx = [i for k in REQUIRED if k in resolved_entry for i, e in enumerate(kernel_add) if e is resolved_entry[k]]
order_ok = (len(cur_idx) == len(REQUIRED) and cur_idx == sorted(cur_idx))
if not order_ok:
    print(f"  {C_WRN}[ORDER]{C_RST} Will enforce relative Kernel -> Add order: {' -> '.join(resolved_bp[k] for k in REQUIRED)}")

# Separate mandatory installs (missing/corrupt/wrong-macOS) from optional updates (valid on-disk kexts that are older or have adjacent local copy)
must_install = []
optional_updates = []
for k in REQUIRED:
    if not disk_info[k]["valid"]:
        if k == "AirportItlwm.kext" and wifi_os_unsupported and not adjacent_wifi:
            continue
        must_install.append(k)
    elif k in ("BlueToolFixup.kext", "AirportItlwm.kext"):
        st, tag = disk_update_status[k]
        if st in ("UPDATE", "INSTALL") or (k == "BlueToolFixup.kext" and adjacent_bt):
            optional_updates.append(k)
        elif k == "AirportItlwm.kext" and st == "CHECK MANUALLY" and adjacent_wifi and adjacent["valid"]:
            if prompt_line(f"  Cannot order these builds. Replace with adjacent {tag}? [y/N]: ").lower() in ("y", "yes"):
                optional_updates.append(k)

def matches_network_mask(entry, path):
    name = entry.get("Path", "")
    if not entry.get("Enabled") or not re.fullmatch(r"SSDT-Disable_Network_[\w-]+\.aml", name, re.I):
        return False
    try:
        with open(os.path.join(oc_dir, "ACPI", name), "rb") as f:
            aml = f.read()
    except OSError:
        return False
    # Compare the entire AML NameString, not just RPxx (different roots can reuse it).
    parts = path.split(".") + ["_DSM"]
    method = b"\\/" + bytes([len(parts)]) + "".join(p.ljust(4, "_") for p in parts).encode()
    return (aml[:4] == b"SSDT" and aml[16:24].rstrip(b"\0 ") == b"DNET"
            and sum(aml) % 256 == 0 and method in aml
            and all(key in aml for key in (b"#network", b"#display", b"class-code", b"vendor-id", b"device-id")))

network_masks = []
for line in sys.argv[9].splitlines():
    dev, path = line.split()
    print(f"  {C_WRN}[MASKED]{C_RST} Intel Wi-Fi 8086:{dev} at {path} reports ffff:ffff.")
    hits = [e for e in plist.get("ACPI", {}).get("Add", []) if matches_network_mask(e, path)]
    if len(hits) != 1:
        print("  Cannot identify a unique enabled DNET table in this EFI. Check the boot EFI and ACPI path.")
        continue
    entry = hits[0]
    if prompt_line(f"  Disable ACPI > Add > {entry['Path']} for this adapter? [y/N]: ").lower() in ("y", "yes"):
        network_masks.append((entry, dev))

has_cfg_fixes = bool(network_masks or enable_targets or active_conflicts or active_blocks or kbound_mismatches or not order_ok)
to_install = list(must_install)

if must_install and optional_updates:
    print(f"\n  {C_PRI}1){C_RST} Install missing/broken only + fix config {C_DIM}({', '.join(resolved_bp[k] for k in must_install)}){C_RST}")
    print(f"  {C_PRI}2){C_RST} Also update outdated kexts               {C_DIM}(+ {', '.join(resolved_bp[k] for k in optional_updates)}){C_RST}")
    print(f"  {C_DIM}0) Cancel{C_RST}")
    uc = prompt_choice(f"  {C_INF}Choose [0-2, default 2]:{C_RST} ", ["0", "1", "2"], default="2")
    if uc == "0":
        print(f"  {C_DIM}Cancelled — EFI untouched.{C_RST}")
        sys.exit(0)
    if uc == "2":
        to_install.extend(optional_updates)
elif not must_install and optional_updates and has_cfg_fixes:
    print(f"\n  {C_INF}[TIP]{C_RST} Existing kexts on EFI are valid, while config.plist needs repair.")
    print(f"  {C_PRI}1){C_RST} Enable & fix config only                 {C_DIM}(keep existing kexts on EFI){C_RST}")
    print(f"  {C_PRI}2){C_RST} Enable, fix config & update kexts        {C_DIM}({', '.join(resolved_bp[k] for k in optional_updates)}){C_RST}")
    print(f"  {C_DIM}0) Cancel{C_RST}")
    uc = prompt_choice(f"  {C_INF}Choose [0-2, default 1]:{C_RST} ", ["0", "1", "2"], default="1")
    if uc == "0":
        print(f"  {C_DIM}Cancelled — EFI untouched.{C_RST}")
        sys.exit(0)
    if uc == "2":
        to_install.extend(optional_updates)
elif not must_install and optional_updates and not has_cfg_fixes:
    to_install.extend(optional_updates)
elif not must_install and not optional_updates and has_cfg_fixes:
    print(f"\n  {C_PRI}[OK]{C_RST} Only config.plist repair selected (no download needed).")
elif not must_install and not optional_updates and not has_cfg_fixes:
    print(f"\n  {C_PRI}[OK]{C_RST} Core kexts, config, order, and conflict checks all look good.")
    ans = prompt_line(f"  {C_INF}Force replacement of wireless kexts (may downgrade)? [y/N]:{C_RST} ").lower()
    if ans in ("y", "yes"):
        if not wifi_os_unsupported or adjacent_wifi:
            to_install.append("AirportItlwm.kext")
        to_install.append("BlueToolFixup.kext")

flavor = "Release"
if any(k in to_install for k in ("AirportItlwm.kext", "BlueToolFixup.kext")) and not all((preferred_source.get(k[:-5]) == "package" and find_local_kext(k)) for k in to_install if k in ("AirportItlwm.kext", "BlueToolFixup.kext")):
    print(f"\n  {C_PRI}1){C_RST} Release {C_DIM}(daily use){C_RST}    {C_PRI}2){C_RST} Debug {C_DIM}(diagnostic logs){C_RST}    {C_DIM}0) Cancel{C_RST}")
    fc = prompt_choice(f"  {C_INF}Build flavor for wireless kexts [0-2, default 1]:{C_RST} ", ["0", "1", "2"], default="1")
    if fc == "0":
        print(f"  {C_DIM}Cancelled.{C_RST}")
        sys.exit(0)
    flavor = "Debug" if fc == "2" else "Release"

# 5. boot-args prompt (state-aware 3 options + 255-byte safety guard)
nvram_uuid = "7C436110-AB2A-4BBB-A880-FE41995C9F82"
nvram_add = plist.setdefault("NVRAM", {}).setdefault("Add", {}).setdefault(nvram_uuid, {})
cur_args = nvram_add.get("boot-args", "")
if not isinstance(cur_args, str):
    cur_args = ""
cur_toks = cur_args.split()
has_awdl = ("-itlawdl" in cur_toks)
awdl_badge = f"{C_PRI}ENABLED (-itlawdl present){C_RST}" if has_awdl else f"{C_DIM}DISABLED{C_RST}"
opt1_note = "(already enabled — no change)" if has_awdl else "(add -itlawdl)"
opt2_note = "(remove -itlawdl)" if has_awdl else "(already disabled — no change)"

print(f"\n  {C_INF}[Boot Arguments]{C_RST}")
print(f"  Current AWDL : {awdl_badge}")
print(f"  {C_DIM}boot-args ({len(cur_args.encode('utf-8'))}/255 bytes): {cur_args or '<empty>'}{C_RST}")
print(f"  {C_PRI}1){C_RST} Enable AWDL / AirDrop / Instant Hotspot  {C_DIM}{opt1_note}{C_RST}")
print(f"  {C_PRI}2){C_RST} Disable AWDL                             {C_DIM}{opt2_note}{C_RST}")
print(f"  {C_PRI}3){C_RST} Keep current boot-args                   {C_DIM}(no change){C_RST}")
ba_choice = prompt_choice(f"  {C_INF}Choose boot-args option [1-3, default 3]:{C_RST} ", ["1", "2", "3"], default="3")

new_args = cur_args
ba_action = "keep (no change)"
ba_changed = False
if ba_choice == "1":
    if has_awdl:
        ba_action = "keep (AWDL already enabled)"
    else:
        new_args = " ".join(cur_toks + ["-itlawdl"])
        ba_action = "add -itlawdl"
        ba_changed = True
elif ba_choice == "2":
    if not has_awdl:
        ba_action = "keep (AWDL already disabled)"
    else:
        new_args = " ".join(t for t in cur_toks if t != "-itlawdl")
        ba_action = "remove -itlawdl"
        ba_changed = True

ba_overflow = False
if ba_changed and len(new_args.encode("utf-8")) > 255:
    ba_overflow = True
    ba_changed = False
    print(f"  {C_ERR}[ERR]{C_RST} Resulting boot-args is {len(new_args.encode('utf-8'))} bytes (> 255-byte macOS/OC limit) — will NOT modify boot-args!")
    print(f"        {C_DIM}Trim unused boot-args manually, then re-run.{C_RST}")
    new_args = cur_args
    ba_action = "skipped (length > 255)"

# 6. Summary & explicit confirmation
print(f"\n  {C_INF}[Apply Plan]{C_RST}")
print(f"  Target config : {C_DIM}{cfg_path}{C_RST}")
print(f"  Kexts to write: {C_BOLD}{', '.join(resolved_bp[k] for k in to_install) if to_install else 'none (config repair only)'}{C_RST}")
print(f"  Enable / fix  : {C_WRN if enable_targets else C_DIM}{', '.join(enable_targets) if enable_targets else 'none'}{C_RST}")
disable_summary = active_conflicts + [f"Block:{b}" for b in active_blocks]
disable_summary.extend("ACPI/Add:" + e["Path"] for e, dev in network_masks)
print(f"  Disable       : {C_WRN if disable_summary else C_DIM}{', '.join(disable_summary) if disable_summary else 'none'}{C_RST}")
print(f"  Order fix     : {'yes' if not order_ok else 'already valid'}")
print(f"  Kernel bounds : {C_WRN if kbound_mismatches else C_DIM}{', '.join(kbound_mismatches) if kbound_mismatches else 'ok'}{C_RST}")
print(f"  boot-args     : {ba_action}")
confirm = prompt_line(f"\n  {C_WRN}Apply these changes to EFI? (auto-backup created first) [y/N]:{C_RST} ").lower()
if confirm not in ("y", "yes"):
    print(f"  {C_DIM}Cancelled — EFI untouched.{C_RST}")
    sys.exit(0)

# 7. Stage kext bundles (local first, otherwise fetch latest Release)
tmp_root = tempfile.mkdtemp(prefix="EricWirelessInstall.")
staged = {}
try:
    for k in to_install:
        loc = find_local_kext(k) if preferred_source.get(k[:-5]) == "package" else None
        if loc:
            print(f"  {C_PRI}[LOCAL]{C_RST} Using adjacent {k}")
            staged[k] = loc
            continue
        if k == "Lilu.kext":
            rel = fetch_latest("acidanthera/Lilu")
            chosen = [a for a in rel.get("assets", []) if re.search(r"RELEASE\.zip$", a["name"], re.I)]
        elif k == "IntelBluetoothFirmware.kext":
            rel = fetch_latest("OpenIntelWireless/IntelBluetoothFirmware")
            chosen = [a for a in rel.get("assets", []) if re.search(r"\.zip$", a["name"], re.I)]
        elif k == "BlueToolFixup.kext":
            rel, pat = releases["BlueToolFixup"]
            chosen = [a for a in rel.get("assets", []) if re.search(pat.format(flavor=flavor), a["name"], re.I)]
        elif k == "AirportItlwm.kext":
            rel, pat = releases["AirportItlwm"]
            chosen = [a for a in rel.get("assets", []) if re.search(pat.format(flavor=flavor), a["name"], re.I)]
        else:
            chosen = []
        if not chosen:
            print(f"  {C_ERR}[ERR]{C_RST} No downloadable asset found for {k}")
            sys.exit(1)
        zpath = os.path.join(tmp_root, chosen[0]["name"])
        if not download_file(chosen[0]["browser_download_url"], zpath, chosen[0]["name"]):
            sys.exit(1)
        extracted = extract_kext_from_zip(zpath, k, tmp_root)
        if not extracted:
            print(f"  {C_ERR}[ERR]{C_RST} {k} not found inside {chosen[0]['name']}")
            sys.exit(1)
        staged[k] = extracted

    wifi = disk_info["AirportItlwm.kext"]
    if "AirportItlwm.kext" in staged:
        wifi = inspect_efi_kext("AirportItlwm.kext", staged["AirportItlwm.kext"])
        if not wifi["valid"]:
            sys.exit(f"  [ERR] Invalid AirportItlwm source: {wifi['problem']}. EFI untouched.")
    for entry, dev in network_masks:
        if not wifi["valid"] or f"0x{dev.zfill(4)}8086" not in wifi["pci_matches"]:
            sys.exit(f"  [ERR] No matching AirportItlwm for 8086:{dev}. EFI untouched.")

    # 8. Backup config.plist first
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    bak_path = f"{cfg_path}.bak-{stamp}"
    shutil.copy2(cfg_path, bak_path)
    print(f"  {C_PRI}[OK]{C_RST}   Backed up config.plist -> {C_DIM}{os.path.basename(bak_path)}{C_RST}")

    # 9. Copy staged kexts into EFI/OC/Kexts atomically (preserving user's existing BundlePath name)
    for k, src in staged.items():
        target_bp = resolved_bp[k]
        dst = os.path.join(kexts_dir, target_bp)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        dst_new = dst + ".new"
        if os.path.exists(dst_new):
            shutil.rmtree(dst_new)
        shutil.copytree(src, dst_new, symlinks=True)
        if os.path.exists(dst):
            shutil.rmtree(dst)
        os.rename(dst_new, dst)
        print(f"  {C_PRI}[OK]{C_RST}   Installed {target_bp}")

    # 10. Update Kernel -> Add (enable required, add missing, disable conflicts, enforce order)
    def make_entry(rel_bp):
        kdir = os.path.join(kexts_dir, rel_bp)
        exe = ""
        ip = os.path.join(kdir, "Contents", "Info.plist")
        if os.path.isfile(ip):
            try:
                with open(ip, "rb") as f:
                    ipd = plistlib.load(f)
                ce = ipd.get("CFBundleExecutable", "")
                if ce:
                    exe = f"Contents/MacOS/{ce}"
            except Exception:
                pass
        return {
            "Arch": "x86_64",
            "BundlePath": rel_bp,
            "Comment": "",
            "Enabled": True,
            "ExecutablePath": exe,
            "MaxKernel": "",
            "MinKernel": "",
            "PlistPath": "Contents/Info.plist",
        }

    for e in kernel_add:
        if is_conflicting_add(e) and e.get("Enabled", False):
            e["Enabled"] = False
            print(f"  {C_PRI}[OK]{C_RST}   Disabled conflicting kext: {e.get('BundlePath', '')}")

    for e, dev in network_masks:
        e["Enabled"] = False
        print(f"  {C_PRI}[OK]{C_RST}   Disabled ACPI/Add: {e['Path']} for 8086:{dev}")

    for e in kernel_block:
        if e.get("Identifier", "") in CONFLICT_BLOCKS and e.get("Enabled", False) and kernel_bounds_match(e):
            e["Enabled"] = False
            print(f"  {C_PRI}[OK]{C_RST}   Disabled conflicting Kernel->Block: {e.get('Identifier', '')}")

    # Insert missing core kexts surgically without disturbing unrelated kexts:
    # - Lilu goes at index 0 (must load before all Lilu plugins)
    # - Each subsequent missing kext is inserted right after its predecessor in REQUIRED
    for idx_req, k in enumerate(REQUIRED):
        bp = resolved_bp[k]
        if not os.path.isdir(os.path.join(kexts_dir, bp)):
            continue
        if k in resolved_entry:
            ent = resolved_entry[k]
            if not ent.get("Enabled", False):
                ent["Enabled"] = True
                print(f"  {C_PRI}[OK]{C_RST}   Enabled {bp} in Kernel -> Add")
            if not ent.get("PlistPath"):
                ent["PlistPath"] = "Contents/Info.plist"
            fresh_info = inspect_efi_kext(k, bp)
            if fresh_info["valid"] and fresh_info["exe_rel"]:
                cfg_exe = str(ent.get("ExecutablePath", "") or "")
                if not cfg_exe or not os.path.isfile(os.path.join(kexts_dir, bp, cfg_exe)):
                    ent["ExecutablePath"] = fresh_info["exe_rel"]
                    print(f"  {C_PRI}[OK]{C_RST}   Fixed ExecutablePath on {bp} -> {fresh_info['exe_rel']}")
            min_k = parse_kver(ent.get("MinKernel", ""))
            max_k = parse_kver(ent.get("MaxKernel", ""))
            if min_k and cur_darwin < min_k:
                ent["MinKernel"] = ""
                print(f"  {C_PRI}[OK]{C_RST}   Cleared mismatched MinKernel on {bp}")
            if max_k and cur_darwin > max_k:
                ent["MaxKernel"] = ""
                print(f"  {C_PRI}[OK]{C_RST}   Cleared mismatched MaxKernel on {bp}")
        else:
            ent = make_entry(bp)
            if k == "Lilu.kext":
                kernel_add.insert(0, ent)
                print(f"  {C_PRI}[OK]{C_RST}   Inserted {bp} at Kernel -> Add[0]")
            else:
                insert_at = len(kernel_add)
                for prev_k in reversed(REQUIRED[:idx_req]):
                    prev_ent = resolved_entry.get(prev_k)
                    if prev_ent is None:
                        continue
                    for i, e in enumerate(kernel_add):
                        if e is prev_ent:
                            insert_at = i + 1
                            break
                    if insert_at != len(kernel_add):
                        break
                kernel_add.insert(insert_at, ent)
                print(f"  {C_PRI}[OK]{C_RST}   Inserted {bp} at Kernel -> Add[{insert_at}]")
            resolved_entry[k] = ent

    # Enforce strict relative order of REQUIRED kexts only if actually inverted
    present_req = [k for k in REQUIRED if k in resolved_entry]
    req_entry_ids = {id(resolved_entry[k]): k for k in present_req}
    req_positions = [i for i, e in enumerate(kernel_add) if id(e) in req_entry_ids]
    if req_positions:
        current_seq = [req_entry_ids[id(kernel_add[i])] for i in req_positions]
        if current_seq != present_req:
            ordered_entries = [resolved_entry[k] for k in present_req]
            for pos, ent in zip(req_positions, ordered_entries):
                kernel_add[pos] = ent
            print(f"  {C_PRI}[OK]{C_RST}   Reordered Kernel -> Add: {' -> '.join(resolved_bp[k] for k in present_req)}")

    # 11. Update boot-args (only when actually changed and within 255 bytes)
    if ba_changed and not ba_overflow:
        nvram_add["boot-args"] = new_args
        print(f"  {C_PRI}[OK]{C_RST}   Updated boot-args ({ba_action})")

    # 12. Write config.plist atomically and verify with plutil -lint
    tmp_cfg = cfg_path + ".tmp"
    with open(tmp_cfg, "wb") as f:
        plistlib.dump(plist, f, fmt=plistlib.FMT_XML, sort_keys=True)
    lint = subprocess.run(["/usr/bin/plutil", "-lint", tmp_cfg], capture_output=True, text=True)
    if lint.returncode != 0:
        os.remove(tmp_cfg)
        shutil.copy2(bak_path, cfg_path)
        print(f"  {C_ERR}[ERR]{C_RST} plutil -lint failed — rolled back to backup! ({lint.stdout.strip()})")
        sys.exit(1)
    os.replace(tmp_cfg, cfg_path)
    print(f"\n  {C_PRI}[DONE]{C_RST} EFI updated & verified with plutil -lint. Reboot to apply!")
finally:
    shutil.rmtree(tmp_root, ignore_errors=True)
PY
    py_rc=$?
    if [ "$py_rc" -eq 42 ]; then
        clear_screen
        run_abi_snapshot
    fi
}

run_abi_snapshot() {
    ui_header "Dump IO80211 ABI" "macOS $os_version ($boot_build) | no KDK | no sudo"
    if [ ! -w "$base" ]; then
        printf '  %s[ERR]%s %s is not writable. Move this command to a writable folder first.\n' "$C_ERR" "$C_RST" "$base"
        return 1
    fi
    local kc="/System/Library/KernelCollections/BootKernelExtensions.kc"
    if [ ! -r "$kc" ]; then
        printf '  %s[ERR]%s %s not readable on this system.\n' "$C_ERR" "$C_RST" "$kc"
        return 1
    fi
    local outzip="$base/EricWireless-ABI-${os_version}-${boot_build}.zip"
    local tmpdir
    tmpdir="$(/usr/bin/mktemp -d "${TMPDIR:-/tmp}/EricWirelessABI.XXXXXX")" || return 1
    printf '  %sReading %s ...%s\n\n' "$C_DIM" "$kc" "$C_RST"
    if C_RST="$C_RST" C_DIM="$C_DIM" C_PRI="$C_PRI" C_WRN="$C_WRN" \
       /usr/bin/python3 - "$kc" "$tmpdir" "$os_version" "$boot_build" "$arch_name" <<'PY'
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
    c_pri = os.environ.get("C_PRI", "")
    c_dim = os.environ.get("C_DIM", "")
    c_wrn = os.environ.get("C_WRN", "")
    c_rst = os.environ.get("C_RST", "")
    unres_tag = f"{c_wrn}unresolved={unresolved}{c_rst}" if unresolved else f"{c_dim}unresolved=0{c_rst}"
    print(f"  {c_pri}[OK]{c_rst} {cname:<24} {len(rows) - 2:>4} slots  {unres_tag}")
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
        printf '\n  %s[OK]%s Saved: %s%s%s\n' "$C_PRI" "$C_RST" "$C_DIM" "$outzip" "$C_RST"
        printf '  %sSafe to attach directly to a GitHub Issue (contains only Apple IO80211 vtable symbols).%s\n' "$C_DIM" "$C_RST"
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
    local menu_err=""
    while true; do
        clear_screen
        printf '\n'
        printf '  %s   %sEric Wireless Tool%s\n' "$a1" "$C_PRI" "$C_RST"
        printf '  %s   %s%s%s\n' "$a2" "$C_DIM" "$subline" "$C_RST"
        printf '  %s   %s--------------------------------------------------%s\n' "$a3" "$C_INF" "$C_RST"
        printf '  %s   %s1)%s Grab bug logs      %s(Wi-Fi, AirDrop, Hotspot & BT)%s\n' "$a4" "$C_PRI" "$C_RST" "$C_DIM" "$C_RST"
        printf '  %s   %s2)%s Quick pulse check  %s(diagnose & 1-key EFI fix)%s\n' "$a5" "$C_PRI" "$C_RST" "$C_DIM" "$C_RST"
        printf '  %s   %s3)%s Install / update   %s(smart EFI, backup & order)%s\n' "$a6" "$C_PRI" "$C_RST" "$C_DIM" "$C_RST"
        printf '  %s   %s4)%s Dump IO80211 ABI   %s(no KDK, for new macOS)%s\n' "$a7" "$C_PRI" "$C_RST" "$C_DIM" "$C_RST"
        printf '  %s   %s0)%s %sBye%s\n\n' "$a8" "$C_DIM" "$C_RST" "$C_DIM" "$C_RST"
        if [ -n "$menu_err" ]; then
            printf '  %s[WARN]%s %s\n' "$C_WRN" "$C_RST" "$menu_err"
            menu_err=""
        else
            printf '\n'
        fi
        printf '  %sChoose [0-4]:%s ' "$C_INF" "$C_RST"
        IFS= read -r answer || exit 0
        case "$answer" in
            1)
                clear_screen
                ui_header "Grab Bug Logs" "macOS $os_version ($boot_build) | $wireless_log_level | auto-anonymized for GitHub Issues"
                printf '  %sDescribe the problem%s %s(Enter to start, ESC to return):%s ' "$C_INF" "$C_RST" "$C_DIM" "$C_RST"
                if read_line_or_esc; then
                    prefilled_problem="$REPLY_LINE"
                    prefilled_set=1
                    focus=all
                    break
                else
                    continue
                fi
                ;;
            2)
                clear_screen
                run_health_check
                printf '\n  %s1)%s Install / repair in EFI   %s2)%s Dump IO80211 ABI   %s0) Back%s\n' \
                    "$C_PRI" "$C_RST" "$C_PRI" "$C_RST" "$C_DIM" "$C_RST"
                while true; do
                    if [ "${health_issues:-0}" -gt 0 ]; then
                        printf '  %s[TIP]%s Issues found — choose %s[0-2, default 0]%s: ' "$C_WRN" "$C_RST" "$C_INF" "$C_RST"
                    else
                        printf '  %sChoose [0-2, default 0]:%s ' "$C_INF" "$C_RST"
                    fi
                    IFS= read -r next_act || exit 0
                    case "${next_act:-0}" in
                        0) break ;;
                        1) clear_screen; run_efi_installer; ui_pause; break ;;
                        2) clear_screen; run_abi_snapshot; ui_pause; break ;;
                        *) printf '  %s[WARN]%s Invalid choice — pick 0, 1 or 2.\n' "$C_WRN" "$C_RST" ;;
                    esac
                done
                ;;
            3) clear_screen; run_efi_installer; ui_pause ;;
            4) clear_screen; run_abi_snapshot; ui_pause ;;
            0) clear_screen; exit 0 ;;
            *) menu_err="Invalid choice — pick 0, 1, 2, 3 or 4." ;;
        esac
    done
}

focus=
prefilled_problem=
prefilled_set=0
while [ "$#" -gt 0 ]; do
    case "$1" in
        --all|--wireless) focus=all; shift ;;
        --bluetooth)      focus=bluetooth; shift ;;
        --problem)        prefilled_problem="${2:-}"; prefilled_set=1; shift 2 ;;
        --check)          run_health_check; exit 0 ;;
        --install)        run_efi_installer; exit 0 ;;
        --abi)            run_abi_snapshot; exit 0 ;;
        *)                echo "Usage: $0 [--all | --wireless | --bluetooth | --check | --install | --abi]"; exit 1 ;;
    esac
done
if [ -z "$focus" ]; then
    show_tui_menu
fi

if [ "$(/usr/bin/id -u)" -ne 0 ]; then
    printf '\n  %s[INFO]%s Administrator access is used to collect wireless diagnostics.\n' "$C_INF" "$C_RST"
    if [ "$prefilled_set" -eq 1 ]; then
        exec /usr/bin/sudo /bin/bash "$0" "--$focus" --problem "$prefilled_problem"
    fi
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

wifi_log_owner=
start_wifi_log() {
    [ "$focus" != bluetooth ] || return 0
    local key=debug.itlwm_log_capture note
    if ! /usr/sbin/sysctl -n "$key" >/dev/null 2>&1; then
        note="Runtime Wi-Fi logging unavailable on this driver. Recording at its current level."
    else
        wifi_log_owner=$$
        if /usr/sbin/sysctl -w "$key=$wifi_log_owner" >/dev/null 2>&1 &&
           [ "$(/usr/sbin/sysctl -n "$key" 2>/dev/null)" = "$wifi_log_owner" ]; then
            note="Verbose Wi-Fi logging enabled for this recording."
        else
            note="Could not confirm temporary Wi-Fi logging. Recording at the current level."
        fi
    fi
    printf '%s\n' "$note" >> "$work/attempt.txt"
    printf '  %s[INFO]%s %s\n' "$C_INF" "$C_RST" "$note"
}

stop_wifi_log() {
    [ -n "$wifi_log_owner" ] || return 0
    /usr/sbin/sysctl -w "debug.itlwm_log_capture=-$wifi_log_owner" >/dev/null 2>&1 || :
    wifi_log_owner=
}

stop_recording() {
    stop_wifi_log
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
trap 'exit 130' INT TERM HUP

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
        /usr/bin/grep -aE '"(AirportItlwm-[^"]+|AWDL[^"]*|ITLAWDL[^"]*|SoftAP[^"]*|BlueTool[^"]*|BTLEAdv[^"]*|BluetoothFirmwareVersion|WCLScan(First|Last[^"]*))"[[:space:]]*=' |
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
ui_header "Grab Bug Logs" "macOS $os_version ($boot_build) | $wireless_log_level | auto-anonymized for GitHub Issues"
if [ "$prefilled_set" -eq 1 ]; then
    problem="$prefilled_problem"
    [ -n "$problem" ] && printf '  %s[INFO]%s Problem: %s%s%s\n' "$C_INF" "$C_RST" "$C_DIM" "$problem" "$C_RST"
else
    printf '  %sDescribe the problem%s %s(Enter to start, ESC to cancel):%s ' "$C_INF" "$C_RST" "$C_DIM" "$C_RST"
    if ! read_line_or_esc; then
        printf '  %sCancelled.%s\n' "$C_DIM" "$C_RST"
        exit 0
    fi
    problem="$REPLY_LINE"
fi
printf '%s\n' "$problem" > "$work/attempt.txt"
C_RST='' C_BOLD='' C_DIM='' C_PRI='' C_INF='' C_WRN='' C_ERR='' run_health_check > "$work/health-check.txt" 2>&1
printf '  %s[INFO]%s Saving initial interface state ...\n' "$C_INF" "$C_RST"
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
start_wifi_log
(
    while :; do
        stamp
        for interface in $wifi_interfaces awdl0; do
            /usr/sbin/netstat -nI "$interface" -b 2>&1 | /usr/bin/tail -n 2
        done
        registry_state | /usr/bin/grep -aE 'Listener|Peer|AirDrop|Frame|Data|AWDL(Queues|Ba|TxSample|FwGroup|Rx(Group|Dropped)|Listen(Rx|ByChan)|Roc(Started|Ended|Rx|LastUs))|Status|Error|Scan|Join|Associate|Country|WCL' |
            /usr/bin/awk '/"AWDL(Tx|Ba)Sample[0-9]+"/ {print; next} {print substr($0,1,250)}'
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

printf '\n  %s[REC]%s  %sRecording now.%s\n' "$C_WRN" "$C_RST" "$C_BOLD" "$C_RST"
case "$focus" in
    bluetooth) printf '  %sOpen System Settings > Bluetooth. Put a nearby device in pairing mode and wait ~30s.%s\n' "$C_DIM" "$C_RST" ;;
    *)         printf '  %sReproduce the problem once (Wi-Fi / AirDrop / Hotspot / Bluetooth) and wait for the result.%s\n' "$C_DIM" "$C_RST" ;;
esac
printf '  %sType a short event label + Enter to timestamp it, or press empty Enter to finish.%s\n' "$C_INF" "$C_RST"
printf '  %sExamples: hotspot-selected, bluetooth-off, hotspot-gone, watch-sleep-focus-on/off%s\n\n' "$C_DIM" "$C_RST"
if [ -t 0 ] && [ -t 1 ]; then
    C_RST="$C_RST" C_DIM="$C_DIM" C_PRI="$C_PRI" C_INF="$C_INF" C_WRN="$C_WRN" \
    /usr/bin/python3 - "$work/attempt.txt" 180 <<'PY'
import datetime, os, select, sys, termios, time, tty

attempt_path = sys.argv[1]
duration = int(sys.argv[2])
C_RST = os.environ.get("C_RST", "")
C_DIM = os.environ.get("C_DIM", "")
C_PRI = os.environ.get("C_PRI", "")
C_INF = os.environ.get("C_INF", "")
C_WRN = os.environ.get("C_WRN", "")

fd = os.open("/dev/tty", os.O_RDWR)
old = termios.tcgetattr(fd)
end_t = time.monotonic() + duration
buf = []
last_sec = -1

def draw(rem):
    col = C_WRN if rem <= 15 else C_INF
    mm, ss = divmod(rem, 60)
    text = "".join(buf)
    os.write(fd, f"\r\033[2K  {col}[{mm:02d}:{ss:02d} left]{C_RST} {C_DIM}Event note (Enter to finish):{C_RST} {text}".encode("utf-8"))

try:
    tty.setraw(fd)
    while True:
        rem = int(end_t - time.monotonic() + 0.999)
        if rem <= 0:
            os.write(fd, f"\r\033[2K  {C_WRN}[TIME]{C_RST} 3-minute recording window completed.\r\n".encode("utf-8"))
            break
        if rem != last_sec:
            draw(rem)
            last_sec = rem
        if not select.select([fd], [], [], 0.2)[0]:
            continue
        b = os.read(fd, 1)
        if not b or b == b"\x03":
            os.write(fd, b"\r\n")
            break
        if b == b"\x1b":
            if select.select([fd], [], [], 0.05)[0]:
                os.read(fd, 8)
            continue
        if b in (b"\r", b"\n"):
            marker = "".join(buf).strip()
            buf.clear()
            if not marker:
                os.write(fd, b"\r\033[2K")
                break
            now = datetime.datetime.now().astimezone()
            with open(attempt_path, "a") as f:
                f.write(f"Event: {now.strftime('%Y-%m-%d %H:%M:%S %z')} {marker}\n")
            os.write(fd, f"\r\033[2K  {C_PRI}[MARK]{C_RST} {C_DIM}{now.strftime('%H:%M:%S')}{C_RST}  {marker}\r\n".encode("utf-8"))
            last_sec = -1
            continue
        if b in (b"\x7f", b"\x08"):
            if buf:
                buf.pop()
                draw(rem)
            continue
        first = b[0]
        if first >= 0x80:
            need = 1 if (first & 0xE0) == 0xC0 else (2 if (first & 0xF0) == 0xE0 else 3)
            b += os.read(fd, need)
        ch = b.decode("utf-8", "ignore")
        if ch and ch >= " ":
            buf.append(ch)
            draw(rem)
finally:
    termios.tcsetattr(fd, termios.TCSADRAIN, old)
    os.close(fd)
PY
else
    record_end=$((SECONDS + 180))
    while [ "$SECONDS" -lt "$record_end" ]; do
        IFS= read -r -t "$((record_end - SECONDS))" marker || break
        [ -n "$marker" ] || break
        printf 'Event: %s %s\n' "$(stamp)" "$marker" >> "$work/attempt.txt"
        printf '  %s[MARK]%s %s\n' "$C_PRI" "$C_RST" "$marker"
    done
fi
stop_wifi_log
printf '  %s[INFO]%s Recording finished. Saving final snapshot, anonymizing & zipping ...\n' "$C_INF" "$C_RST"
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

# A stalled BLE scan can predate recording. Keep the last transition and
# command errors without collecting advertisements or device identifiers.
scan_predicate='process == "bluetoothd" AND ((category == "Server.LE.Scan" AND eventMessage CONTAINS "Scan state change:") OR (category == "Stack.HCI" AND (eventMessage CONTAINS "Command Status, orphan event" OR eventMessage CONTAINS "HCI expected event")))'
deadline 15 /usr/bin/log show --last boot --style compact --predicate "$scan_predicate" 2>&1 |
    /usr/bin/awk '/Scan state change:/ { last=$0; next } /orphan event|HCI expected event/ { print } END { if (last) print last }' > "$work/bluetooth-scan.txt"

patch_predicate='eventMessage CONTAINS[c] "[advsets]" OR eventMessage CONTAINS[c] "[runtime]" OR eventMessage CONTAINS[c] "[irklist]" OR eventMessage CONTAINS[c] "[localkeys]" OR eventMessage CONTAINS[c] "[spatial]" OR eventMessage CONTAINS[c] "[a2dpcheck]" OR eventMessage CONTAINS[c] "[pagein]" OR eventMessage CONTAINS[c] "BlueToolFixup" OR eventMessage CONTAINS[c] "enableExtendedAdvertising" OR eventMessage CONTAINS[c] "support for extended scans"'
bounded deadline 15 /usr/bin/log show --last boot --info --style compact --predicate "$patch_predicate" > "$work/patches.txt" 2>&1

if [ "$focus" != bluetooth ] && { [ -z "$wifi_interfaces" ] ||
    /usr/bin/grep -qi 'No Wi-Fi hardware installed' "$work/after.txt" ||
    ! /usr/bin/grep -qi 'com.zxystd.AirportItlwm' "$work/environment.txt"; }; then
    load_predicate='eventMessage CONTAINS[c] "itlwm" OR eventMessage CONTAINS[c] "IOPCIEDeviceWrapper" OR eventMessage CONTAINS[c] "IO80211Family" OR eventMessage CONTAINS[c] "IOSkywalkFamily" OR (process == "kernel" AND eventMessage CONTAINS[c] "iwm:")'
    bounded deadline 15 /usr/bin/log show --last boot --info --debug --style compact --predicate "$load_predicate" > "$work/kext-load.txt" 2>&1
    /usr/sbin/ioreg -p IOService -r -c IOPCIEDeviceWrapper -d 2 -w 0 > "$work/wifi-binding.txt" 2>&1
    # Class-code overrides can hide the controller from the normal 0280 filter.
    bounded deadline 10 /usr/bin/python3 -u - >> "$work/wifi-binding.txt" 2>&1 <<'PY'
import plistlib, re, subprocess
from pathlib import Path
from xml.parsers.expat import ExpatError

def number(value):
    return int.from_bytes(value, "little") if isinstance(value, bytes) else value

def pci_nodes(node, path):
    name = node.get("IORegistryEntryName", "")
    if re.fullmatch(r"[\w.-]{1,16}", name):
        path += "/" + name + "@" + node.get("IORegistryEntryLocation", "")
    if "vendor-id" in node and "device-id" in node:
        vendor, device = number(node["vendor-id"]), number(node["device-id"])
        cls = number(node.get("class-code"))
        ids = re.findall(r"pci(?:[0-9a-f]+,[0-9a-f]+|class,[0-9a-f]+)",
                         str(node.get("compatible", "")), re.I)
        if isinstance(vendor, int) and isinstance(device, int):
            code = f"{cls:06x}" if isinstance(cls, int) else "unknown"
            print(path, node.get("IOObjectClass", ""), f"{vendor:04x}:{device:04x}",
                  "class=" + code, *ids)
    elif re.fullmatch(r"RP[0-9]{2}|PXSX", name):
        print(path, node.get("IOObjectClass", ""), "no PCI identity")
    for child in node.get("IORegistryEntryChildren", []):
        pci_nodes(child, path)

print("[IODeviceTree PCI identities, independent of class code]")
try:
    tree = subprocess.check_output(["/usr/sbin/ioreg", "-a", "-p", "IODeviceTree", "-l"], timeout=5)
    # ioreg can emit boot-args with literal control bytes forbidden in XML 1.0.
    tree, count = re.subn(rb"[\x00-\x08\x0b\x0c\x0e-\x1f]", b"?", tree)
    if count:
        print("Invalid XML control bytes in ioreg output:", count)
    pci_nodes(plistlib.loads(tree), "")
except (OSError, subprocess.SubprocessError, plistlib.InvalidFileException, ExpatError) as error:
    print("IODeviceTree unavailable:", type(error).__name__)

def read_plist(path):
    try:
        with path.open("rb") as f:
            data = plistlib.load(f)
            return data if isinstance(data, dict) else {}
    except Exception:
        return {}

for bundle in Path("/Library/Extensions").glob("AirportItlwm*.kext"):
    print("Library/Extensions", bundle.name)
configs = sorted(Path("/Volumes").glob("*/EFI/OC/config.plist"))
print("[Mounted OpenCore candidates, boot source unverified]", len(configs))
for index, path in enumerate(configs, 1):
    cfg = read_plist(path)
    print("Candidate", index, "readable=" + str(bool(cfg)))
    for entry in cfg.get("ACPI", {}).get("Add", []):
        name = entry.get("Path", "")
        if re.search(r"network|wlan|wi-?fi|airport", name, re.I):
            print("ACPI/Add", name, "Enabled", entry.get("Enabled"))
    entries = cfg.get("Kernel", {}).get("Add", [])
    listed = {entry.get("BundlePath") for entry in entries}
    for bundle in (path.parent / "Kexts").glob("AirportItlwm*.kext"):
        if bundle.name not in listed:
            print("Absent from Kernel/Add", bundle.name)
    for entry in entries:
        bp = entry.get("BundlePath", "")
        if not bp.endswith(".kext") or "/" in bp:
            continue
        bundle = path.parent / "Kexts" / bp
        info = read_plist(bundle / "Contents/Info.plist")
        bid = info.get("CFBundleIdentifier", "")
        if not re.search(r"itlwm|IO80211|IOSkywalk", bp + " " + bid, re.I):
            continue
        print(bp, bid, info.get("AirportItlwmBuild", ""), "Enabled", entry.get("Enabled"),
              "Arch", entry.get("Arch"), "Min", entry.get("MinKernel"), "Max", entry.get("MaxKernel"))
        print("PlistPath OK", entry.get("PlistPath") == "Contents/Info.plist" and bool(info),
              "ExecutablePath OK", entry.get("ExecutablePath") == "Contents/MacOS/" + info.get("CFBundleExecutable", "")
              and (bundle / entry["ExecutablePath"]).is_file())
        for personality in info.get("IOKitPersonalities", {}).values():
            if "IOPCIMatch" in personality:
                print("IOPCIMatch", personality["IOPCIMatch"])
    for entry in cfg.get("Kernel", {}).get("Block", []):
        if entry.get("Enabled") and re.search(r"itlwm|IO80211|IOSkywalk", entry.get("Identifier", ""), re.I):
            print("Kernel/Block", entry["Identifier"], entry.get("MinKernel"), entry.get("MaxKernel"))
    for slot, props in cfg.get("DeviceProperties", {}).get("Add", {}).items():
        for key in ("vendor-id", "device-id", "class-code"):
            if isinstance(props.get(key), bytes):
                print(slot, key, props[key].hex())
PY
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
mac_re = re.compile(r'(?<![0-9a-fA-F])([0-9a-fA-F]{2}:[0-9a-fA-F]{2}:[0-9a-fA-F]{2}):([0-9a-fA-F]{2}:[0-9a-fA-F]{2}:[0-9a-fA-F]{2})\b')
ssid_re = re.compile(r'(?i)(\b(?:SSID|BSSID|Network Name)\s*[:=]\s*)([^\r\n]+)')
users_re = re.compile(r'/Users/[^/\s"\']+');

def mask_mac(m):
    full = m.group(0).lower()
    if full in ("00:25:00:ff:94:73", "ff:ff:ff:ff:ff:ff", "00:00:00:00:00:00"):
        return m.group(0)
    return m.group(1) + ":xx:xx:xx"

for p in work.glob("*.txt"):
    txt = p.read_text(errors="replace")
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
if ! anonymize_diagnostics; then
    printf '  [ERR] Could not anonymize diagnostics. No ZIP created.\n' >&2
    exit 1
fi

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
        printf '  %s[OK]%s Ready for GitHub Issues: %s%s%s\n' "$C_PRI" "$C_RST" "$C_DIM" "$base/${part##*/}" "$C_RST"
    done
}

archive="$base/EricWirelessDiagnostics-$boot_build-$(/bin/date +%Y%m%d-%H%M%S)-${work##*.}.zip"
if ! /usr/bin/zip -q -9 -X -j "$archive" "$work"/*; then
    printf '  %s[ERR]%s Archive could not be written.\n' "$C_ERR" "$C_RST"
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
        printf '  %s[INFO]%s Attach every ZIP part together in your GitHub Issue.\n' "$C_INF" "$C_RST"
        exit 0
    fi
    printf '  %s[WARN]%s Could not create all upload parts. Complete ZIP is saved below.\n' "$C_WRN" "$C_RST"
fi
printf '\n  %s[OK]%s Ready for GitHub Issues: %s%s%s %s(%s bytes)%s\n' "$C_PRI" "$C_RST" "$C_BOLD" "$archive" "$C_RST" "$C_DIM" "$bytes" "$C_RST"
