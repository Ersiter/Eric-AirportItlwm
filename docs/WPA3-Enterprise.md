# WPA3-Enterprise 128-bit and Suite-B-192

The main branch integrates the WPA3-Enterprise and Suite-B-192 implementation from `95b3b33`, STA scan corrections and AWDL GO resource handling. The original implementation base is `641913ceeb9a33c9a8da06a0b543c38274602219`. Joint hardware acceptance remains pending.

The implementation separates what is statically established from what still
requires Apple-private ABI or physical hardware evidence. It does not claim a
live connection, Wi-Fi Alliance certification, or a verified Apple EAP-TLS
Suite-B policy.

## Status

| Area | Status | Evidence |
| --- | --- | --- |
| WPA3-Enterprise Transition/AKM 5 | `IMPLEMENTED_STATIC_VERIFIED` for the WCL path | RSN parsing, strict selection, PMF, EAPOL KDF/MIC, PMK/MSK handoff, and controlled port path reviewed |
| WPA3-Enterprise Only/AKM 5 | `IMPLEMENTED_STATIC_VERIFIED` for the WCL path | AKM 5 and CCMP are forced; MFPC/MFPR are required; AKM 1, TKIP, and WEP downgrade paths fail closed |
| Suite-B-192/AKM 12 protocol chain | `IMPLEMENTED_STATIC_VERIFIED` | 48-byte PMK, SHA-384 PRF, 24/32/32-byte KCK/KEK/TK, 24-byte EAPOL MIC, GCMP-256, BIP-GMAC-256, and Suite-B PMKID |
| Intel GCMP-256/BIP-GMAC drivers | `IMPLEMENTED_UNVERIFIED` | Source interfaces and Linux upstream behavior agree; no affected Intel hardware was exercised |
| 48-byte PMK delivery through closed Apple WCL | `BLOCKED_BY_APPLE_ABI` | Open Apple code supplies a 64-byte MSK to IO80211; the private WCL conversion to a 48-byte PMK is not visible |
| Apple EAP-TLS/802.1X Suite-B certificate policy | `BLOCKED_BY_EAP_SECURITY_POLICY` | TLS versions, groups, signatures, and certificate constraints are implemented inside Apple's closed supplicant and cannot be proven from this driver |
| Non-WCL WPA3-Enterprise mode selection | `PARTIAL` | PMK/MSK insertion works, but WPA3-only classification is not proven across the older Apple80211 association ABI |
| iwn Suite-B-192 | `UNSUPPORTED_BY_HARDWARE` | Firmware can advertise PMF, but the iwn hardware key interface has no GCMP-256 install path |
| FT-EAP, FT-EAP-SHA384, FILS | Not claimed | Deliberately rejected or left outside this implementation |

## Authentication and key flow

```mermaid
sequenceDiagram
    participant EAP as Apple eapolclient
    participant WCL as IO80211/WCL
    participant RSN as net80211 PAE
    participant FW as Intel firmware
    participant AP as Authenticator

    AP->>RSN: Beacon/Probe RSNE (AKM, ciphers, MFPC/MFPR)
    RSN->>RSN: Select no-downgrade AKM/cipher policy
    RSN-->>AP: (Re)Association with RSNE/PMKID
    RSN->>EAP: Controlled-port EAPOL begins
    EAP->>WCL: EAP success and 64-byte MSK
    WCL->>RSN: PMK/MSK key object (32 or 48 bytes after Apple conversion)
    RSN->>RSN: Add PMKSA; Suite-B PMKID waits for KCK
    AP->>RSN: 4-way M1/ANonce
    RSN->>RSN: PTK KDF and M2 MIC
    RSN-->>AP: M2/SNonce/MIC
    AP->>RSN: M3/GTK/IGTK/BIGTK
    RSN->>FW: Install PTK, GTK, IGTK/BIGTK
    RSN->>RSN: Derive Suite-B PMKID from KCK after handshake
    RSN-->>AP: M4
    RSN->>RSN: Authorize controlled port
```

The driver does not implement EAP or TLS. Apple remains responsible for EAP
methods, credentials, Keychain, certificate validation, and MSK generation.

## Security parameters

| Parameter | WPA2-Enterprise | WPA3-Enterprise 128 | Suite-B-192 |
| --- | --- | --- | --- |
| AKM selector | `00-0F-AC:1` | `00-0F-AC:5` | `00-0F-AC:12` |
| PMK | 32 bytes | 32 bytes | 48 bytes |
| PTK KDF | SHA-1 PRF | SHA-256 KDF | SHA-384 PRF |
| KCK | 16 bytes | 16 bytes | 24 bytes |
| KEK | 16 bytes | 16 bytes | 32 bytes |
| TK | 16-byte CCMP TK | 16-byte CCMP TK | 32-byte GCMP-256 TK |
| EAPOL MIC | 16-byte HMAC-SHA1/AES-CMAC by descriptor | 16-byte AES-CMAC | 24-byte HMAC-SHA384 |
| Pairwise/group data cipher | CCMP or legacy | CCMP-128 | GCMP-256 |
| Management integrity | optional BIP-CMAC-128 | BIP-CMAC-128/GMAC | BIP-GMAC-256 |
| PMF | optional | MFPR for Only; PMF required in this implementation | MFPC and MFPR required |
| PMKID | HMAC-SHA1/SHA256(PMK) | HMAC-SHA256(PMK) | Truncate-128 HMAC-SHA384(KCK, `PMK Name || AA || SPA`) |

The Suite-B PMKID is intentionally not derived from the PMK before the
four-way handshake. The PMKSA entry stores the KCK once available and derives
the PMKID from the current authenticator/supplicant addresses.

## Implemented changes

### RSN and EAPOL

- Added AKM 12, GCMP-256, and BIP-GMAC-256 RSN selectors.
- Added variable PMK, PTK, MIC, Key Data, KCK, and KEK lengths without changing
  the global 32-byte WPA2/SAE PMK definition.
- Added SHA-384/SHA-384 PRF and HMAC-SHA384 helpers.
- Added dynamic EAPOL MIC/Key Data offsets for the 24-byte Suite-B MIC.
- Added AES Key Wrap with a 32-byte KEK.
- Added AES-256-GCM for GCMP-256 and AES-GMAC-128/256 for BIP-GMAC.
- Added management-frame MMIE construction/parsing, beacon timestamp masking,
  IPN replay checks, and hardware-path MMIE removal.
- Added Suite-B PMKSA KCK storage and address-bound PMKID regeneration.

### WCL and Apple key handoff

- `AppleWCL::classifyLegacyAuth()` recognizes WPA3-Enterprise and rejects
  FT-EAP, mixed Personal/Enterprise, and WPA1+WPA3 combinations.
- WPA3-Enterprise Only is restricted to AKM 5, CCMP, and MFPC/MFPR.
- Suite-B-192 is restricted to AKM 12, GCMP-256, BIP-GMAC-256, MFPC/MFPR, and
  hardware/firmware GCMP-256 capability.
- WCL PMK/MSK/PMKSA objects accept 32- or 48-byte PMKs, while PTK/GTK lengths
  remain unchanged.
- The 48-byte value fits the existing `apple80211_key` `key[32]` plus `pad[30]`
  storage. No private Apple structure length was changed.

### Intel

- iwm/iwx AX advertises GCMP-256 only when firmware exposes the multi-queue RX
  capability used by Linux iwlwifi for GCMP.
- iwm/iwx AX installs GCMP-256 with the firmware GCMP cipher and 32-byte key
  flag.
- iwx BZ/GL/BE MLD installs GCMP-256 and BIP-GMAC through `SEC_KEY` version 1.
- RX distinguishes old mvm `SEC_EXT` GCMP from new MLD `SEC_GCM`.
- iwn advertises MFP only when the firmware TLV advertises MFP. Its hardware
  key API remains CCMP-only, so Suite-B-192 is not advertised.

## Capability matrix

### macOS targets

| Target | Apple path | WPA3-Enterprise 128 | Suite-B-192 |
| --- | --- | --- | --- |
| Monterey 12 | non-WCL | `PARTIAL`; PMK/MSK insertion present, WPA3-only classification not proven | Not claimed |
| Ventura 13 | non-WCL | `PARTIAL`; same boundary | Not claimed |
| Sonoma 14.0/14.4 | non-WCL | `PARTIAL`; same boundary | Not claimed |
| Sequoia 15.2 | WCL | `IMPLEMENTED_STATIC_VERIFIED` subject to hardware capability | `IMPLEMENTED_UNVERIFIED`; Apple 48-byte WCL delivery not hardware-proven |
| Tahoe 26 | WCL | `IMPLEMENTED_STATIC_VERIFIED` subject to hardware capability | `IMPLEMENTED_UNVERIFIED`; Apple 48-byte WCL delivery not hardware-proven |
| GoldenGate 27 | WCL | `IMPLEMENTED_STATIC_VERIFIED` subject to hardware capability | `IMPLEMENTED_UNVERIFIED`; Apple 48-byte WCL delivery not hardware-proven |

### Intel families

| Family | PMF | GCMP-256 | BIP-GMAC-256 | WPA3-Enterprise 128 | Suite-B-192 |
| --- | --- | --- | --- | --- | --- |
| iwn | firmware `IWN_UCODE_TLV_FLAGS_MFP` | No | Software only | Conditional on firmware PMF and CCMP | `UNSUPPORTED_BY_HARDWARE` |
| iwm/mvm | `IEEE80211_C_MFP` | Multi-queue RX firmware capability | Software or firmware path | Conditional on firmware | Hardware path conditional on multi-queue RX |
| iwx AX, non-MLD | `IEEE80211_C_MFP` | Multi-queue RX firmware capability | Software or firmware path | Conditional on firmware | Hardware path conditional on multi-queue RX |
| iwx BZ/GL/BE MLD | `IEEE80211_C_MFP` when `SEC_KEY` v1 | `SEC_KEY` v1 | `SEC_KEY` v1 | Conditional on firmware | Conditional on MLD API and `SEC_KEY` v1 |

Intel ARK pages did not expose a machine-checkable WPA3-Enterprise Only field.
The capability conclusions above come from Intel's upstream `iwlwifi` driver
interfaces, not a generic product-family assumption. BE200/BE201 support was
not projected onto older AC/AX families.

## Upstream references

| Repository | Commit | Relevant files/functions | Use |
| --- | --- | --- | --- |
| [apple-oss-distributions/eap8021x](https://github.com/apple-oss-distributions/eap8021x) | `6f181a4221f6a0a8bf9559894818cb4f0f369b25` | `eapolclient.tproj/Supplicant.c:set_wpa_key_info`, `eapolclient.tproj/EAPOLSocket.c:EAPOLSocketSetWPAKey`, `EAP8021X.fproj/EAP.h:kEAPMasterSessionKeyMinimumSize` | Establishes that Apple's open supplicant hands a 64-byte MSK to IO80211 |
| [hostap](https://w1.fi/hostap.git) / [Android mirror](https://android.googlesource.com/platform/external/wpa_supplicant_8) | `ab49c33aef291e4d9cabe9a16f535bca40569a10` | `src/common/wpa_common.c`, `src/common/wpa_common.h`, `src/crypto/sha384-prf.c`, `src/rsn_supp/wpa.c`, `src/ap/wpa_auth.c`, PMKSA cache code | AKM/cipher constraints, SHA-384 PRF label and length, HMAC-SHA384 MIC, Suite-B PMKID, EAPOL layout |
| [torvalds/linux](https://github.com/torvalds/linux) | `4f069ab1ec243e6b60dc438772905855c60774e8` | `drivers/net/wireless/intel/iwlwifi/mvm/mac80211.c`, `mvm/rx.c`, `mvm/sta.c`, `fw/api/rx.h`, `mld/mac80211.c`, `mld/rx.c`, `mld/key.c`, `net/mac80211/wpa.c`, `net/mac80211/aes_gmac.c` | Firmware capability gates, old/new RX status values, GCMP/BIP key flags, MMIE lifetime, GCMP AAD/nonce behavior |
| [openbsd/src](https://github.com/openbsd/src) | `264cada888a0ba4fbe24dd8ce07e55337472211d` | `sys/net80211/ieee80211_crypto*.c`, `ieee80211_pae_*.c`, `ieee80211_node.c` | Existing net80211 state machines and terminology; current files were not copied wholesale |
| [retropineaple/ForbiddenItlwm](https://github.com/retropineaple/ForbiddenItlwm) | `11a7a84880cb08f5905e82d5b2987307fc649ca0` | WCL Enterprise integration history | Community integration cross-check only |
| [laobamac/itlwm](https://github.com/laobamac/itlwm) | `83c423ec5e9791d4f0a5a42cc97e98133642230a` | Apple WCL Enterprise flow | Community integration cross-check only |
| [DGBooth/AirportRTW89-MT7922](https://github.com/DGBooth/AirportRTW89-MT7922) | `1b136b68445376b57a116061accb9998a299c1ab` | Apple link-up, EAPOL, MSK/PMKSA flow | Cross-chip integration cross-check only |

Community repositories were not treated as cryptographic authorities.

## First static review

### Confirmed and fixed

1. Suite-B PTK derivation passed a 23-byte label to the SHA-384 PRF. Hostap uses
   `strlen("Pairwise key expansion")`, which is 22 bytes. The extra NUL produced
   the wrong PTK and would break every AKM 12 handshake.
2. IWM/IWX AX RX treated GCMP as `SEC_CCM`. Old mvm firmware reports GCMP as
   `SEC_EXT`, so the packet was rejected after successful hardware decryption.
3. BZ/MLD uses a different RX API and reports GCMP as `SEC_GCM`. A single RX
   value for all iwx generations was incorrect.
4. Hardware BIP-GMAC frames retain the MMIE for host replay processing and
   removal. The hardware post-processing path cleared the Protected bit but did
   not remove the MMIE.
5. IGTK KDE construction and validation were fixed to use the actual 16- or
   32-byte management key instead of a hard-coded 16 bytes.
6. AES-GCM encryption now increments the initial counter before GCTR; GHASH
   right-shift direction, QoS AAD masking, and BIP nonce byte order were fixed.
7. `rsnHasGroupMgmtCipher()` read the group-management suite from an incorrect
   pairwise-list offset.
8. Non-WCL PMK/MSK/PMKSA key insertion no longer returns unconditional success
   while ignoring the key.
9. Non-WCL key logging now validates `key_len` and `key_rsc_len` before
   `hexdump`, preventing a malformed or 64-byte MSK object from reading beyond
   `apple80211_key`.
10. Protected beacons now remove the hardware-validated MMIE before beacon
    parsing, matching the multicast management-frame path.
11. New GCM/SHA-384 scratch-buffer cleanup uses a non-elidable volatile wipe
    instead of relying on optimizable `memset`.

### Rejected or deliberately not changed

- A 32-byte PMK is not padded, truncated, or expanded to 48 bytes. AKM 12
  rejects a 32-byte PMK.
- iwn was not given GCMP-256 or Suite-B capability merely because firmware
  advertises MFP.
- iwx AX was not given GCMP-256 when firmware lacks the multi-queue RX
  capability used by Intel's upstream driver.
- Existing WPA2, SAE, and OWE KDF/MIC selection was left unchanged except where
  the new variable-length helpers required a mechanical length argument.
- The driver does not try to replace Apple certificate validation or invent a
  CNSA TLS policy.

## Counter-review

| Hypothesis | Counter-check | Result |
| --- | --- | --- |
| The SHA-384 label should include the terminating NUL | Hostap `sha384_prf_bits()` calls `os_strlen(label)` | Confirmed bug; fixed to 22 |
| GCMP should use `SEC_CCM` on all Intel generations | Old mvm uses `SEC_EXT`; new MLD uses `SEC_GCM` | Confirmed; split by API |
| Intel firmware strips the BIP MMIE | Linux MLD RX retains MMIE; mac80211 parses it under `RX_FLAG_DECRYPTED` and then trims it | Confirmed host trim required |
| 48 might be the complete MSK | Open Apple code uses a 64-byte MSK; 48 is the Suite-B PMK length | Rejected |
| A 48-byte PMK can be synthesized from the first 32 bytes | PMK length changes the SHA-384 KDF input and Suite-B security parameters | Rejected |
| BIP-GMAC-256 can reuse the 16-byte IGTK KDE layout | IGTK KDE carries an explicit key length; Suite-B requires 32 bytes | Rejected |
| Every Intel AC/AX device supports GCMP-256 | Upstream capability is firmware/family dependent | Rejected |
| A successful compile proves the WCL passes 48 bytes | The private Apple conversion occurs before `installWCLKey` | Remains `BLOCKED_BY_APPLE_ABI` |

## Verification

The host verification harness was temporary and is intentionally not checked
into this repository. It covered:

- AES-128/256-GCM NIST-style ciphertext/tag vectors.
- AES-GMAC-128/256 known-answer vectors.
- A complete BIP-GMAC beacon-body/MMIE vector generated independently with
  Node.js/OpenSSL, including timestamp masking, IPN/nonce byte order, MMIE
  parsing, short/wrong-element rejection, and MIC failure.
- SHA-384 PRF and HMAC-SHA384 vectors.
- Suite-B PMKID known-answer test.
- RFC 3394 section 4.3 AES Key Wrap with a 256-bit KEK and 128-bit key data.
- WCL Enterprise classification, RSN selector parsing, 32/48-byte PMK policy,
  downgrade rejection, and Suite-B capability requirements.

Debug/x86_64 Xcode builds were run with `CODE_SIGNING_ALLOWED=NO`. Results are
recorded at the end of this branch handoff.

## Remaining evidence required before a live-support claim

1. Capture the private WCL key command on supported Apple silicon/Intel macOS and
   prove that `APPLE80211_CIPHER_MSK`/`PMKSA` eventually carries the correct
   48-byte Suite-B PMK while `key_len == 48`.
2. Run an EAP-TLS Suite-B-192 AP profile and confirm that Apple selects an
   approved TLS version, group, signature algorithm, and certificate chain.
3. Test WPA3-Enterprise 128-bit Only, Transition, GCMP-256, PMF, roaming, and
   rekeying on representative iwm, iwx AX, and BE200/BE201 hardware.
4. Exercise MLO link add/remove and BIP-GMAC hardware replay behavior on
   `SEC_KEY` v1 firmware.
5. Verify non-WCL Sonoma/Ventura Apple80211 association metadata before claiming
   WPA3-Enterprise support there.

Until those checks are complete, this branch is a statically reviewed
implementation, not a hardware-certified WPA3-Enterprise product.
