#!/bin/bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
LABEL="com.ersiter.eric-awdl-rtgd"
BIN_DST="/usr/local/libexec/eric-awdl-rtgd"
PLIST_DST="/Library/LaunchDaemons/${LABEL}.plist"

install_daemon() {
    echo "==> Compiling eric-awdl-rtgd (x86_64)..."
    local tmp_bin
    tmp_bin="$(mktemp /tmp/eric-awdl-rtgd.XXXXXX)"
    clang -O2 -Wall -Wextra -Werror -arch x86_64 \
        -o "$tmp_bin" "$SCRIPT_DIR/eric_awdl_rtgd.c" \
        -framework CoreFoundation -framework IOKit

    echo "==> Installing $BIN_DST and $PLIST_DST (sudo required)..."
    sudo mkdir -p /usr/local/libexec
    sudo install -m 755 "$tmp_bin" "$BIN_DST"
    rm -f "$tmp_bin"
    sudo install -m 644 "$SCRIPT_DIR/${LABEL}.plist" "$PLIST_DST"
    sudo chown root:wheel "$BIN_DST" "$PLIST_DST"

    sudo launchctl bootout "system/${LABEL}" 2>/dev/null || true
    sudo launchctl bootstrap system "$PLIST_DST"
    sudo launchctl kickstart -k "system/${LABEL}" 2>/dev/null || true

    echo "==> Installed and started ${LABEL}. Current status:"
    "$BIN_DST" --status || true
}

uninstall_daemon() {
    echo "==> Stopping and removing ${LABEL} (sudo required)..."
    sudo launchctl bootout "system/${LABEL}" 2>/dev/null || true
    sudo rm -f "$PLIST_DST" "$BIN_DST"
    echo "==> Removed."
}

usage() {
    cat <<EOF
Usage: sudo $0 <command>

  install    Compile eric-awdl-rtgd and install/start the root LaunchDaemon
             (${LABEL}). Requires sudo; nothing is installed otherwise.
  uninstall  Stop the daemon and remove ${BIN_DST} and ${PLIST_DST}.
  status     Print daemon status; exits non-zero when not installed.

Running this script with no argument or an unknown argument only prints this
usage. It never touches /Library/LaunchDaemons or launchctl in that case.
EOF
}

case "${1:-}" in
    install)   install_daemon ;;
    uninstall) uninstall_daemon ;;
    status)
        if [[ -x "$BIN_DST" ]]; then
            "$BIN_DST" --status
        else
            echo "eric-awdl-rtgd is not installed at $BIN_DST"
            exit 1
        fi
        ;;
    *)
        usage
        exit 2
        ;;
esac
