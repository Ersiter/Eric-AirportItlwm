#pragma once

#include <HAL/ItlSap.hpp>
#include <Airport/apple80211_var.h>
#include <crypto/sha1.h>
#include <net80211/ieee80211_crypto.h>
#include <net80211/ieee80211_priv.h>

static inline int
ItlSapConfigureSecurity(struct ieee80211com *ic, const ItlSapConfig &config)
{
    if (config.security == ItlSapSecurityMode::Open)
        return 0;

    struct ieee80211_wpaparams wpa = {};
    wpa.i_enabled = 1;
    wpa.i_protos = IEEE80211_WPA_PROTO_WPA2;
    wpa.i_ciphers = IEEE80211_WPA_CIPHER_CCMP;
    wpa.i_groupcipher = IEEE80211_WPA_CIPHER_CCMP;
    const bool sae = config.security == ItlSapSecurityMode::Wpa3Sae ||
        config.security == ItlSapSecurityMode::Wpa3Transition;
    const bool psk = config.security == ItlSapSecurityMode::Wpa2Psk ||
        config.security == ItlSapSecurityMode::Wpa3Transition;
    wpa.i_akms = (psk ? IEEE80211_WPA_AKM_PSK : 0) |
        (sae ? IEEE80211_WPA_AKM_SAE : 0);
    if (ieee80211_ioctl_setwpaparms(ic, &wpa) != ENETRESET)
        return EINVAL;

    ic->ic_sap_sae_mode = config.security == ItlSapSecurityMode::Wpa3Sae ? 2 :
        config.security == ItlSapSecurityMode::Wpa3Transition ? 1 : 0;
    if (config.security == ItlSapSecurityMode::Wpa3Sae)
        ic->ic_flags |= IEEE80211_F_MFPR;
    else
        ic->ic_flags &= ~IEEE80211_F_MFPR;

    const bool pmk = config.key.cipher == APPLE80211_CIPHER_PMK;
    if (pmk && (sae || config.credentialLength != sizeof(ic->ic_psk)))
        return EINVAL;
    if (psk) {
        if (pmk) {
            memcpy(ic->ic_psk, config.credential, sizeof(ic->ic_psk));
        } else if (config.credentialLength >= 8 &&
                   config.credentialLength < sizeof(config.credential)) {
            char passphrase[sizeof(config.credential)] = {};
            memcpy(passphrase, config.credential, config.credentialLength);
            const int error = pbkdf2_sha1(passphrase, config.ssid,
                config.ssidLength, 4096, ic->ic_psk, sizeof(ic->ic_psk));
            explicit_bzero(passphrase, sizeof(passphrase));
            if (error)
                return error;
        } else {
            return EINVAL;
        }
        ic->ic_flags |= IEEE80211_F_PSK;
    }

    if (sae) {
        if (config.credentialLength < 8 || config.credentialLength > sizeof(ic->ic_sae_password))
            return EINVAL;
        memcpy(ic->ic_sae_password, config.credential,
            config.credentialLength);
        ic->ic_sae_password_len = config.credentialLength;
        if (ieee80211_sae_password_to_pt(ic->ic_sae_pt, config.credential,
                config.credentialLength, config.ssid, config.ssidLength) != 0)
            return EINVAL;
        ic->ic_sae_pt_valid = 1;
    } else {
        explicit_bzero(ic->ic_sae_password, sizeof(ic->ic_sae_password));
        explicit_bzero(ic->ic_sae_pt, sizeof(ic->ic_sae_pt));
        ic->ic_sae_password_len = 0;
        ic->ic_sae_pt_valid = 0;
    }
    if (ic->ic_bss) {
        ic->ic_bss->ni_rsnprotos = ic->ic_rsnprotos;
        ic->ic_bss->ni_rsnakms = ic->ic_rsnakms;
        ic->ic_bss->ni_rsnciphers = ic->ic_rsnciphers;
        ic->ic_bss->ni_rsngroupcipher = ic->ic_rsngroupcipher;
        ic->ic_bss->ni_rsngroupmgmtcipher = ic->ic_rsngroupmgmtcipher;
        ic->ic_bss->ni_rsncaps = (ic->ic_caps & IEEE80211_C_MFP) ?
            IEEE80211_RSNCAP_MFPC : 0;
        if (ic->ic_flags & IEEE80211_F_MFPR)
            ic->ic_bss->ni_rsncaps |= IEEE80211_RSNCAP_MFPR;
    }
    return 0;
}

static inline ItlSapKey
ItlSapCcmpKey(const ieee80211_node *ni, const ieee80211_key *key)
{
    ItlSapKey converted = {};
    converted.cipher = APPLE80211_CIPHER_AES_CCM;
    converted.flags = (key->k_flags & IEEE80211_KEY_GROUP) ?
        APPLE80211_KEY_FLAG_MULTICAST : APPLE80211_KEY_FLAG_UNICAST;
    converted.flags |= APPLE80211_KEY_FLAG_RX;
    if (key->k_flags & IEEE80211_KEY_TX)
        converted.flags |= APPLE80211_KEY_FLAG_TX;
    converted.index = key->k_id;
    converted.length = key->k_len;
    converted.txSequence = key->k_tsc;
    converted.rxSequence = key->k_rsc[0];
    memcpy(converted.key, key->k_key, key->k_len);
    if (ni)
        memcpy(converted.address, ni->ni_macaddr, IEEE80211_ADDR_LEN);
    converted.valid = true;
    return converted;
}
