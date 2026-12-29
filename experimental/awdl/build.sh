#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
case "${1:-}" in
    zig|rust) ;;
    *) echo "usage: $0 zig|rust /absolute/output/directory" >&2; exit 2 ;;
esac
[[ ${2:-} == /* ]] || { echo "An absolute output directory is required" >&2; exit 2; }
out="$2/$1"
mkdir -p "$out/obj"
object="$out/obj/overlap.o"
if [[ $1 == zig ]]; then
    zig build-obj experimental/awdl/overlap.zig -target x86_64-macos.10.15 -mcpu baseline \
        -O ReleaseFast -mno-red-zone -fno-omit-frame-pointer -fno-unwind-tables \
        -fno-compiler-rt -fstrip -femit-bin="$object"
else
    MACOSX_DEPLOYMENT_TARGET=10.15 rustc --edition=2021 --crate-type=lib --emit=obj \
        -C panic=abort -C opt-level=2 -C no-redzone=yes -C force-frame-pointers=yes \
        -C force-unwind-tables=no -C no-vectorize-loops -C no-vectorize-slp \
        --target x86_64-apple-darwin experimental/awdl/overlap.rs -o "$object"
fi
imports=$(nm -u "$object")
[[ -z $imports ]] || { echo "$imports" >&2; exit 1; }
scripts/build.sh -parallelizeTargets -target AirportItlwm-Tahoe -configuration Debug \
    -arch x86_64 build CODE_SIGNING_ALLOWED=NO OBJROOT="$out/obj" SYMROOT="$out/products" \
    SHARED_PRECOMPS_DIR="$out/precomps" \
    'OTHER_CPLUSPLUSFLAGS=$(inherited) -DITL_EXTERNAL_AWDL_OVERLAP' \
    'OTHER_LDFLAGS=$(inherited) "$(OBJROOT)/overlap.o"'
