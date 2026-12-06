#!/bin/bash
# impact_check.sh - impact-map helper for Eric-AirportItlwm.
#
# Usage: scripts/impact_check.sh [--max N] <symbol>
# Symbol may contain letters, digits, '_', ':', '.', '-'.
#
# Reports definitions, writers, readers, call sites, Xcode target membership,
# and version/ABI gates for one symbol. Read-only; no external dependencies
# beyond git, plutil and python3.

set -u

usage()
{
    echo "usage: $0 [--max N] <symbol>" >&2
}

max=80
if [ "${1:-}" = "--max" ]; then
    if [ $# -lt 3 ]; then
        usage
        exit 2
    fi
    max=$2
    shift 2
    case "$max" in
        ''|*[!0-9]*)
            echo "impact_check: --max needs a positive integer, got '$max'" >&2
            exit 2
            ;;
    esac
    if [ "$max" -le 0 ]; then
        echo "impact_check: --max needs a positive integer, got '$max'" >&2
        exit 2
    fi
fi
if [ $# -ne 1 ]; then
    usage
    exit 2
fi
symbol=$1
case "$symbol" in
    *[!A-Za-z0-9_:.-]*)
        echo "impact_check: invalid symbol '$symbol'" >&2
        exit 2
        ;;
esac

repo=$(git rev-parse --show-toplevel 2>/dev/null) || {
    echo "impact_check: not inside a git repository" >&2
    exit 2
}
cd "$repo" || exit 2

head=$(git rev-parse --short HEAD)
echo "repo: $repo"
echo "HEAD: $head"
echo "symbol: $symbol"
echo

tmp=$(mktemp -d "${TMPDIR:-/tmp}/impact_check.XXXXXX") || exit 2
trap 'rm -rf "$tmp"' EXIT

escaped=$(printf '%s' "$symbol" | sed 's/[][\.*^$()+?{}|]/\\&/g')
git grep -n -I -E -- "$escaped" -- \
    ':!include/FwBinary.cpp' \
    ':!itlwm/firmware/**' \
    ':!**/build/**' \
    ':!build/**' \
    > "$tmp/hits" 2>/dev/null

total=$(wc -l < "$tmp/hits" | tr -d ' ')
if [ "$total" -eq 0 ]; then
    case "$symbol" in
        *::*)
            echo "impact_check: '$symbol' has no contiguous hits (qualified definitions"
            echo "commonly split across lines); treating as a navigation miss."
            exit 0
            ;;
    esac
    echo "DEFINITIONS: none"
    echo "WRITERS: none"
    echo "READERS/CONSUMERS: none"
    echo "CALL/EMIT SITES: none"
    echo "TARGET MEMBERSHIP: none"
    echo "VERSION/ABI GATES: none"
    echo
    echo "COUNTS: definitions=0 writers=0 readers=0 calls=0 files=0"
    echo "impact_check: symbol not found - add the map entry or fix the symbol" >&2
    exit 1
fi

cut -d: -f1 "$tmp/hits" | sort -u > "$tmp/files"

if command -v plutil >/dev/null 2>&1 &&
    plutil -convert json -o "$tmp/pbx.json" itlwm.xcodeproj/project.pbxproj 2>/dev/null; then
    python3 - "$tmp/pbx.json" "$tmp/files" > "$tmp/targets" <<'PY'
import json
import os
import sys

objects = json.load(open(sys.argv[1]))["objects"]

parents = {}
for key, value in objects.items():
    if value.get("isa") in ("PBXGroup", "PBXVariantGroup"):
        for child in value.get("children", []):
            parents[child] = key

def ref_path(ref_id):
    parts = []
    seen = set()
    current = ref_id
    while current and current not in seen:
        seen.add(current)
        entry = objects.get(current, {})
        part = entry.get("path")
        if not part and entry.get("isa") in ("PBXFileReference", "PBXVariantGroup"):
            part = entry.get("name")
        if part:
            parts.insert(0, part)
        current = parents.get(current)
    path = "/".join(parts)
    while path.startswith("./"):
        path = path[2:]
    return path

phase_targets = {}
for key, value in objects.items():
    if value.get("isa") != "PBXNativeTarget":
        continue
    name = value.get("name", key)
    for phase in value.get("buildPhases", []):
        target = objects.get(phase, {})
        if target.get("isa") == "PBXSourcesBuildPhase":
            phase_targets.setdefault(phase, []).append(name)

path_targets = {}
for phase, names in phase_targets.items():
    for build_file in objects[phase].get("files", []):
        entry = objects.get(build_file, {})
        ref = entry.get("fileRef")
        if not ref:
            continue
        path = ref_path(ref)
        if path:
            path_targets.setdefault(path, set()).update(names)

def targets_for(hit):
    if hit in path_targets:
        return [(hit, sorted(path_targets[hit]))]
    parts = hit.split("/")
    candidates = []
    for path, names in path_targets.items():
        pieces = path.split("/")
        if (len(pieces) <= len(parts) and parts[-len(pieces):] == pieces) or \
                (len(parts) == 1 and pieces[-1] == parts[0]):
            candidates.append((path, sorted(names)))
    return candidates

for path in open(sys.argv[2]):
    path = path.strip()
    if not path:
        continue
    matches = targets_for(path)
    if len(matches) == 1:
        print("%s -> %s" % (path, ", ".join(matches[0][1])))
    elif len(matches) > 1:
        detail = "; ".join("%s [%s]" % (m[0], ", ".join(m[1])) for m in matches)
        print("%s -> (ambiguous basename: %d candidates: %s)" %
              (path, len(matches), detail))
    else:
        print("%s -> (not in any Sources phase)" % path)
PY
    target_rc=$?
else
    target_rc=1
fi

if [ "$target_rc" -ne 0 ]; then
    echo "impact_check: warning: project.pbxproj parse failed; falling back to basename grep" >&2
    : > "$tmp/targets"
    while IFS= read -r file; do
        base=$(basename "$file")
        if grep -q -- "$base" itlwm.xcodeproj/project.pbxproj 2>/dev/null; then
            echo "$file -> (grep fallback: basename present, targets unresolved)" >> "$tmp/targets"
        else
            echo "$file -> (not referenced in project.pbxproj)" >> "$tmp/targets"
        fi
    done < "$tmp/files"
fi

gates='__IO80211_TARGET|__MAC_26_0|__MAC_15_|AIRPORT_WCL|IWX_FW_CMD_VER|FW_CMD_VER|compatible|api_limit|fw_api'
: > "$tmp/gates"
while IFS= read -r file; do
    git grep -n -I -E -- "$gates" -- "$file" >> "$tmp/gates" 2>/dev/null
done < "$tmp/files"

python3 - "$tmp/hits" "$max" "$symbol" <<'PY'
import re
import sys

hits_path, maximum, symbol = sys.argv[1], int(sys.argv[2]), sys.argv[3]
sym = re.escape(symbol)
pat = re.compile(r"(?<![\w])" + sym + r"(?![\w])") if symbol.replace("_", "").isalnum() else re.compile(sym)
quoted = re.compile(r'"[^"]*' + sym + r'[^"]*"')
setprop = re.compile(r'setProperty\s*\(\s*"' + sym + r'"')
writeop = re.compile(r"(\b" + sym + r"\s*(\+\+|--|[+\-*/%&|^]?=(?!=)))|((\+\+|--)\s*" + sym + r"\b)")
member_access = re.compile(r"(->|\.)\s*" + sym)
control_prefix = re.compile(r"^\s*(return|if|for|while|switch|case|else)\b")
init_decl = re.compile(
    r"^\s*(?:static|const|constexpr|inline|extern|volatile|signed|unsigned|long|short|"
    r"auto|mutable|register|struct|class|enum|union|typedef)\b[^=;{}()]*\b" +
    sym + r"\b\s*(\[[^\]]*\])?\s*=")
init_decl_plain = re.compile(
    r"^\s*[A-Za-z_][\w:<>,\s\*&]*\s+\b" + sym + r"\b\s*(\[[^\]]*\])?\s*=")
enum_member = re.compile(r"^\s*" + sym + r"\s*=\s*[^;]*,\s*(//.*)?$")
define_line = re.compile(r"^\s*#\s*define\s+" + sym + r"\b")
tag_decl = re.compile(r"^\s*(?:typedef\s+)?(?:struct|class|enum|union)\s+" +
                      sym + r"\s*[;{:}]")
typedef_decl = re.compile(r"^\s*typedef\b[^;]*\b" + sym + r"\b\s*(\[[^\]]*\])?\s*;")

defs, writers, readers, calls = [], [], [], []

for raw in open(hits_path, errors="replace"):
    raw = raw.rstrip("\n")
    pieces = raw.split(":", 2)
    if len(pieces) < 3:
        continue
    path, line, text = pieces
    where = "%s:%s: %s" % (path, line, text.strip())
    if not pat.search(text):
        continue
    stripped = text.strip()
    is_definition = False
    has_member_access = bool(member_access.search(text))
    if ((init_decl.match(text) or init_decl_plain.match(text)) and
            not has_member_access and not control_prefix.match(stripped)):
        is_definition = True
    elif enum_member.match(text) or define_line.match(text):
        is_definition = True
    elif tag_decl.match(text) or typedef_decl.match(text):
        is_definition = True
    elif (re.match(r"^\s*[^=;{}()]*\b" + sym + r"\b\s*(\[[^\]]*\])?\s*;", text) and
          not has_member_access and
          not re.match(r"^\s*(return|if|for|while|switch|case|else)\b", stripped)):
        is_definition = True
    elif re.search(r"\b" + sym + r"\s*\(", text):
        if (not re.search(r"(->|\.)\s*" + sym + r"\s*\(", text) and
                not re.match(r"^\s*(if|for|while|switch|return|else|case)\b", stripped)):
            if path.endswith((".h", ".hpp")):
                is_definition = True
            elif "=" not in text and (stripped.endswith(")") or
                                      stripped.endswith("{") or "::" in text):
                is_definition = True

    if is_definition:
        defs.append(where)
    elif quoted.search(text) and not setprop.search(text):
        readers.append(where)
    elif setprop.search(text) or writeop.search(text):
        writers.append(where)
    elif re.search(r"\b" + sym + r"\s*\(", text):
        calls.append(where)
    else:
        readers.append(where)

sections = [
    ("DEFINITIONS", defs),
    ("WRITERS", writers),
    ("READERS/CONSUMERS", readers),
    ("CALL/EMIT SITES", calls),
]

for title, entries in sections:
    print("%s:" % title)
    if not entries:
        print("  (none)")
    else:
        for entry in entries[:maximum]:
            print("  " + entry)
        if len(entries) > maximum:
            print("  ... truncated at %d of %d; rerun with --max" % (maximum, len(entries)))
    print()

print("COUNTS: definitions=%d writers=%d readers=%d calls=%d" %
      (len(defs), len(writers), len(readers), len(calls)))
if not defs:
    print("impact_check: warning: no definition found (string literal, split or external symbol)")
if not writers:
    print("impact_check: warning: no writers found")
if not readers and not calls:
    print("impact_check: warning: no readers or calls found")
PY
classifier_rc=$?
if [ "$classifier_rc" -ne 0 ]; then
    echo "impact_check: classifier failed (exit $classifier_rc); refusing to pass" >&2
    exit 2
fi

echo "TARGET MEMBERSHIP:"
head -n "$max" "$tmp/targets" | sed 's/^/  /'
if [ "$(wc -l < "$tmp/targets" | tr -d ' ')" -gt "$max" ]; then
    echo "  ... truncated at $max; rerun with --max"
fi

echo "VERSION/ABI GATES:"
if [ -s "$tmp/gates" ]; then
    head -n "$max" "$tmp/gates" | sed 's/^/  /'
    if [ "$(wc -l < "$tmp/gates" | tr -d ' ')" -gt "$max" ]; then
        echo "  ... truncated at $max; rerun with --max"
    fi
else
    echo "  (none)"
fi
echo
echo "files scanned: $(wc -l < "$tmp/files" | tr -d ' ')"
