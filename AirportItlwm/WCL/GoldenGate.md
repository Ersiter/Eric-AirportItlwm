# Golden Gate x86_64 components

The GoldenGate-27 workflow archive includes an embedded payload based on macOS 27.2.1 (26B131 / Darwin 27.2.0).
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

With the payload present, the module start entry checks compatibility on
Darwin 27.x only, before the root mount. It looks for one aligned call from `bsdinit_task`
to `load_init_program` within the reviewed frame boundaries. It also resolves
the mount routine from the call in `vfs_mount_at_path`. The 26B131 templates
still define the required instruction and argument layout. Only the reviewed
relative operands may vary. Missing, ambiguous or incompatible matches leave
the overlay disabled.

The one-time callback restores the original displacement for the running
kernel and mounts two read-only filesystems at the existing bundle paths.
Check the boot log for both "GoldenGate ... overlay before launchd
mounted (0)" messages, then verify configd's authentication and AirDrop discovery
and transfers on the target system. The overlay makes no changes to the system
volume.

## Station power policy

On Golden Gate, IWX accepts the standard disabled and 802.11 power-save modes.
A request before association supplies the policy for device and MAC setup.
A connected station updates both firmware tables. A rejected update returns
an error and restores the previous policy. Vendor-specific modes remain
unsupported. This control is independent of the optional system components.

The x86_64 26B131 KDK baseline and the [26B123 Skywalk profile](https://github.com/laobamac/SimpleBCM/blob/71854753a/Resources/NativeABI/GoldenGate.json)
agree on all 358 Ethernet, 338 network and 51 packet buffer pool entries.
[SimpleBCM also documents a 353-entry Ethernet layout](https://github.com/laobamac/SimpleBCM/blob/71854753a/Docs/Native-Universal.md)
on Darwin 27. The Golden Gate target uses the 358-entry layout. The OS build
number alone does not establish which layout is present.
