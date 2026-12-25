#!/bin/sh
# Builds with the commit and its UTC commit date in the version, so a built kext names the commit it came from.
# AIRPORTITLWM_BUILD becomes "_<yyyymmdd>-<commit>", the version banner's suffix and Info.plist AirportItlwmBuild.
# GIT_COMMIT and GIT_COMMIT_DATE carry the parts; the HAL publishes GIT_COMMIT as AirportItlwm-Commit.
# With no arguments it builds the Tahoe target exactly as the repository instructions describe.
set -eu
cd "$(dirname "$0")/.."

commit=$(git rev-parse --short=9 HEAD 2>/dev/null || echo unknown)
commit_date=$(TZ=UTC git show -s --format=%cd --date=format:%Y%m%d HEAD 2>/dev/null || echo unknown)

if [ $# -eq 0 ]; then
    set -- -parallelizeTargets -target AirportItlwm-Tahoe -configuration Debug -arch x86_64 build CODE_SIGNING_ALLOWED=NO
fi

exec xcodebuild -project itlwm.xcodeproj "$@" \
    GIT_COMMIT="${commit}" \
    GIT_COMMIT_DATE="${commit_date}" \
    AIRPORTITLWM_BUILD="_${commit_date}-${commit}"
