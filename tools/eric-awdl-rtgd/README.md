# iPhone Mirroring over AWDL

**Experimental · Intel macOS · Optional helper**

[Apple’s requirements](https://support.apple.com/en-us/120421) include macOS 15 or later on Apple silicon or a Mac with T2, an iPhone running iOS 18 or later with a passcode, and the same Apple Account with two-factor authentication. Keep Wi-Fi and Bluetooth on and the nearby iPhone locked. Use a driver build matching your macOS version.

On a Hackintosh, [Mirra](https://github.com/eiyuumiru/Mirra) is a separate, experimental compatibility tool. Its bridge requires a second compatible jailbroken iPhone running iOS 15 or later. The iPhone you control needs no jailbreak. Check Mirra’s compatibility matrix before proceeding. This driver and helper cannot supply authentication or replace the bridge.

## When to use it

Enable `-itlawdl`, restart and test mirroring first. If the app connects but video stutters over `awdl0`, try this helper. It watches for an active session and requests real-time traffic through the driver's [MPRemoteCamera registration handler](../../AirportItlwm/AirportItlwmAWDLInterface.cpp). It clears its request when the session disappears. The peer controls its own airtime. End-to-end operation and performance gains remain unverified.

## Install and check

From the repository root on the Mac, with Xcode Command Line Tools installed, run the following commands. Installation compiles the helper and starts a system LaunchDaemon with administrator privileges.

```sh
cd tools/eric-awdl-rtgd
/bin/bash Install-EricAWDLRTGD.command install
```

While mirroring, check the session from the same directory.

```sh
sudo /bin/bash Install-EricAWDLRTGD.command status
```

Look for `present=1` (driver interface found), `connected=1` (matching session detected) and `rtg_active=1` (driver reports registration). Compare playback with and without the helper. If initial pairing fails, check the Apple or Mirra prerequisites first.

To stop the daemon and remove its installed files, run the following command.

```sh
/bin/bash Install-EricAWDLRTGD.command uninstall
```

Adapted from [RTLAirLink](https://github.com/xnpty/RTLAirLink).
