# WPA3-Enterprise 128-bit and Suite-B-192

WPA3-Enterprise provides 128-bit Transition and Only modes, plus Suite-B-192
where the adapter and firmware support GCMP-256 and BIP-GMAC-256. Apple’s
supplicant performs EAP authentication and TLS policy selection. The driver
handles RSN negotiation, key derivation, controlled-port state and firmware keys.
Hardware validation of the new Enterprise modes is pending.

## Status

| Area | Status | Evidence |
| --- | --- | --- |
| WPA3-Enterprise Transition/AKM 5 | `IMPLEMENTED_STATIC_VERIFIED` for the WCL path | RSN parsing, strict selection, PMF, EAPOL KDF/MIC, PMK/MSK handoff, and controlled port path reviewed |
| WPA3-Enterprise Only/AKM 5 | `IMPLEMENTED_STATIC_VERIFIED` for the WCL path | AKM 5 and CCMP are forced; MFPC/MFPR are required; AKM 1, TKIP, and WEP downgrade paths fail closed |
| Suite-B-192/AKM 12 protocol chain | `IMPLEMENTED_STATIC_VERIFIED` | 48-byte PMK, SHA-384 PRF, 24/32/32-byte KCK/KEK/TK, 24-byte EAPOL MIC, GCMP-256, BIP-GMAC-256, and Suite-B PMKID |
| Intel GCMP-256/BIP-GMAC drivers | `IMPLEMENTED_UNVERIFIED` | Source interfaces and Linux upstream behavior agree; no affected Intel hardware was exercised |
| Apple MSK/PMK delivery through WCL | `IMPLEMENTED_UNVERIFIED` | The FIX33 diagnostic showed WCL delivering cipher 9 with a 32-byte value. The driver accepts the observed 32/48-byte PMK form and retains prefix extraction for the older 64-byte Apple EAP MSK form |
| Apple EAP-TLS/802.1X Suite-B certificate policy | `BLOCKED_BY_EAP_SECURITY_POLICY` | TLS versions, groups, signatures, and certificate constraints are implemented inside Apple's closed supplicant and cannot be proven from this driver |
| Non-WCL WPA3-Enterprise mode selection | `PARTIAL` | PMK/MSK insertion works, but WPA3-only classification is not proven across the older Apple80211 association ABI |
| iwn Suite-B-192 | `UNSUPPORTED_BY_HARDWARE` | The Enterprise change's global MFP advertisement was reverted, and the iwn hardware key interface has no GCMP-256 install path |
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
    WCL->>RSN: 32/48-byte PMK prefix selected by the negotiated AKM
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
- Corrected the Key Data Length accessor to read the two bytes immediately
  before Key Data rather than the first two Key Data bytes.
- Restored the pre-Suite-B SHA1/SHA256 PTK output sizes and enabled AES Key
  Wrap for the AKM-defined Suite-B descriptor.

### WCL and Apple key handoff

- `AppleWCL::classifyLegacyAuth()` recognizes WPA3-Enterprise and rejects
  FT-EAP, mixed Personal/Enterprise, and WPA1+WPA3 combinations.
- WPA3-Enterprise Only is restricted to AKM 5, CCMP, and MFPC/MFPR.
- Suite-B-192 is restricted to AKM 12, GCMP-256, BIP-GMAC-256, MFPC/MFPR, and
  hardware/firmware GCMP-256 capability.
- WCL PMK/PMKSA objects accept 32- or 48-byte PMKs. The measured Tahoe WCL
  path delivers cipher 9 with 32 bytes; the code also accepts 48 bytes and
  extracts the AKM prefix from an older 64-byte EAP MSK form.
- The 48-byte value fits the existing `apple80211_key` `key[32]` plus `pad[30]`
  storage. No private Apple structure length was changed.
- Legacy WPA2-Enterprise keeps its original AKM 1 set. AKM 5 is added only for
  WPA3-Enterprise Transition or Only, preventing ordinary WPA2 from being
  upgraded solely because the AP advertises both AKMs.

### Intel

- iwm/iwx AX enables GCMP-256 only when firmware exposes the multi-queue RX
  capability used by Linux iwlwifi for GCMP. MFP is not globally advertised.
- iwm/iwx AX installs GCMP-256 with the firmware GCMP cipher and 32-byte key
  flag.
- iwx BZ/GL/BE MLD enables MFP, GCMP-256, and BIP-GMAC only when `SEC_KEY`
  version 1 is available.
- RX distinguishes old mvm `SEC_EXT` GCMP from new MLD `SEC_GCM`.
- iwn and non-MLD AX paths do not advertise the global MFP capability added by
  the Enterprise change. iwn's hardware key API remains CCMP-only, so
  Suite-B-192 is not advertised.

## Capability matrix

### macOS targets

The current packages cover Sonoma, Sequoia 15.2 and later, Tahoe and Golden Gate. Monterey and Ventura entries describe earlier source paths.

| Target | Apple path | WPA3-Enterprise 128 | Suite-B-192 |
| --- | --- | --- | --- |
| Monterey 12 | non-WCL | `PARTIAL`; PMK/MSK insertion present, WPA3-only classification not proven | Not claimed |
| Ventura 13 | non-WCL | `PARTIAL`; same boundary | Not claimed |
| Sonoma 14.0/14.4 | non-WCL | `PARTIAL`; same boundary | Not claimed |
| Sequoia 15.2–15.x | WCL | `IMPLEMENTED_STATIC_VERIFIED` subject to hardware capability | `IMPLEMENTED_UNVERIFIED`; Apple 48-byte WCL delivery not hardware-proven |
| Tahoe 26 | WCL | `IMPLEMENTED_STATIC_VERIFIED` subject to hardware capability | `IMPLEMENTED_UNVERIFIED`; Apple 48-byte WCL delivery not hardware-proven |
| Golden Gate 27 | WCL | `IMPLEMENTED_STATIC_VERIFIED` subject to hardware capability | `IMPLEMENTED_UNVERIFIED`; Apple 48-byte WCL delivery not hardware-proven |

### Intel families

| Family | PMF | GCMP-256 | BIP-GMAC-256 | WPA3-Enterprise 128 | Suite-B-192 |
| --- | --- | --- | --- | --- | --- |
| iwn | Not advertised | No | Software only | Not advertised | `UNSUPPORTED_BY_HARDWARE` |
| iwm/mvm | Not advertised | Multi-queue RX firmware capability | Software or firmware path | Not advertised | Hardware path conditional on multi-queue RX |
| iwx AX, non-MLD | Not advertised | Multi-queue RX firmware capability | Software or firmware path | Not advertised | Hardware path conditional on multi-queue RX |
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
