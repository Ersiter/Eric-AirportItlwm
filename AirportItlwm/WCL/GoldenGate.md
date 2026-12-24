# Golden Gate x86_64 components

The GoldenGate-27 workflow archive includes an embedded payload for macOS 27.2.1 (26B131 / Darwin 27.2.0).
It uses the same two bundle inputs as
[SimpleBCM fcec84c](https://github.com/laobamac/SimpleBCM/tree/fcec84c2afb00d28ff85d33e241afd826dfb5ae0).
The first is the x86_64 EAPOLController built from Apple's
[EAP8021X source](https://github.com/apple-oss-distributions/eap8021x/tree/89340102f408cbac3d6703fb56e0c5ee8755b01f)
with Golden Gate resources. The second is Apple's signed awdl_d2d.bundle
from Tahoe 26.7.3 (25G342). Preserve the Apple notices and signature.

The workflow downloads only the two pinned compressed inputs and the Apple
license. It checks the input digests and the compiled overlay before packaging.
The embedded components are specific to the Golden Gate target.

With MacKernelSDK prepared as for the other targets, supply a local copy of the
reviewed SimpleBCM inputs at build time.

    python3 scripts/prepare_goldengate_components.py /path/to/SimpleBCM /path/to/goldengate-data
    scripts/build.sh -target AirportItlwm-GoldenGate \
      -configuration Debug ARCHS=x86_64 ONLY_ACTIVE_ARCH=NO CODE_SIGNING_ALLOWED=NO \
      ITL_GOLDENGATE_COMPONENTS_DIR=/path/to/goldengate-data build

The Xcode target can also compile without the payload directory for driver ABI
checks. Such builds do not mount the two components. The generated data are
local build inputs and are kept outside the source tree.

With the payload present, the module start entry checks the 26B131 kernel
instructions and arms a one-time callback before launchd. The callback restores
the original call and mounts two read-only filesystems at the existing bundle
paths. Check the boot log for both "GoldenGate ... overlay before launchd
mounted (0)" messages, then verify configd's authentication and AirDrop discovery
and transfers on the target system. The overlay makes no changes to the system
volume.
