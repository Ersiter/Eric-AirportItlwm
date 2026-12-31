//
//  AirportItlwmSkywalkInterface.cpp
//  AirportItlwm-Sonoma
//
//  Created by qcwap on 2023/6/27.
//  Copyright © 2023 钟先耀. All rights reserved.
//
#include "AirportItlwmV2.hpp"
#ifdef ITL_AWDL_TARGET
#include "AirportItlwmAWDLInterface.hpp"
#endif
#include <HAL/ItlWFDScan.hpp>
#include <HAL/ItlAWDLBootArg.hpp>
#include "AirportItlwmSkywalkInterface.hpp"
#include "HAL/ItlCountryLocalePolicy.hpp"

static_assert(static_cast<uint32_t>(ItlCountryLocale::Unknown) == APPLE80211_LOCALE_UNKNOWN, "Unknown locale mismatch");
static_assert(static_cast<uint32_t>(ItlCountryLocale::FCC) == APPLE80211_LOCALE_FCC, "FCC locale mismatch");
static_assert(static_cast<uint32_t>(ItlCountryLocale::ETSI) == APPLE80211_LOCALE_ETSI, "ETSI locale mismatch");
static_assert(static_cast<uint32_t>(ItlCountryLocale::Japan) == APPLE80211_LOCALE_JAPAN, "Japan locale mismatch");
static_assert(static_cast<uint32_t>(ItlCountryLocale::Korea) == APPLE80211_LOCALE_KOREA, "Korea locale mismatch");
static_assert(static_cast<uint32_t>(ItlCountryLocale::APAC) == APPLE80211_LOCALE_APAC, "APAC locale mismatch");
static_assert(static_cast<uint32_t>(ItlCountryLocale::ROW) == APPLE80211_LOCALE_ROW, "ROW locale mismatch");
static_assert(static_cast<uint32_t>(ItlCountryLocale::Indonesia) == APPLE80211_LOCALE_INDONESIA, "Indonesia locale mismatch");
#include "AirportMonitor.hpp"
#include "WCL/WCL.hpp"
#include <sys/CTimeout.hpp>
#include <libkern/c++/OSMetaClass.h>
#include <crypto/sha1.h>
#include <net80211/ieee80211_node.h>
#include <net80211/ieee80211_ioctl.h>
#include <net80211/ieee80211_priv.h>

extern IOCommandGate *_fCommandGate;

#define super IO80211InfraProtocol
OSDefineMetaClassAndStructors(AirportItlwmSkywalkInterface, IO80211InfraProtocol);
#ifdef AIRPORT_WCL
OSDefineMetaClassAndStructors(AirportItlwmLowLatencyInterface, AirportItlwmSkywalkInterface);
#endif

const char* hexdump(uint8_t *buf, size_t len) {
    ssize_t str_len = len * 3 + 1;
    char *str = (char*)IOMalloc(str_len);
    if (!str)
        return nullptr;
    for (size_t i = 0; i < len; i++)
    snprintf(str + 3 * i, (len - i) * 3, "%02x ", buf[i]);
    str[MAX(str_len - 2, 0)] = 0;
    return str;
}

static int ieeeChanFlag2appleScanFlagVentura(int flags)
{
    int ret = 0;
    if (flags & IEEE80211_CHAN_2GHZ)
        ret |= APPLE80211_C_FLAG_2GHZ;
    if (flags & IEEE80211_CHAN_5GHZ)
        ret |= APPLE80211_C_FLAG_5GHZ;
    if (flags & IEEE80211_CHAN_6GHZ)
        ret |= APPLE80211_C_FLAG_6GHZ;
    ret |= (APPLE80211_C_FLAG_ACTIVE | APPLE80211_C_FLAG_20MHZ);
    return ret;
}

static int ieeeChanFlag2apple(int flags, int bw)
{
    int ret = 0;
    if (flags & IEEE80211_CHAN_2GHZ)
        ret |= APPLE80211_C_FLAG_2GHZ;
    if (flags & IEEE80211_CHAN_5GHZ)
        ret |= APPLE80211_C_FLAG_5GHZ;
    if (flags & IEEE80211_CHAN_6GHZ)
        ret |= APPLE80211_C_FLAG_6GHZ;
    if (!(flags & IEEE80211_CHAN_PASSIVE))
        ret |= APPLE80211_C_FLAG_ACTIVE;
    if (flags & IEEE80211_CHAN_DFS)
        ret |= APPLE80211_C_FLAG_DFS;
    if (bw == -1) {
        if (flags & IEEE80211_CHAN_VHT) {
            if ((flags & IEEE80211_CHAN_VHT160) || (flags & IEEE80211_CHAN_VHT80_80))
                ret |= APPLE80211_C_FLAG_160MHZ;
            if (flags & IEEE80211_CHAN_VHT80)
                ret |= APPLE80211_C_FLAG_80MHZ;
        } else if ((flags & IEEE80211_CHAN_HT40) && (flags & IEEE80211_CHAN_HT)) {
            ret |= APPLE80211_C_FLAG_40MHZ;
            if (flags & IEEE80211_CHAN_HT40U)
                ret |= APPLE80211_C_FLAG_EXT_ABV;
        } else if (flags & IEEE80211_CHAN_HT20)
            ret |= APPLE80211_C_FLAG_20MHZ;
        else if ((flags & IEEE80211_CHAN_CCK) || (flags & IEEE80211_CHAN_OFDM))
            ret |= APPLE80211_C_FLAG_10MHZ;
    } else {
        switch (bw) {
            case IEEE80211_CHAN_WIDTH_320:
                ret |= APPLE80211_C_FLAG_320MHZ;
                break;
            case IEEE80211_CHAN_WIDTH_80P80:
            case IEEE80211_CHAN_WIDTH_160:
                ret |= APPLE80211_C_FLAG_160MHZ;
                break;
            case IEEE80211_CHAN_WIDTH_80:
                ret |= APPLE80211_C_FLAG_80MHZ;
                break;
            case IEEE80211_CHAN_WIDTH_40:
                ret |= APPLE80211_C_FLAG_40MHZ;
                if (flags & IEEE80211_CHAN_HT40U)
                    ret |= APPLE80211_C_FLAG_EXT_ABV;
                break;
            case IEEE80211_CHAN_WIDTH_20:
                ret |= APPLE80211_C_FLAG_20MHZ;
                break;
            default:
                if (flags & IEEE80211_CHAN_HT20)
                    ret |= APPLE80211_C_FLAG_20MHZ;
                else if ((flags & IEEE80211_CHAN_CCK) || (flags & IEEE80211_CHAN_OFDM))
                    ret |= APPLE80211_C_FLAG_10MHZ;
                break;
        }
    }
    return ret;
}

IOReturn AirportItlwmSkywalkInterface::associateSSID(uint8_t *ssid, uint32_t ssid_len, const struct ether_addr &bssid, uint32_t authtype_lower, uint32_t authtype_upper, uint8_t *key, uint32_t key_len, int key_index)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    
    ieee80211_disable_rsn(ic);
    ieee80211_disable_wep(ic);
    
    struct ieee80211_wpaparams     wpa;
    struct ieee80211_nwkey         nwkey;
    bzero(&wpa, sizeof(wpa));
    bzero(&nwkey, sizeof(nwkey));
    
    memset(ic->ic_des_essid, 0, IEEE80211_NWID_LEN);
    memcpy(ic->ic_des_essid, ssid, ssid_len);
    ic->ic_des_esslen = ssid_len;
    
    bool is_zero = true;
    for (int i = 0; i < IEEE80211_ADDR_LEN; i++)
    is_zero &= bssid.octet[i] == 0;
    
    if (!is_zero) {
        IEEE80211_ADDR_COPY(ic->ic_des_bssid, bssid.octet);
        ic->ic_flags |= IEEE80211_F_DESBSSID;
    }
    else {
        memset(ic->ic_des_bssid, 0, IEEE80211_ADDR_LEN);
        ic->ic_flags &= ~IEEE80211_F_DESBSSID;
    }

#ifndef AIRPORT_WCL
    // AUTHTYPE_WPA3_SAE AUTHTYPE_WPA3_FT_SAE
    // we don't really support WPA3, but we have announced we support WPA3 in card capability function. so we fake it as WPA2 to support some WPA2/WPA3 mix wifi connection.
    if (authtype_upper == APPLE80211_AUTHTYPE_WPA3_SAE || authtype_upper == APPLE80211_AUTHTYPE_WPA3_FT_SAE) {
        wpa.i_protos |= IEEE80211_WPA_PROTO_WPA2;
        authtype_upper |= APPLE80211_AUTHTYPE_WPA2_PSK;// hack
    }
    // AUTHTYPE_WPA3_ENTERPRISE AUTHTYPE_WPA3_FT_ENTERPRISE
    if (authtype_upper == APPLE80211_AUTHTYPE_WPA3_ENTERPRISE || authtype_upper == APPLE80211_AUTHTYPE_WPA3_FT_ENTERPRISE) {
        wpa.i_protos |= IEEE80211_WPA_PROTO_WPA2;
        authtype_upper |= APPLE80211_AUTHTYPE_WPA2;// hack
    }
    
#endif
    if (authtype_upper & (APPLE80211_AUTHTYPE_WPA | APPLE80211_AUTHTYPE_WPA_PSK | APPLE80211_AUTHTYPE_WPA2 | APPLE80211_AUTHTYPE_WPA2_PSK | APPLE80211_AUTHTYPE_SHA256_PSK | APPLE80211_AUTHTYPE_SHA256_8021X)) {
        XYLog("%s %d\n", __FUNCTION__, __LINE__);
        wpa.i_protos = IEEE80211_WPA_PROTO_WPA1 | IEEE80211_WPA_PROTO_WPA2;
    }
    
    if (authtype_upper & (APPLE80211_AUTHTYPE_WPA_PSK | APPLE80211_AUTHTYPE_WPA2_PSK | APPLE80211_AUTHTYPE_SHA256_PSK)) {
        XYLog("%s %d\n", __FUNCTION__, __LINE__);
        wpa.i_akms |= IEEE80211_WPA_AKM_PSK | IEEE80211_WPA_AKM_SHA256_PSK;
        wpa.i_enabled = 1;
        memcpy(ic->ic_psk, key, sizeof(ic->ic_psk));
        ic->ic_flags |= IEEE80211_F_PSK;
        if (ieee80211_ioctl_setwpaparms(ic, &wpa) != 0)
            return kIOReturnBadArgument;
    }
    if (authtype_upper & (APPLE80211_AUTHTYPE_WPA | APPLE80211_AUTHTYPE_WPA2 | APPLE80211_AUTHTYPE_SHA256_8021X)) {
        XYLog("%s %d\n", __FUNCTION__, __LINE__);
        wpa.i_akms |= IEEE80211_WPA_AKM_8021X | IEEE80211_WPA_AKM_SHA256_8021X;
        wpa.i_enabled = 1;
        if (ieee80211_ioctl_setwpaparms(ic, &wpa) != 0)
            return kIOReturnBadArgument;
    }
    
    if (authtype_lower == APPLE80211_AUTHTYPE_SHARED) {
        XYLog("shared key authentication is not supported!\n");
        return kIOReturnUnsupported;
    }
    
    if (authtype_upper == APPLE80211_AUTHTYPE_NONE && authtype_lower == APPLE80211_AUTHTYPE_OPEN) { // Open or WEP Open System
        if (key_len > 0) {
            XYLog("%s %d\n", __FUNCTION__, __LINE__);
            nwkey.i_wepon = IEEE80211_NWKEY_WEP;
            nwkey.i_defkid = key_index + 1;
            nwkey.i_key[key_index].i_keylen = (int)key_len;
            nwkey.i_key[key_index].i_keydat = key;
            if (ieee80211_ioctl_setnwkeys(ic, &nwkey) != 0)
                return kIOReturnBadArgument;
        }
    }
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::setPTK(const u_int8_t *key, size_t key_len) {
    struct ieee80211com *ic = fHalService->get80211Controller();
    struct ieee80211_node    * ni = ic->ic_bss;
    struct ieee80211_key *k;
    int keylen;
    
    ni->ni_rsn_supp_state = RNSA_SUPP_PTKDONE;
    
    if (ni->ni_rsncipher != IEEE80211_CIPHER_USEGROUP) {
        u_int64_t prsc;
        
        /* check that key length matches that of pairwise cipher */
        keylen = ieee80211_cipher_keylen(ni->ni_rsncipher);
        if (key_len != keylen) {
            XYLog("PTK length mismatch. expected %d, got %zu\n", keylen, key_len);
            return kIOReturnBadArgument;
        }
        prsc = /*(gtk == NULL) ? LE_READ_6(key->rsc) :*/ 0;
        
        /* map PTK to 802.11 key */
        k = &ni->ni_pairwise_key;
        memset(k, 0, sizeof(*k));
        k->k_cipher = ni->ni_rsncipher;
        k->k_rsc[0] = prsc;
        k->k_len = keylen;
        memcpy(k->k_key, key, k->k_len);
        /* install the PTK */
        if ((*ic->ic_set_key)(ic, ni, k) != 0) {
            XYLogE("setting PTK failed\n");
            return kIOReturnError;
        }
        else
            XYLog("setting PTK successfully\n");
        ni->ni_flags &= ~IEEE80211_NODE_RSN_NEW_PTK;
        ni->ni_flags &= ~IEEE80211_NODE_TXRXPROT;
        ni->ni_flags |= IEEE80211_NODE_RXPROT;
    } else if (ni->ni_rsncipher != IEEE80211_CIPHER_USEGROUP)
        XYLog("%s: unexpected pairwise key update received from %s\n",
              ic->ic_if.if_xname, ether_sprintf(ni->ni_macaddr));
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::setGTK(const u_int8_t *gtk, size_t key_len, u_int8_t kid, u_int8_t *rsc) {
    struct ieee80211com *ic = fHalService->get80211Controller();
    struct ieee80211_node    * ni = ic->ic_bss;
    struct ieee80211_key *k;
    int keylen;
    
    if (gtk != NULL) {
        /* check that key length matches that of group cipher */
        keylen = ieee80211_cipher_keylen(ni->ni_rsngroupcipher);
        if (key_len != keylen) {
            XYLog("GTK length mismatch. expected %d, got %zu\n", keylen, key_len);
            return kIOReturnBadArgument;
        }
        /* map GTK to 802.11 key */
        k = &ic->ic_nw_keys[kid];
        if (k->k_cipher == IEEE80211_CIPHER_NONE || k->k_len != keylen || memcmp(k->k_key, gtk, keylen) != 0) {
            memset(k, 0, sizeof(*k));
            k->k_id = kid;    /* 0-3 */
            k->k_cipher = ni->ni_rsngroupcipher;
            k->k_flags = IEEE80211_KEY_GROUP;
            //if (gtk[6] & (1 << 2))
            //  k->k_flags |= IEEE80211_KEY_TX;
            k->k_rsc[0] = LE_READ_6(rsc);
            k->k_len = keylen;
            memcpy(k->k_key, gtk, k->k_len);
            /* install the GTK */
            if ((*ic->ic_set_key)(ic, ni, k) != 0) {
                XYLogE("setting GTK failed\n");
                return kIOReturnError;
            }
            else
                XYLog("setting GTK successfully\n");
        }
    }
    
    if (true) {
        ni->ni_flags |= IEEE80211_NODE_TXRXPROT;
#ifndef IEEE80211_STA_ONLY
        if (ic->ic_opmode != IEEE80211_M_IBSS ||
            ++ni->ni_key_count == 2)
#endif
        {
            XYLogE("marking port %s valid\n",
                  ether_sprintf(ni->ni_macaddr));
            ni->ni_port_valid = 1;
            ieee80211_set_link_state(ic, LINK_STATE_UP);
            ni->ni_assoc_fail = 0;
            if (ic->ic_opmode == IEEE80211_M_STA)
                ic->ic_rsngroupcipher = ni->ni_rsngroupcipher;
        }
    }
    return kIOReturnSuccess;
}

bool AirportItlwmSkywalkInterface::
init(IOService *provider)
{
    return initProvider(provider, true, nullptr);
}

#ifdef AIRPORT_WCL
bool AirportItlwmSkywalkInterface::
initLowLatency(IOService *provider, const ether_addr &parentMac)
{
    return initProvider(provider, false, &parentMac);
}
#endif

bool AirportItlwmSkywalkInterface::
initProvider(IOService *provider, bool setupWCL, const ether_addr *macOverride)
{
#ifdef AIRPORT_WCL
    joinTimer = nullptr;
    wclEapolSource = nullptr;
#endif
    bool ret = IO80211InfraInterface::init();
    if (!ret) {
        XYLogE("%s IO80211InfraInterface init failed\n", __PRETTY_FUNCTION__);
        return false;
    }
    instance = OSDynamicCast(AirportItlwm, provider);
    if (!instance)
        return false;
    fRangingPrimary = !macOverride;
    this->fHalService = instance->fHalService;
    this->scanSource = instance->scanSource;
    if (fRangingPrimary) {
        int flag = 0, val = 0;
        const bool hasFlag = PE_parse_boot_argn("-itlrangingrssi", &flag, sizeof(flag)) != 0;
        const bool hasVal = PE_parse_boot_argn("itlrangingrssi", &val, sizeof(val)) != 0;
        fRangingRssiSim = ItlRangingApple::parseRssiSimConfig(hasFlag, hasVal, val);
        publishRangingMode(fHalService ? fHalService->ftmCapabilities() : ItlFtm::Capabilities{});
    }
#ifdef AIRPORT_WCL
    IOEthernetAddress address;
    if (macOverride)
        memcpy(&address, macOverride, sizeof(address));
    else if (instance->getHardwareAddress(&address) != kIOReturnSuccess)
        return false;
    memcpy(wclPermanentMAC, &address, sizeof(wclPermanentMAC));
    if (!IO80211SkywalkInterface::init(provider, reinterpret_cast<ether_addr *>(&address)))
        return false;
    if (setupWCL && !initWCL())
        return false;
#else
    (void)setupWCL;
    (void)macOverride;
#endif
    return ret;
}

//ifnet_t AirportItlwmSkywalkInterface::
//getBSDInterface()
//{
//    if (instance->bsdInterface)
//        return instance->bsdInterface->getIfnet();
//    return NULL;
//}

IOReturn AirportItlwmSkywalkInterface::
getSSID(struct apple80211_ssid_data *sd)
{
    struct ieee80211com * ic = fHalService->get80211Controller();
    if (ic->ic_state == IEEE80211_S_RUN) {
        memset(sd, 0, sizeof(*sd));
        sd->version = APPLE80211_VERSION;
#ifdef AIRPORT_WCL
        sd->ssid_len = MIN(ic->ic_bss->ni_esslen, sizeof(sd->ssid_bytes));
        memcpy(sd->ssid_bytes, ic->ic_bss->ni_essid, sd->ssid_len);
#else
        sd->ssid_len = MIN(ic->ic_des_esslen, APPLE80211_MAX_SSID_LEN);
        memcpy(sd->ssid_bytes, ic->ic_des_essid, sd->ssid_len);
#endif
        return kIOReturnSuccess;
    }
    return 6;
}

IOReturn AirportItlwmSkywalkInterface::
getAUTH_TYPE(struct apple80211_authtype_data *ad)
{
    ad->version = APPLE80211_VERSION;
    ad->authtype_lower = current_authtype_lower;
    ad->authtype_upper = current_authtype_upper;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
setAUTH_TYPE(struct apple80211_authtype_data *ad)
{
    current_authtype_lower = ad->authtype_lower;
    current_authtype_upper = ad->authtype_upper;
    return kIOReturnSuccess;
}

void AirportItlwmSkywalkInterface::updateWowRekey(apple80211_key *key)
{
    if (fHalService && (key->wowl_kck_len || key->wowl_kek_len)) {
        ItlWowRekeyMaterial material = {};
        material.kckLength = (uint8_t)MIN(key->wowl_kck_len,
            MIN(sizeof(material.kck), sizeof(key->wowl_kck_key)));
        material.kekLength = (uint8_t)MIN(key->wowl_kek_len,
            MIN(sizeof(material.kek), sizeof(key->wowl_kek_key)));
        memcpy(material.kck, key->wowl_kck_key, material.kckLength);
        memcpy(material.kek, key->wowl_kek_key, material.kekLength);
        material.akm = (current_authtype_upper &
            APPLE80211_AUTHTYPE_WPA2_PSK) ? 0x000fac02 : 0x000fac01;
        material.gtkCipher = key->key_cipher_type ==
            APPLE80211_CIPHER_AES_CCM ? 0x000fac04 : 0x000fac02;
        material.valid = material.kckLength && material.kekLength;
        if (fHalService->setWowRekeyMaterial(material) ==
            kIOReturnSuccess)
            fWowConfig.rekey = material;
    }
}

IOReturn AirportItlwmSkywalkInterface::
setCIPHER_KEY(struct apple80211_key *key)
{
    if (!key)
        return kIOReturnBadArgument;
#ifdef AIRPORT_WCL
    return runWCLCommand(8, key);
#else
    updateWowRekey(key);

    XYLog("%s\n", __FUNCTION__);
    if (key->key_len > sizeof(key->key) + sizeof(key->pad) ||
        key->key_rsc_len > sizeof(key->key_rsc))
        return kIOReturnBadArgument;
    const char* keydump = hexdump(key->key, key->key_len);
    const char* rscdump = hexdump(key->key_rsc, key->key_rsc_len);
    const char* eadump = hexdump(key->key_ea.octet, APPLE80211_ADDR_LEN);
    static_assert(__offsetof(struct apple80211_key, key_ea) == 92, "struct corrupted");
    static_assert(__offsetof(struct apple80211_key, key_rsc_len) == 80, "struct corrupted");
    static_assert(__offsetof(struct apple80211_key, wowl_kck_len) == 100, "struct corrupted");
    static_assert(__offsetof(struct apple80211_key, wowl_kek_len) == 120, "struct corrupted");
    static_assert(__offsetof(struct apple80211_key, wowl_kck_key) == 104, "struct corrupted");
    static_assert(sizeof(key->key) + sizeof(key->pad) >=
        IEEE80211_PMK_MAX_LEN, "Suite-B PMK exceeds apple80211_key storage");
    if (keydump && rscdump && eadump)
        XYLog("Set key request: len=%d cipher_type=%d flags=%d index=%d key=%s rsc_len=%d rsc=%s ea=%s\n",
              key->key_len, key->key_cipher_type, key->key_flags, key->key_index, keydump, key->key_rsc_len, rscdump, eadump);
    else
        XYLogE("Set key request, but failed to allocate memory for hexdump\n");
    
    if (keydump)
        IOFree((void*)keydump, 3 * key->key_len + 1);
    if (rscdump)
        IOFree((void*)rscdump, 3 * key->key_rsc_len + 1);
    if (eadump)
        IOFree((void*)eadump, 3 * APPLE80211_ADDR_LEN + 1);
    
    switch (key->key_cipher_type) {
        case APPLE80211_CIPHER_NONE:
            // clear existing key
//            XYLog("Setting NONE key is not supported\n");
            break;
        case APPLE80211_CIPHER_WEP_40:
        case APPLE80211_CIPHER_WEP_104:
            XYLog("Setting WEP key %d is not supported\n", key->key_index);
            return kIOReturnUnsupported;
        case APPLE80211_CIPHER_TKIP:
        case APPLE80211_CIPHER_AES_OCB:
        case APPLE80211_CIPHER_AES_CCM:
            switch (key->key_flags) {
                case 4: // PTK
                    return setPTK(key->key, key->key_len);
                case 0: // GTK
                    return setGTK(key->key, key->key_len, key->key_index, key->key_rsc);
                default:
                    XYLogE("%s: unsupported key_flags=0x%x\n", __FUNCTION__, key->key_flags);
                    return kIOReturnBadArgument;
            }
        case APPLE80211_CIPHER_PMK:
        case APPLE80211_CIPHER_MSK:
        case APPLE80211_CIPHER_PMKSA:
            XYLog("Setting enterprise PMK/MSK\n");
        {
            auto ic = fHalService->get80211Controller();
            auto ni = ic->ic_bss;
            if (ni == nullptr || !ieee80211_is_8021x_akm(
                    (enum ieee80211_akm)ni->ni_rsnakms)) {
                XYLogE("Enterprise PMK does not match the negotiated AKM\n");
                return kIOReturnBadArgument;
            }
            enum ieee80211_akm akm = (enum ieee80211_akm)ni->ni_rsnakms;
            size_t pmkLength;
            const uint8_t *pmkKey = AirportWCL::enterprisePmk(
                key->key_cipher_type, key->key, key->key_len,
                ieee80211_akm_pmk_len(akm), pmkLength);
            if (!pmkKey) {
                XYLogE("Enterprise key does not match AKM %u: cipher=%u length=%u\n",
                    (unsigned)akm, key->key_cipher_type, key->key_len);
                return kIOReturnBadArgument;
            }
            uint8_t any = 0;
            for (auto byte : key->key_ea.octet)
                any |= byte;
            if (any && !IEEE80211_ADDR_EQ(key->key_ea.octet, ni->ni_bssid)) {
                XYLogE("Enterprise PMK is for a different BSSID\n");
                return kIOReturnBadArgument;
            }
            if (ieee80211_pmksa_add(ic,
                    (enum ieee80211_akm)ni->ni_rsnakms, ni->ni_macaddr,
                    pmkKey, pmkLength, 0) == nullptr)
                return kIOReturnNoMemory;
            break;
        }
    }
    //fInterface->postMessage(APPLE80211_M_CIPHER_KEY_CHANGED);
    return kIOReturnSuccess;
#endif
}

IOReturn AirportItlwmSkywalkInterface::
getPHY_MODE(struct apple80211_phymode_data *pd)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    struct ieee80211_node *ni = ieee80211_mld_active_node(ic);
    
    pd->version = APPLE80211_VERSION;
    pd->phy_mode = APPLE80211_MODE_11A
    | APPLE80211_MODE_11B
    | APPLE80211_MODE_11G
    | APPLE80211_MODE_11N;
    
    if (ic->ic_flags & IEEE80211_F_VHTON)
        pd->phy_mode |= APPLE80211_MODE_11AC;
    
    if (ic->ic_flags & IEEE80211_F_HEON)
        pd->phy_mode |= APPLE80211_MODE_11AX;
    if (ic->ic_eht_cap_valid)
        pd->phy_mode |= APPLE80211_MODE_11BE;

    if (ic->ic_state == IEEE80211_S_RUN && ni &&
        (ni->ni_flags & IEEE80211_NODE_EHT)) {
        pd->active_phy_mode = APPLE80211_MODE_11BE;
        return kIOReturnSuccess;
    }
    
    switch (fHalService->get80211Controller()->ic_curmode) {
        case IEEE80211_MODE_AUTO:
            pd->active_phy_mode = APPLE80211_MODE_AUTO;
            break;
        case IEEE80211_MODE_11A:
            pd->active_phy_mode = APPLE80211_MODE_11A;
            break;
        case IEEE80211_MODE_11B:
            pd->active_phy_mode = APPLE80211_MODE_11B;
            break;
        case IEEE80211_MODE_11G:
            pd->active_phy_mode = APPLE80211_MODE_11G;
            break;
        case IEEE80211_MODE_11N:
            pd->active_phy_mode = APPLE80211_MODE_11N;
            break;
        case IEEE80211_MODE_11AC:
            pd->active_phy_mode = APPLE80211_MODE_11AC;
            break;
        case IEEE80211_MODE_11AX:
            pd->active_phy_mode = ic->ic_state == IEEE80211_S_RUN && ni &&
                (ni->ni_flags & IEEE80211_NODE_HE) ? APPLE80211_MODE_11AX : APPLE80211_MODE_AUTO;
            break;
            
        default:
            pd->active_phy_mode = APPLE80211_MODE_AUTO;
            break;
    }
    
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getCHANNEL(struct apple80211_channel_data *cd)
{
    struct ieee80211com * ic = fHalService->get80211Controller();
    /* Same rule as the scan list: no channel means no channel to report. */
    const struct ieee80211_node *ni = ieee80211_mld_active_node(ic);
    const struct ieee80211_channel *chan = ni != NULL ? ni->ni_chan : NULL;
    if (ic->ic_state == IEEE80211_S_RUN && chan != NULL &&
        chan != IEEE80211_CHAN_ANYC) {
        memset(cd, 0, sizeof(apple80211_channel_data));
        cd->version = APPLE80211_VERSION;
        cd->channel.version = APPLE80211_VERSION;
        cd->channel.channel = ieee80211_chan2number(ic, chan);
        cd->channel.flags = ieeeChanFlag2apple(chan->ic_flags, ni->ni_chw);
        if (ic->ic_opmode == IEEE80211_M_MONITOR && ni->ni_chw == IEEE80211_CHAN_WIDTH_40 &&
            (ni->ni_htop0 & IEEE80211_HTOP0_SCO_MASK) == IEEE80211_HTOP0_SCO_SCB)
            cd->channel.flags &= ~APPLE80211_C_FLAG_EXT_ABV;
        return kIOReturnSuccess;
    }
    return 6;
}

IOReturn AirportItlwmSkywalkInterface::
setCHANNEL(struct apple80211_channel_data *data)
{
    return airportTuneMonitor(fHalService, data);
}

IOReturn AirportItlwmSkywalkInterface::
getSTATE(struct apple80211_state_data *sd)
{
    memset(sd, 0, sizeof(*sd));
    sd->version = APPLE80211_VERSION;
    sd->state = fHalService->get80211Controller()->ic_state;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getMCS_INDEX_SET(struct apple80211_mcs_index_set_data *ad)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    struct ieee80211_node *ni = ieee80211_mld_active_node(ic);
    if (ic->ic_state == IEEE80211_S_RUN) {
        memset(ad, 0, sizeof(*ad));
        ad->version = APPLE80211_VERSION;
        size_t size = min(ARRAY_SIZE(ni->ni_rxmcs), ARRAY_SIZE(ad->mcs_set_map));
        for (int i = 0; i < size; i++)
            ad->mcs_set_map[i] = ni->ni_rxmcs[i];
        return kIOReturnSuccess;
    }
    return 6;
}

IOReturn AirportItlwmSkywalkInterface::
getVHT_MCS_INDEX_SET(struct apple80211_vht_mcs_index_set_data *data)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    struct ieee80211_node *ni = ieee80211_mld_active_node(ic);
    if (ni == NULL || ic->ic_curmode != IEEE80211_MODE_11AC) {
        return kIOReturnError;
    }
    memset(data, 0, sizeof(struct apple80211_vht_mcs_index_set_data));
    data->version = APPLE80211_VERSION;
    data->mcs_map = ni->ni_vht_mcsinfo.tx_mcs_map;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getMCS_VHT(struct apple80211_mcs_vht_data *data)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    struct ieee80211_node *ni = ieee80211_mld_active_node(ic);
    if (ni == NULL || ic->ic_curmode < IEEE80211_MODE_11AC) {
        return kIOReturnError;
    }
    if (ni->ni_he_txrate_kbps && !ni->ni_he_tx_nss)
        return kIOReturnNotReady;
    memset(data, 0, sizeof(struct apple80211_mcs_vht_data));
    data->version = APPLE80211_VERSION;
    data->guard_interval = (ieee80211_node_supports_vht_sgi80(ni) || ieee80211_node_supports_vht_sgi160(ni)) ? APPLE80211_GI_SHORT : APPLE80211_GI_LONG;
    data->index = ni->ni_txmcs;
    data->nss = fHalService->getDriverInfo()->getTxNSS();
    switch (ni->ni_chw) {
        case IEEE80211_CHAN_WIDTH_320:
            data->bw = 320;
            break;
        case IEEE80211_CHAN_WIDTH_40:
            data->bw = 40;
            break;
        case IEEE80211_CHAN_WIDTH_80:
            data->bw = 80;
            break;
        case IEEE80211_CHAN_WIDTH_80P80:
        case IEEE80211_CHAN_WIDTH_160:
            data->bw = 160;
            break;
            
        default:
            data->bw = 20;
            break;
    }
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getRATE_SET(struct apple80211_rate_set_data *ad)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    if (ic->ic_state == IEEE80211_S_RUN) {
        memset(ad, 0, sizeof(*ad));
        ad->version = APPLE80211_VERSION;
        ad->num_rates = ic->ic_bss->ni_rates.rs_nrates;
        size_t size = min(ic->ic_bss->ni_rates.rs_nrates, ARRAY_SIZE(ad->rates));
        for (int i=0; i < size; i++) {
#ifdef AIRPORT_WCL
            struct apple80211_rate &apple_rate = ad->rates[i];
#else
            struct apple80211_rate apple_rate = ad->rates[i];
#endif
            apple_rate.version = APPLE80211_VERSION;
            apple_rate.rate = ic->ic_bss->ni_rates.rs_rates[i];
            apple_rate.flags = 0;
        }
        return kIOReturnSuccess;
    }
    return 6;
}

IOReturn AirportItlwmSkywalkInterface::
getOP_MODE(struct apple80211_opmode_data *od)
{
    od->version = APPLE80211_VERSION;
    od->op_mode = fHalService->get80211Controller()->ic_opmode == IEEE80211_M_MONITOR ?
        APPLE80211_M_MONITOR : APPLE80211_M_STA;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getTXPOWER(struct apple80211_txpower_data *txd)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    if (ic->ic_state == IEEE80211_S_RUN) {
        memset(txd, 0, sizeof(*txd));
        txd->version = APPLE80211_VERSION;
        txd->txpower = ic->ic_txpower;
        txd->txpower_unit = APPLE80211_UNIT_PERCENT;
        return kIOReturnSuccess;
    }
    return 6;
}

IOReturn AirportItlwmSkywalkInterface::
getRATE(struct apple80211_rate_data *rd)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    struct ieee80211_node *ni = ieee80211_mld_active_node(ic);
    if (ni == NULL)
        return 6;
    int nss;
    int sgi;
    int index = 0;
    if (ic->ic_state == IEEE80211_S_RUN) {
        memset(rd, 0, sizeof(*rd));
        rd->version = APPLE80211_VERSION;
        rd->num_radios = 1;
        sgi = ieee80211_node_supports_sgi(ni);
        if (ni->ni_he_txrate_kbps || (ni->ni_flags & IEEE80211_NODE_HE)) {
            rd->rate[0] = ni->ni_he_txrate_kbps / 1000;
        } else if (ic->ic_curmode == IEEE80211_MODE_11AC) {
            if (sgi)
                index += 1;
            nss = fHalService->getDriverInfo()->getTxNSS();
            switch (ni->ni_chw) {
                case IEEE80211_CHAN_WIDTH_40:
                    index += 4;
                    break;
                case IEEE80211_CHAN_WIDTH_80:
                    index += 8;
                    break;
                case IEEE80211_CHAN_WIDTH_80P80:
                case IEEE80211_CHAN_WIDTH_160:
                    index += 12;
                    break;

                default:
                    break;
            }
            index += 2 * (nss - 1);
            const struct ieee80211_vht_rateset *rs = &ieee80211_std_ratesets_11ac[index];
            rd->rate[0] = rs->rates[ni->ni_txmcs % rs->nrates] / 2;
        } else if (ic->ic_curmode == IEEE80211_MODE_11N) {
            int is_40mhz = ni->ni_chw == IEEE80211_CHAN_WIDTH_40;
            if (sgi)
                index += 1;
            if (is_40mhz)
                index += (IEEE80211_HT_RATESET_MIMO4_SGI + 1);
            index += (ni->ni_txmcs / 16);
            nss = ni->ni_txmcs / 8 + 1;
            index += 2 * (nss - 1);
            rd->rate[0] = ieee80211_std_ratesets_11n[index].rates[ni->ni_txmcs % 8] / 2;
        } else
            rd->rate[0] = (ni->ni_rates.rs_rates[ni->ni_txrate] & IEEE80211_RATE_VAL) / 2;
        return kIOReturnSuccess;
    }
    return 6;
}

IOReturn AirportItlwmSkywalkInterface::
getBSSID(struct apple80211_bssid_data *bd)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    if (ic->ic_state == IEEE80211_S_RUN) {
        memset(bd, 0, sizeof(*bd));
        bd->version = APPLE80211_VERSION;
        memcpy(bd->bssid.octet, ic->ic_bss->ni_bssid, APPLE80211_ADDR_LEN);
        return kIOReturnSuccess;
    }
    return 6;
}

IOReturn AirportItlwmSkywalkInterface::
getRSSI(struct apple80211_rssi_data *rd)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    if (ic->ic_state == IEEE80211_S_RUN) {
        memset(rd, 0, sizeof(*rd));
        rd->num_radios = 1;
        rd->rssi_unit = APPLE80211_UNIT_DBM;
        rd->rssi[0] = rd->aggregate_rssi
        = rd->rssi_ext[0]
        = rd->aggregate_rssi_ext
        = -(0 - IWM_MIN_DBM - ieee80211_mld_active_node(ic)->ni_rssi);
        return kIOReturnSuccess;
    }
    return 6;
}

IOReturn AirportItlwmSkywalkInterface::
getRSN_IE(struct apple80211_rsn_ie_data *data)
{
#ifdef AIRPORT_WCL
    return runWCLCommand(10, data);
#elif defined(USE_APPLE_SUPPLICANT)
    struct ieee80211com *ic = fHalService->get80211Controller();
    if (ic->ic_bss == NULL || ic->ic_bss->ni_rsnie == NULL) {
        return kIOReturnError;
    }
    data->version = APPLE80211_VERSION;
    if (ic->ic_rsn_ie_override[1] > 0) {
        data->len = 2 + ic->ic_rsn_ie_override[1];
        memcpy(data->ie, ic->ic_rsn_ie_override, data->len);
    }
    else {
        data->len = 2 + ic->ic_bss->ni_rsnie[1];
        memcpy(data->ie, ic->ic_bss->ni_rsnie, data->len);
    }
    return kIOReturnSuccess;
#else
    return kIOReturnUnsupported;
#endif
}

IOReturn AirportItlwmSkywalkInterface::
setRSN_IE(struct apple80211_rsn_ie_data *data)
{
#ifdef AIRPORT_WCL
    return runWCLCommand(9, data);
#elif defined(USE_APPLE_SUPPLICANT)
    struct ieee80211com *ic = fHalService->get80211Controller();
    if (!data)
        return kIOReturnError;
    static_assert(sizeof(ic->ic_rsn_ie_override) == APPLE80211_MAX_RSN_IE_LEN, "Max RSN IE length mismatch");
    memcpy(ic->ic_rsn_ie_override, data->ie, APPLE80211_MAX_RSN_IE_LEN);
    if (ic->ic_state == IEEE80211_S_RUN && ic->ic_bss != nullptr) {
        int saveErr = ieee80211_save_ie(data->ie, &ic->ic_bss->ni_rsnie);
        if (saveErr != 0)
            return kIOReturnNoMemory;
    }
    return kIOReturnSuccess;
#else
    return kIOReturnUnsupported;
#endif
}

IOReturn AirportItlwmSkywalkInterface::
getAP_IE_LIST(struct apple80211_ap_ie_data *data)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    if (!data)
        return kIOReturnError;
    if (ic->ic_bss == NULL || ic->ic_bss->ni_rsnie_tlv == NULL || ic->ic_bss->ni_rsnie_tlv_len == 0 || ic->ic_bss->ni_rsnie_tlv_len > data->len || ic->ic_bss->ni_rsnie_tlv_len > 1024)
        return kIOReturnError;
    data->version = APPLE80211_VERSION;
    data->len = ic->ic_bss->ni_rsnie_tlv_len;
    memcpy(data->ie_data, ic->ic_bss->ni_rsnie_tlv, data->len);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getNOISE(struct apple80211_noise_data *nd)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    if (ic->ic_state == IEEE80211_S_RUN) {
        memset(nd, 0, sizeof(*nd));
        nd->version = APPLE80211_VERSION;
        nd->num_radios = 1;
        const int16_t noise = fHalService->getDriverInfo()->getBSSNoise();
        if (!noise)
            return kIOReturnNotReady;
        nd->noise[0] = nd->aggregate_noise = noise;
        nd->noise_unit = APPLE80211_UNIT_DBM;
        return kIOReturnSuccess;
    }
    return 6;
}

IOReturn AirportItlwmSkywalkInterface::
getPOWERSAVE(struct apple80211_powersave_data *pd)
{
#ifdef ITL_MACOS27
    if (!pd)
        return kIOReturnBadArgument;
    return runWCLCommand(17, pd);
#else
    pd->version = APPLE80211_VERSION;
    pd->powersave_level = APPLE80211_POWERSAVE_MODE_DISABLED;
    return kIOReturnSuccess;
#endif
}

#ifdef ITL_MACOS27
IOReturn AirportItlwmSkywalkInterface::
setPOWERSAVE(apple80211_powersave_data *pd)
{
    if (!pd)
        return kIOReturnBadArgument;
    if (pd->powersave_level != APPLE80211_POWERSAVE_MODE_DISABLED &&
        pd->powersave_level != APPLE80211_POWERSAVE_MODE_80211)
        return kIOReturnUnsupported;
    return runWCLCommand(18, pd);
}
#endif

IOReturn AirportItlwmSkywalkInterface::
getNSS(struct apple80211_nss_data *data)
{
    memset(data, 0, sizeof(*data));
    data->version = APPLE80211_VERSION;
    data->nss = fHalService->getDriverInfo()->getTxNSS();
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
setASSOCIATE(struct apple80211_assoc_data *ad)
{
    XYLog("%s [%s] mode=%d ad_auth_lower=%d ad_auth_upper=%d rsn_ie_len=%d%s%s%s%s%s%s%s\n", __FUNCTION__, ad->ad_ssid, ad->ad_mode, ad->ad_auth_lower, ad->ad_auth_upper, ad->ad_rsn_ie_len,
          (ad->ad_flags & 2) ? ", Instant Hotspot" : "",
          (ad->ad_flags & 4) ? ", Auto Instant Hotspot" : "",
          (ad->ad_rsn_ie[APPLE80211_MAX_RSN_IE_LEN] & 1) ? ", don't disassociate" : "",
          (ad->ad_rsn_ie[APPLE80211_MAX_RSN_IE_LEN] & 2) ? ", don't blacklist" : "",
          (ad->ad_rsn_ie[APPLE80211_MAX_RSN_IE_LEN] & 4) ? ", closed Network" : "",
          (ad->ad_rsn_ie[APPLE80211_MAX_RSN_IE_LEN] & 8) ? ", 802.1X" : "",
          (ad->ad_rsn_ie[APPLE80211_MAX_RSN_IE_LEN] & 0x20) ? ", force BSSID" : "");
    
    struct apple80211_rsn_ie_data rsn_ie_data;
    struct apple80211_authtype_data auth_type_data;
    struct ieee80211com *ic = fHalService->get80211Controller();

    if (!ad)
        return kIOReturnError;
    
    if (ic->ic_state < IEEE80211_S_SCAN)
        return kIOReturnNotReady;
    
    if (ic->ic_state == IEEE80211_S_ASSOC || ic->ic_state == IEEE80211_S_AUTH)
        return kIOReturnBusy;

    if (ad->ad_mode != APPLE80211_AP_MODE_IBSS) {
        disassocIsVoluntary = false;
        auth_type_data.version = APPLE80211_VERSION;
        auth_type_data.authtype_upper = ad->ad_auth_upper;
        auth_type_data.authtype_lower = ad->ad_auth_lower;
        IOReturn authRet = setAUTH_TYPE(&auth_type_data);
        if (authRet != kIOReturnSuccess)
            return authRet;
        rsn_ie_data.version = APPLE80211_VERSION;
        rsn_ie_data.len = ad->ad_rsn_ie[1] + 2;
        memcpy(rsn_ie_data.ie, ad->ad_rsn_ie, rsn_ie_data.len);
        IOReturn rsnRet = setRSN_IE(&rsn_ie_data);
        if (rsnRet != kIOReturnSuccess)
            return rsnRet;

        return associateSSID(ad->ad_ssid, ad->ad_ssid_len, ad->ad_bssid, ad->ad_auth_lower, ad->ad_auth_upper, ad->ad_key.key, ad->ad_key.key_len, ad->ad_key.key_index);
    }
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
setDISASSOCIATE(struct apple80211_disassoc_data *ad)
{
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = fHalService->get80211Controller();

    if (ic->ic_state < IEEE80211_S_SCAN)
        return kIOReturnSuccess;
    
    if (ic->ic_state > IEEE80211_S_AUTH && ic->ic_bss != NULL)
        IEEE80211_SEND_MGMT(ic, ic->ic_bss, IEEE80211_FC0_SUBTYPE_DEAUTH, IEEE80211_REASON_AUTH_LEAVE);
    
    disassocIsVoluntary = true;

    ieee80211_del_ess(ic, nullptr, 0, 1);
    ieee80211_deselect_ess(ic);
#ifdef USE_APPLE_SUPPLICANT
    ic->ic_rsn_ie_override[1] = 0;
#endif
    ic->ic_assoc_status = APPLE80211_STATUS_UNAVAILABLE;
    ic->ic_deauth_reason = APPLE80211_REASON_ASSOC_LEAVING;
    ieee80211_new_state(ic, IEEE80211_S_SCAN, -1);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getSUPPORTED_CHANNELS(struct apple80211_sup_channel_data *ad)
{
    if (!ad)
        return kIOReturnError;
    ad->version = APPLE80211_VERSION;
    ad->num_channels = 0;
    struct ieee80211com *ic = fHalService->get80211Controller();
    for (int i = 0; i < IEEE80211_CHAN_MAX && ad->num_channels < nitems(ad->supported_channels); i++) {
        auto *channel = &ic->ic_channels[i];
        if (!channel->ic_freq)
            continue;
        auto &entry = ad->supported_channels[ad->num_channels++];
        entry.version = APPLE80211_VERSION;
        entry.channel = ieee80211_chan2number(ic, channel);
        entry.flags = ieeeChanFlag2appleScanFlagVentura(channel->ic_flags);
#if defined(AIRPORT_WCL) && __IO80211_TARGET >= __MAC_26_0
        if (channel->ic_flags & IEEE80211_CHAN_PASSIVE)
            entry.flags &= ~APPLE80211_C_FLAG_ACTIVE;
        if (channel->ic_flags & IEEE80211_CHAN_DFS)
            entry.flags |= APPLE80211_C_FLAG_DFS;
        // The AP permission for 20 MHz does not grant active scanning.
        if (i && !IEEE80211_IS_CHAN_6GHZ(channel) && fHalService->supportsSoftAPChannel((uint8_t)i))
            entry.flags |= APPLE80211_C_FLAG_HOST_AP;
#endif
    }
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getLOCALE(struct apple80211_locale_data *ld)
{
    if (!ld)
        return kIOReturnError;
    ld->version = APPLE80211_VERSION;
    apple80211_country_code_data cd{};
    ld->locale = APPLE80211_LOCALE_UNKNOWN;
    if (instance && instance->getCOUNTRY_CODE(static_cast<OSObject *>(this), &cd) == kIOReturnSuccess)
        ld->locale = static_cast<uint32_t>(ItlCountryLocale::appleLocale(reinterpret_cast<const char *>(cd.cc)));
    
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getDEAUTH(struct apple80211_deauth_data *da)
{
    if (!da)
        return kIOReturnError;
    da->version = APPLE80211_VERSION;
    struct ieee80211com *ic = fHalService->get80211Controller();
    da->deauth_reason = ic->ic_deauth_reason;
//    XYLog("%s, %d\n", __FUNCTION__, da->deauth_reason);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getASSOCIATION_STATUS(struct apple80211_assoc_status_data *hv)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    
    if (!hv)
        return kIOReturnError;
    memset(hv, 0, sizeof(*hv));
    hv->version = APPLE80211_VERSION;
    if (ic->ic_state == IEEE80211_S_RUN)
        hv->status = APPLE80211_STATUS_SUCCESS;
    else
        hv->status = APPLE80211_STATUS_UNAVAILABLE;
//    XYLog("%s, %d\n", __FUNCTION__, hv->status);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
setSCANCACHE_CLEAR(void *req)
{
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = fHalService->get80211Controller();
    //if doing background or active scan, don't free nodes.
    if ((ic->ic_flags & IEEE80211_F_BGSCAN) || (ic->ic_flags & IEEE80211_F_ASCAN))
        return kIOReturnSuccess;
    ieee80211_free_allnodes(ic, 0);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
setDEAUTH(struct apple80211_deauth_data *da)
{
    XYLog("%s\n", __FUNCTION__);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getMCS(struct apple80211_mcs_data* md)
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    struct ieee80211_node *ni = ieee80211_mld_active_node(ic);
    if (ic->ic_state != IEEE80211_S_RUN ||  ni == NULL || !md)
        return 6;
    if (ni->ni_he_txrate_kbps && !ni->ni_he_tx_nss)
        return kIOReturnNotReady;
    md->version = APPLE80211_VERSION;
    md->index = ni->ni_txmcs;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getLINK_CHANGED_EVENT_DATA(struct apple80211_link_changed_event_data *ed)
{
    if (ed == nullptr)
        return 16;
    
    struct ieee80211com *ic = fHalService->get80211Controller();
    
    bzero(ed, sizeof(apple80211_link_changed_event_data));
    ed->isLinkDown = !(instance->currentStatus & kIONetworkLinkActive);
    if (ed->isLinkDown) {
        ed->voluntary = disassocIsVoluntary;
        ed->reason = APPLE80211_LINK_DOWN_REASON_DEAUTH;
    } else
        ed->rssi = -(0 - IWM_MIN_DBM - ieee80211_mld_active_node(ic)->ni_rssi);
    XYLogE("Link %s, reason: %d, voluntary: %d\n", ed->isLinkDown ? "down" : "up", ed->reason, ed->voluntary);
    return kIOReturnSuccess;
}

bool AirportItlwmSkywalkInterface::
isChipInterfaceReady()
{
    struct ieee80211com *ic = fHalService->get80211Controller();
    return (ic->ic_if.if_flags & IFF_RUNNING) != 0;
}

IO80211LinkState AirportItlwmSkywalkInterface::
linkState()
{
#if defined(AIRPORT_WCL) && __IO80211_TARGET != __MAC_15_2
    // WCL owns the BSD link transition; S_RUN precedes that transition.
    return IO80211InfraInterface::linkState();
#else
    struct ieee80211com *ic = fHalService->get80211Controller();
    return ic->ic_state == IEEE80211_S_RUN ? kIO80211NetworkLinkUp : kIO80211NetworkLinkDown;
#endif
}

void AirportItlwmSkywalkInterface::
setScanningState(unsigned int channel, bool scanning, apple80211_scan_data *data, int reason)
{
}

#ifdef AIRPORT_WCL
IOReturn AirportItlwmLowLatencyInterface::
setPowerState(unsigned long state, IOService *device)
{
    return IO80211SkywalkInterface::setPowerState(state, device);
}

IOReturn AirportItlwmLowLatencyInterface::
processBSDCommand(struct __ifnet *ifp, unsigned int command, void *data)
{
    // _IOW('i', 200, ifreq), _IOW('i', 200, ifdrv), _IOWR('i', 201, ifreq), _IOWR('i', 201, ifdrv), _IOWR('i', 200, ifreq)
    if (command == 0x802069c8 || command == 0x802869c8 || command == 0xc02069c8 || command == 0xc02069c9 ||
        command == 0xc02869c9)
        return EINVAL;
    return AirportItlwmSkywalkInterface::processBSDCommand(ifp, command, data);
}
#endif

IOReturn AirportItlwmSkywalkInterface::
processBSDCommand(struct __ifnet *ifp, unsigned int cmd, void *data)
{
    if (data && (cmd == (unsigned int)SIOCSA80211 || cmd == (unsigned int)SIOCGA80211)) {
        auto req = static_cast<struct apple80211req *>(data);
        if (req->req_type == APPLE80211_IOC_SCAN_REQ && req->req_data)
            return setSCAN_REQ(static_cast<struct apple80211_scan_data *>(req->req_data));
        if (req->req_type == APPLE80211_IOC_SCAN_RESULT && req->req_data) {
            IOReturn result = getSCAN_RESULT(static_cast<struct apple80211_scan_result *>(req->req_data));
            return result;
        }
    }
    return kIOReturnUnsupported;
}

IOReturn AirportItlwmSkywalkInterface::
setSCAN_REQ(struct apple80211_scan_data *sd)
{
#if defined(AIRPORT_WCL) && __IO80211_TARGET == __MAC_15_2
    if (!sd || sd->ssid_len > sizeof(sd->ssid) ||
        sd->num_channels > nitems(sd->channels) ||
        sd->scan_type < APPLE80211_SCAN_TYPE_ACTIVE ||
        sd->scan_type > APPLE80211_SCAN_TYPE_BACKGROUND)
        return kIOReturnBadArgument;

    AirportWCL::ScanRequest scan = {};
    scan.type = sd->scan_type;
    scan.ssidLength = sd->ssid_len;
    scan.channelCount = sd->num_channels;
    memcpy(scan.ssid, sd->ssid, scan.ssidLength);
    memcpy(scan.bssid, sd->bssid.octet, sizeof(scan.bssid));
    for (unsigned i = 0; i < scan.channelCount; ++i) {
        const auto &entry = sd->channels[i];
        if (entry.channel == 0 || entry.channel >= 256)
            continue;
        auto channels = (entry.flags & APPLE80211_C_FLAG_6GHZ) ?
            scan.channels6GHz : scan.channels;
        setbit(channels, entry.channel);
    }
    return runWCLCommand(16, &scan);
#else
    struct ieee80211com *ic = fHalService->get80211Controller();
#if 0
    XYLog("%s Type: %u BSS Type: %u PHY Mode: %u Dwell time: %u Rest time: %u Num channels: %u SSID: %s BSSID: %s\n",
          __FUNCTION__,
          sd->scan_type,
          sd->bss_type,
          sd->phy_mode,
          sd->dwell_time,
          sd->rest_time,
          sd->num_channels,
          sd->ssid,
          ether_sprintf(sd->bssid.octet));
#endif
    if (fScanResultWrapping)
        return 22;
    if (ic->ic_state <= IEEE80211_S_INIT)
        return 22;
    if (sd->scan_type == APPLE80211_SCAN_TYPE_FAST || sd->scan_type == APPLE80211_SCAN_TYPE_PASSIVE) {
        if (scanSource) {
            scanSource->setTimeoutMS(100);
            scanSource->enable();
        }
        return kIOReturnSuccess;
    }
#ifdef AIRPORT_WCL
    int bgErr = ieee80211_begin_cache_bgscan(&ic->ic_ac.ac_if);
#else
    int bgErr = itlWFDCacheScan(ic, sd->ssid, sd->ssid_len);
#endif
    if (bgErr != 0)
        return bgErr == EBUSY ? kIOReturnBusy : kIOReturnError;
    if (scanSource) {
        scanSource->setTimeoutMS(100);
        scanSource->enable();
    }
    return kIOReturnSuccess;
#endif
}

extern OSDictionary *convertScanToDictionary(apple80211_scan_result *a1);

static int convertNodeToScanResult(ItlHalService *fHalService, struct ieee80211_node *fNextNodeToSend, apple80211_scan_result *result)
{
    bzero(result, sizeof(*result));
    result->version = APPLE80211_VERSION;
    if (fNextNodeToSend->ni_rsnie_tlv && fNextNodeToSend->ni_rsnie_tlv_len > 0) {
        result->asr_ie_len = fNextNodeToSend->ni_rsnie_tlv_len;
        memcpy(result->asr_ie_data, fNextNodeToSend->ni_rsnie_tlv, MIN(result->asr_ie_len, sizeof(result->asr_ie_data)));
    } else {
        result->asr_ie_len = 0;
    }
    result->asr_beacon_int = fNextNodeToSend->ni_intval;
    for (int i = 0; i < result->asr_nrates; i++ )
        result->asr_rates[i] = fNextNodeToSend->ni_rates.rs_rates[i];
    result->asr_nrates = fNextNodeToSend->ni_rates.rs_nrates;
    result->asr_age = (uint32_t)(airport_up_time() - fNextNodeToSend->ni_age_ts);
    result->asr_cap = fNextNodeToSend->ni_capinfo;
    result->asr_channel.version = APPLE80211_VERSION;
    /*
     * A node can be in the tree without a channel: one created from a neighbour
     * report entry, or one still alive while the interface is being taken down.
     * Scanning the list for the caller must not dereference it.
     */
    const struct ieee80211_channel *chan = fNextNodeToSend->ni_chan;
    if (chan != NULL && chan != IEEE80211_CHAN_ANYC) {
        result->asr_channel.channel = ieee80211_chan2number(
            fHalService->get80211Controller(), chan);
        result->asr_channel.flags =
            ieeeChanFlag2appleScanFlagVentura(chan->ic_flags);
    }
    result->asr_noise = fNextNodeToSend->ni_chan ?
        fHalService->getDriverInfo()->getBSSNoise(fNextNodeToSend->ni_chan) : 0;
    result->asr_rssi = -(0 - IWM_MIN_DBM - fNextNodeToSend->ni_rssi);
    memcpy(result->asr_bssid, fNextNodeToSend->ni_bssid, IEEE80211_ADDR_LEN);
    result->asr_ssid_len = fNextNodeToSend->ni_esslen;
    if (result->asr_ssid_len != 0)
        memcpy(&result->asr_ssid, fNextNodeToSend->ni_essid, result->asr_ssid_len);
    return 0;
}

// IO80211PeerManager::getHtCapabilityIE asks for this through the station
// interface when AWDL comes up and copies the 28 bytes after version; its
// buildEnhDataRateTlv puts everything after hc_id / hc_len into TLV 7 of
// our PSF and MI frames. Without it peers see "HTorVHT:0" and never cache
// us for data (seen in iOS logs). Only with -itlawdl, so stock boots are
// unchanged.
IOReturn AirportItlwmSkywalkInterface::
getHT_CAPABILITY(apple80211_ht_capability *d)
{
    static int awdl = -1;
    if (awdl < 0) {
        awdl = itlAWDLEnabled() ? 1 : 0;
    }
    struct ieee80211com *ic = fHalService ? fHalService->get80211Controller() : NULL;
    if (awdl != 1 || !d || !ic)
        return kIOReturnUnsupported;
    memset(d, 0, sizeof(*d));
    d->version = APPLE80211_VERSION;
    d->hc_id = IEEE80211_ELEMID_HTCAPS;
    d->hc_len = 26;
    d->hc_cap = ic->ic_htcaps;
    d->hc_param = ic->ic_ampdu_params;
    memcpy(d->hc_mcsset, ic->ic_sup_mcs, sizeof(d->hc_mcsset) < sizeof(ic->ic_sup_mcs) ?
           sizeof(d->hc_mcsset) : sizeof(ic->ic_sup_mcs));
    if (!d->hc_mcsset[0])
        d->hc_mcsset[0] = 0xff;     /* MCS 0-7 */
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getVHT_CAPABILITY(apple80211_vht_capability *d)
{
    static int awdl = -1;
    if (awdl < 0)
        awdl = itlAWDLEnabled() ? 1 : 0;
    struct ieee80211com *ic = fHalService ? fHalService->get80211Controller() : NULL;
    if (awdl != 1 || !d || !ic ||
        (!(ic->ic_flags & IEEE80211_F_VHTON) && !ic->ic_vhtcaps))
        return kIOReturnUnsupported;
    memset(d, 0, 18);
    d->version = APPLE80211_VERSION;
    /*
     * Apple IO80211 getVhtCapabilityIE() expects an 18-byte layout:
     * version(4) + EID 191(1) + len 12(1) + VHT Cap Info(4) + VHT MCS Set(8).
     * Advertise 80 MHz / SGI80 / LDPC / STBC without 160 MHz or beamforming.
     */
    uint8_t *raw = reinterpret_cast<uint8_t *>(d);
    raw[4] = 191; /* IEEE80211_ELEMID_VHTCAPS */
    raw[5] = 12;
    const uint32_t vhtCap = 0x038001b2u;
    raw[6] = (uint8_t)(vhtCap & 0xff);
    raw[7] = (uint8_t)((vhtCap >> 8) & 0xff);
    raw[8] = (uint8_t)((vhtCap >> 16) & 0xff);
    raw[9] = (uint8_t)((vhtCap >> 24) & 0xff);
    const bool twoStream = ic->ic_sup_mcs[1] != 0;
    const uint16_t mcsMap = twoStream ? 0xfffa : 0xfffe;
    /* IEEE 802.11-2020 §9.4.2.157.3: Highest Supported Long GI Data Rate (780 / 390 Mbps). */
    const uint16_t highest = twoStream ? 0x030c : 0x0186;
    raw[10] = (uint8_t)(mcsMap & 0xff);
    raw[11] = (uint8_t)(mcsMap >> 8);
    raw[12] = (uint8_t)(highest & 0xff);
    raw[13] = (uint8_t)(highest >> 8);
    raw[14] = (uint8_t)(mcsMap & 0xff);
    raw[15] = (uint8_t)(mcsMap >> 8);
    raw[16] = (uint8_t)(highest & 0xff);
    raw[17] = (uint8_t)(highest >> 8);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getCURRENT_NETWORK(apple80211_scan_result *sr)
{
    if (fHalService->get80211Controller()->ic_state != IEEE80211_S_RUN || fHalService->get80211Controller()->ic_bss == NULL)
        return kIOReturnError;
    convertNodeToScanResult(fHalService, fHalService->get80211Controller()->ic_bss, sr);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getCOLOCATED_NETWORK_SCOPE_ID(apple80211_colocated_network_scope_id *as)
{
    if (!as)
        return kIOReturnBadArgument;
    as->version = APPLE80211_VERSION;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::
getSCAN_RESULT(struct apple80211_scan_result *sr)
{
    for (;;) {
        if (fNextNodeToSend == NULL) {
            if (fScanResultWrapping) {
                fScanResultWrapping = false;
                return 5;
            } else {
                fNextNodeToSend = RB_MIN(ieee80211_tree, &fHalService->get80211Controller()->ic_tree);
                if (fNextNodeToSend == NULL) {
                    return 5;
                }
            }
        }
        /* A node without a channel has no result to describe; step over it. */
        if (fNextNodeToSend->ni_chan != NULL &&
            fNextNodeToSend->ni_chan != IEEE80211_CHAN_ANYC)
            break;
        fNextNodeToSend = RB_NEXT(ieee80211_tree,
            &fHalService->get80211Controller()->ic_tree, fNextNodeToSend);
        if (fNextNodeToSend == NULL)
            fScanResultWrapping = true;
    }
//    XYLog("%s ni_bssid=%s ni_essid=%s channel=%d flags=%d asr_cap=%d asr_nrates=%d asr_ssid_len=%d asr_ie_len=%d asr_rssi=%d\n", __FUNCTION__, ether_sprintf(fNextNodeToSend->ni_bssid), fNextNodeToSend->ni_essid, ieee80211_chan2ieee(ic, fNextNodeToSend->ni_chan), ieeeChanFlag2apple(fNextNodeToSend->ni_chan->ic_flags, -1), fNextNodeToSend->ni_capinfo, fNextNodeToSend->ni_rates.rs_nrates, fNextNodeToSend->ni_esslen, fNextNodeToSend->ni_rsnie_tlv == NULL ? 0 : fNextNodeToSend->ni_rsnie_tlv_len, fNextNodeToSend->ni_rssi);
    convertNodeToScanResult(fHalService, fNextNodeToSend, sr);
    
    fNextNodeToSend = RB_NEXT(ieee80211_tree, &HalService->get80211Controller()->ic_tree, fNextNodeToSend);
    if (fNextNodeToSend == NULL)
        fScanResultWrapping = true;

    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::getWOW_PARAMETERS(
    apple80211_wow_parameter_data *data)
{
    if (!data)
        return kIOReturnBadArgument;
    data->version = APPLE80211_VERSION;
    data->wake_cond_map[0] = fWowConfig.wakeConditions;
    data->beacon_loss_time = fWowConfig.beaconLossTime;
    data->pattern_count = fWowConfig.patternCount;
    for (uint32_t i = 0; i < fWowConfig.patternCount &&
            i < APPLE80211_MAX_WOW_PATTERNS; i++) {
        if (!data->patterns[i].pattern ||
            data->patterns[i].len < fWowConfig.patternLengths[i])
            return kIOReturnNoSpace;
        if (fWowConfig.patternLengths[i] &&
            copyout(fWowConfig.patterns[i], (user_addr_t)data->patterns[i].pattern,
                fWowConfig.patternLengths[i]) != 0)
            return kIOReturnBadArgument;
        data->patterns[i].len = fWowConfig.patternLengths[i];
    }
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::setWOW_PARAMETERS(
    apple80211_wow_parameter_data *data)
{
    if (!data || data->pattern_count > APPLE80211_MAX_WOW_PATTERNS ||
        !fHalService)
        return kIOReturnBadArgument;

    ItlWowConfig config = fWowConfig;
    config.wakeConditions = data->wake_cond_map[0];
    config.beaconLossTime = data->beacon_loss_time;
    config.patternCount = 0;
    config.magicPacket = (config.wakeConditions &
        (1U << ItlWowWakeConditionMagicPacket)) != 0;
    memset(config.patternLengths, 0, sizeof(config.patternLengths));
    memset(config.patterns, 0, sizeof(config.patterns));
    for (uint32_t i = 0; i < data->pattern_count; i++) {
        const size_t length = MIN(data->patterns[i].len,
            (size_t)ItlWowMaxPatternLength);
        if (!length)
            continue;
        if (!data->patterns[i].pattern)
            return kIOReturnBadArgument;
        if (copyin((user_addr_t)data->patterns[i].pattern,
                config.patterns[config.patternCount], length) != 0)
            return kIOReturnBadArgument;
        config.patternLengths[config.patternCount] = (uint8_t)length;
        config.patternCount++;
    }
    const IOReturn result = fHalService->configureWow(config);
    if (result == kIOReturnSuccess) {
        fWowConfig = config;
        setProperty("ItlwmWowPatternCount", fWowConfig.patternCount, 32);
        setProperty("ItlwmWowWakeConditions", fWowConfig.wakeConditions, 32);
    }
    return result;
}

IOReturn AirportItlwmSkywalkInterface::getWOW_ENABLED(
    apple80211_state_data *data)
{
    if (!data)
        return kIOReturnBadArgument;
    data->version = APPLE80211_VERSION;
    data->state = fWowEnabled ? 1 : 0;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::setWOW_ENABLED(
    apple80211_state_data *data)
{
    if (!data || !fHalService)
        return kIOReturnBadArgument;
    const bool enabled = data->state != 0;
    const IOReturn result = fHalService->setWowEnabled(enabled);
    if (result == kIOReturnSuccess) {
        fWowEnabled = enabled;
        fWowConfig.enabled = enabled;
        setProperty("ItlwmWowEnabled", enabled);
    }
    return result;
}

void AirportItlwmSkywalkInterface::setWoWEnabled(bool enabled)
{
    if (fHalService) {
        IOReturn ret = fHalService->setWowEnabled(enabled);
        if (ret != kIOReturnSuccess) {
            XYLogE("%s: setWowEnabled(%d) failed=0x%x\n", __FUNCTION__, enabled, ret);
            return;
        }
    }
    fWowEnabled = enabled;
    fWowConfig.enabled = enabled;
    setProperty("ItlwmWowEnabled", enabled);
}

#ifdef AIRPORT_WCL

IOReturn AirportItlwmSkywalkInterface::getHW_ADDR(apple80211_hw_mac_address *data)
{
    if (!data) return kIOReturnBadArgument;
    AirportWCL::HardwareAddress value;
    if (!AirportWCL::copyHardwareAddress(wclPermanentMAC, value)) return kIOReturnNotReady;
    memcpy(data, &value, sizeof(value));
    return kIOReturnSuccess;
}

#if __IO80211_TARGET == __MAC_15_2
IOReturn AirportItlwmSkywalkInterface::setMacAddress(ether_addr &address)
{
    return instance->setHardwareAddress(&address, IEEE80211_ADDR_LEN);
}
#else
IOReturn AirportItlwmSkywalkInterface::setMacAddress(mloAddrArray &addresses)
{
    return instance->setMloHardwareAddresses(&addresses);
}
#endif

#endif

#ifndef AIRPORT_WCL
IOReturn AirportItlwmSkywalkInterface::getHW_ADDR(apple80211_hw_mac_address *)
{
    return kIOReturnUnsupported;
}
#endif

static uint64_t rangingHostUs()
{
    uint64_t now = 0, ns = 0;
    clock_get_uptime(&now);
    absolutetime_to_nanoseconds(now, &ns);
    return ns / 1000ULL;
}

void AirportItlwmSkywalkInterface::postRangingMessage(uint32_t event, void *data, size_t size)
{
#ifdef AIRPORT_WCL
    if (instance)
        instance->postMessage(this, event, data, size, true);
#else
    postMessage(event, data, size, true);
#endif
}

void AirportItlwmSkywalkInterface::publishRangingMode(ItlFtm::Capabilities caps)
{
    if (fRangingRssiSim.enabled) {
        char buf[64];
        snprintf(buf, sizeof(buf), "rssi-sim(thresh=%d,hw=%u)",
                 int(fRangingRssiSim.thresholdDbm), ItlFtm::supported(caps) ? 1u : 0u);
        setProperty("AirportItlwm-RangingMode", buf);
    } else if (ItlFtm::supported(caps)) {
        setProperty("AirportItlwm-RangingMode", "hardware-ftm");
    } else {
        setProperty("AirportItlwm-RangingMode", "unsupported");
    }
}

bool AirportItlwmSkywalkInterface::ensureRangingSimTimer()
{
    if (fRangingSimTimer)
        return true;
    IOWorkLoop *loop = _fCommandGate ? _fCommandGate->getWorkLoop() :
        (instance ? instance->getWorkLoop() : nullptr);
    if (!loop)
        return false;
    IOTimerEventSource *timer = IOTimerEventSource::timerEventSource(this, rangingSimTimerFired);
    if (!timer)
        return false;
    if (loop->addEventSource(timer) != kIOReturnSuccess) {
        timer->release();
        return false;
    }
    fRangingSimTimer = timer;
    return true;
}

void AirportItlwmSkywalkInterface::teardownRangingSimTimer()
{
    if (!fRangingSimTimer)
        return;
    fRangingSimTimer->cancelTimeout();
    if (IOWorkLoop *loop = fRangingSimTimer->getWorkLoop())
        loop->removeEventSource(fRangingSimTimer);
    OSSafeReleaseNULL(fRangingSimTimer);
}

void AirportItlwmSkywalkInterface::armRangingSimTimer(uint64_t nowUs)
{
    if (!fRangingSimTimer)
        return;
    uint64_t delayUs = 0;
    bool need = false;
    if (fRangingSimAuthPending) {
        delayUs = fRangingSimAuthAtUs > nowUs ? (fRangingSimAuthAtUs - nowUs) : 1000ULL;
        need = true;
    }
    if (fRangingSimActive) {
        const uint64_t elapsedUs = nowUs >= fRangingSimStartUs ? (nowUs - fRangingSimStartUs) : 0;
        const uint64_t pollUs = elapsedUs < ItlRangingApple::RssiSimSettleUs ?
            (ItlRangingApple::RssiSimSettleUs - elapsedUs) :
            uint64_t(ItlRangingApple::RssiSimPollMs) * 1000ULL;
        if (!need || pollUs < delayUs)
            delayUs = pollUs;
        need = true;
    }
    if (!need) {
        fRangingSimTimer->cancelTimeout();
        return;
    }
    uint32_t delayMs = uint32_t((delayUs + 999ULL) / 1000ULL);
    if (!delayMs)
        delayMs = 1;
    fRangingSimTimer->setTimeoutMS(delayMs);
}

void AirportItlwmSkywalkInterface::rangingSimTimerFired(OSObject *owner, IOTimerEventSource *)
{
    if (auto *self = OSDynamicCast(AirportItlwmSkywalkInterface, owner))
        self->serviceRangingSim();
}

void AirportItlwmSkywalkInterface::serviceRangingSim()
{
    using namespace ItlRangingApple;
    if (fRanging.stopping || !instance)
        return;
    const uint64_t nowUs = rangingHostUs();
    if (fRangingSimAuthPending && nowUs >= fRangingSimAuthAtUs) {
        uint8_t mac[6];
        memcpy(mac, fRangingSimAuthMac, sizeof(mac));
        fRangingSimAuthPending = false;
        rangingAuthResult(mac, true);
    }
    if (fRangingSimActive) {
        const uint64_t elapsedUs = nowUs >= fRangingSimStartUs ? (nowUs - fRangingSimStartUs) : 0;
        if (elapsedUs >= RssiSimSettleUs) {
            const uint32_t count = fRanging.start.count;
            bool fresh[MaxStartPeers] = {};
            int8_t dbm[MaxStartPeers] = {};
            uint8_t seenCh[MaxStartPeers] = {};
            uint32_t ageMs[MaxStartPeers] = {};
            bool allPass = count > 0;
            for (uint32_t i = 0; i < count && i < MaxStartPeers; ++i) {
#ifdef ITL_AWDL_TARGET
                if (auto *awdl = instance->fAWDLIf) {
                    fresh[i] = awdl->lookupRangingRssi(fRanging.start.peers[i].mac,
                                                       dbm[i], seenCh[i], ageMs[i],
                                                       RssiSimMaxAgeUs);
                }
#endif
                if (!fresh[i] || dbm[i] < fRangingRssiSim.thresholdDbm)
                    allPass = false;
            }
            if (allPass || elapsedUs >= RssiSimWaitUs) {
                fRangingSimActive = false;
                ItlRangingApple::Start request;
                if (fRanging.complete(fRanging.cookie, request)) {
                    for (uint32_t i = 0; i < request.count && i < MaxStartPeers; ++i) {
                        uint8_t result[PeerSize];
                        const auto &peer = request.peers[i];
                        const bool pass = fresh[i] && dbm[i] >= fRangingRssiSim.thresholdDbm;
                        if (pass) {
                            resultRssiSimSuccess(peer, dbm[i], seenCh[i], result);
                            const uint8_t ch = seenCh[i] ? seenCh[i] : (peer.channel ? peer.channel : 6);
                            const uint32_t distMm = rssiSimDistanceMm(dbm[i]);
#ifdef ITL_AWDL_TARGET
                            if (auto *awdl = instance->fAWDLIf)
                                awdl->publishRangingSimSignal("ok", dbm[i], ch, ageMs[i],
                                                              fRangingRssiSim.thresholdDbm, distMm);
#endif
                            XYLog("%s: RSSI-sim OK peer=%u rssi=%d thresh=%d ch=%u ageMs=%u distMm=%u n=%u\n",
                                  __FUNCTION__, i, int(dbm[i]), int(fRangingRssiSim.thresholdDbm),
                                  ch, ageMs[i], distMm, unsigned(result[434]));
                        } else {
                            resultFailure(peer, false, fresh[i] ? dbm[i] : 0, result);
#ifdef ITL_AWDL_TARGET
                            if (auto *awdl = instance->fAWDLIf)
                                awdl->publishRangingSimSignal("deny", fresh[i] ? dbm[i] : 0,
                                                              seenCh[i], ageMs[i],
                                                              fRangingRssiSim.thresholdDbm, 0);
#endif
                            XYLog("%s: RSSI-sim DENY peer=%u fresh=%u rssi=%d thresh=%d ageMs=%u awdl=%u\n",
                                  __FUNCTION__, i, fresh[i] ? 1u : 0u, int(dbm[i]),
                                  int(fRangingRssiSim.thresholdDbm), ageMs[i],
#ifdef ITL_AWDL_TARGET
                                  instance->fAWDLIf ? 1u : 0u
#else
                                  0u
#endif
                                  );
                        }
                        postRangingMessage(ResultEvent, result, sizeof(result));
                    }
                    postRangingMessage(ResultEvent, nullptr, 0);
                }
            }
        }
    }
    armRangingSimTimer(nowUs);
}

void AirportItlwmSkywalkInterface::stopRanging()
{
    if (!fRangingPrimary)
        return;
    if (!fRanging.stopping) {
        if (_fCommandGate) {
            rangingCommand(RangingOperation::Stop, nullptr);
        } else {
            fRanging.stopping = true;
            fRanging.enabled = false;
            fRangingSimActive = false;
            fRangingSimAuthPending = false;
            teardownRangingSimTimer();
        }
    } else {
        teardownRangingSimTimer();
    }
}

void AirportItlwmSkywalkInterface::free()
{
    stopRanging();
#ifdef AIRPORT_WCL
    if (joinTimer || wclEapolSource)
        stopWCL();
#endif
    IO80211InfraProtocol::free();
}

IOReturn AirportItlwmSkywalkInterface::getRANGING_CAPS(apple80211_ranging_capabilities_t *data)
{
    return rangingCommand(RangingOperation::Caps, data);
}

IOReturn AirportItlwmSkywalkInterface::getRANGING_ENABLE(apple80211_ranging_enable_request_t *data)
{
    return rangingCommand(RangingOperation::GetEnable, data);
}

IOReturn AirportItlwmSkywalkInterface::setRANGING_ENABLE(apple80211_ranging_enable_request_t *data)
{
    return rangingCommand(RangingOperation::SetEnable, data);
}

IOReturn AirportItlwmSkywalkInterface::getRANGING_START(apple80211_ranging_start_request_t *data)
{
    return rangingCommand(RangingOperation::GetStart, data);
}

IOReturn AirportItlwmSkywalkInterface::setRANGING_START(apple80211_ranging_start_request_t *data)
{
    return rangingCommand(RangingOperation::SetStart, data);
}

IOReturn AirportItlwmSkywalkInterface::setRANGING_AUTHENTICATE(apple80211_ranging_authenticate_request_t *data)
{
    return rangingCommand(RangingOperation::Authenticate, data);
}

void AirportItlwmSkywalkInterface::rangingAuthResult(const uint8_t (&address)[6], bool success)
{
    using namespace ItlRangingApple;
    uint8_t event[AuthEventSize];
    if (success)
        authSuccess(address, event);
    else
        authFailure(address, event);
    postRangingMessage(AuthEvent, event, sizeof(event));
}

static IOReturn rangingIOReturn(int error)
{
    switch (error) {
        case 0: return kIOReturnSuccess;
        case EINVAL: return kIOReturnBadArgument;
        case ENOTSUP: return kIOReturnUnsupported;
        case EBUSY: return kIOReturnBusy;
        case ENOMEM: return kIOReturnNoMemory;
        case ENOENT:
        case ENXIO: return kIOReturnNotReady;
        default: return kIOReturnIOError;
    }
}

IOReturn AirportItlwmSkywalkInterface::rangingCommand(RangingOperation operation, void *data)
{
    if (!fRangingPrimary)
        return kIOReturnUnsupported;
#ifdef AIRPORT_WCL
    if (operation != RangingOperation::Stop && isWCLStopping())
        return kIOReturnNotReady;
#endif
    if (!data && operation != RangingOperation::Stop)
        return kIOReturnBadArgument;
    if (!_fCommandGate)
        return kIOReturnNotReady;
    return _fCommandGate->runAction([](OSObject *, void *self, void *op, void *arg, void *) -> IOReturn {
        return static_cast<AirportItlwmSkywalkInterface *>(self)->rangingCommandGated(
            *static_cast<RangingOperation *>(op), arg);
    }, this, &operation, data);
}

IOReturn AirportItlwmSkywalkInterface::rangingCommandGated(RangingOperation operation, void *data)
{
    using namespace ItlRangingApple;
    auto *bytes = static_cast<uint8_t *>(data);
    if (operation == RangingOperation::Stop) {
        fRanging.stopping = true;
        fRanging.enabled = false;
        const bool wasSim = fRangingSimActive;
        fRangingSimActive = false;
        fRangingSimAuthPending = false;
        teardownRangingSimTimer();
        if (fHalService)
            fHalService->observeTiming(nullptr);
        const auto cookie = fRanging.cookie;
        ItlRangingApple::Start discarded;
        if (fRanging.complete(cookie, discarded) && !wasSim && fHalService) {
            IOReturn cancelRet = fHalService->cancelFtm(cookie);
            if (cancelRet != kIOReturnSuccess)
                XYLogE("%s: cancelFtm failed ret=0x%x\n", __FUNCTION__, cancelRet);
            return cancelRet;
        }
        return kIOReturnSuccess;
    }
    if (fRanging.stopping || !fHalService || !instance)
        return kIOReturnNotReady;
    const auto caps = fHalService->ftmCapabilities();
    const bool hwFtm = ItlFtm::supported(caps);
    const bool useRssiSim = fRangingRssiSim.enabled;
    if (operation == RangingOperation::Caps || operation == RangingOperation::SetEnable)
        publishRangingMode(caps);
    if (!hwFtm && !useRssiSim && operation != RangingOperation::SetStart) {
        // ENABLE has no peer address. Observe only a recently heard sync master.
        // This does not make the radio rangeable or authenticate a peer.
        if (operation == RangingOperation::SetEnable) {
            bool enabled;
            if (const int error = decodeEnable(bytes, EnableHeaderSize, enabled))
                return rangingIOReturn(error);
            if (!enabled)
                fHalService->observeTiming(nullptr);
#ifdef ITL_AWDL_TARGET
            else {
                uint8_t peer[6];
                if (instance->fAWDLIf && instance->fAWDLIf->recentTimingPeer(peer))
                    fHalService->observeTiming(peer);
            }
#endif
        }
        return kIOReturnUnsupported;
    }
    auto *ic = fHalService->get80211Controller();
    if (!ic)
        return kIOReturnNotReady;
    const auto *home = ic->ic_state == IEEE80211_S_RUN && ic->ic_bss ? ic->ic_bss->ni_chan : nullptr;
    const uint8_t homeIndex = home && home != IEEE80211_CHAN_ANYC ?
        ieee80211_chan2ieee(ic, home) : 0;
    const bool home6 = homeIndex && IEEE80211_IS_CHAN_6GHZ(home);
    const auto cancelActive = [&]() -> IOReturn {
        const auto cookie = fRanging.cookie;
        const int error = fHalService->cancelFtm(cookie);
        if (error == ENOENT || error == ENXIO) {
            ItlRangingApple::Start discarded;
            fRanging.complete(cookie, discarded);
            return error == ENOENT ? kIOReturnSuccess : rangingIOReturn(error);
        }
        return rangingIOReturn(error);
    };
    switch (operation) {
        case RangingOperation::Caps: {
            const uint8_t index = ic->ic_awdl_listen_chan ? ic->ic_awdl_listen_chan : homeIndex;
            const auto *channel = &ic->ic_channels[index];
            const bool validChannel = index && isset(ic->ic_chan_active, index) &&
                (!IEEE80211_IS_CHAN_6GHZ(channel) || (index == homeIndex && caps.requestVersion >= 13));
            uint8_t capChannel = validChannel ? ieee80211_chan2number(ic, channel) : 0;
            uint32_t flags = validChannel ?
                ieeeChanFlag2apple(channel->ic_flags, IEEE80211_CHAN_WIDTH_20) : 0;
            if (useRssiSim && !capChannel) {
                capChannel = 6;
                flags = APPLE80211_C_FLAG_2GHZ | APPLE80211_C_FLAG_20MHZ | APPLE80211_C_FLAG_ACTIVE;
            }
            uint8_t result[CapsSize];
            capabilities(hwFtm || useRssiSim, capChannel, flags, result);
            memcpy(bytes, result, sizeof(result));
            return kIOReturnSuccess;
        }
        case RangingOperation::GetEnable:
            ItlFtm::write32(bytes, Version);
            ItlFtm::write32(bytes + 4, fRanging.enabled);
            return kIOReturnSuccess;
        case RangingOperation::SetEnable: {
            bool enabled;
            if (const int error = decodeEnable(bytes, EnableHeaderSize, enabled))
                return rangingIOReturn(error);
#ifdef ITL_AWDL_TARGET
            if (!enabled && instance->fAWDLIf)
                instance->fAWDLIf->clearRangingKeys();
#endif
            fRanging.enabled = enabled;
            if (useRssiSim) {
                if (!enabled) {
                    fRangingSimAuthPending = false;
                    fRangingSimActive = false;
                    ItlRangingApple::Start discarded;
                    fRanging.complete(fRanging.cookie, discarded);
                    if (fRangingSimTimer)
                        fRangingSimTimer->cancelTimeout();
                }
                return kIOReturnSuccess;
            }
            return (!enabled && fRanging.cookie) ? cancelActive() : kIOReturnSuccess;
        }
        case RangingOperation::GetStart:
            encodeStart(fRanging.start, bytes);
            return kIOReturnSuccess;
        case RangingOperation::Authenticate: {
            uint8_t mac[6];
            if (const int error = decodeAuthenticate(bytes, AuthenticateSize, mac))
                return rangingIOReturn(error);
#ifdef ITL_AWDL_TARGET
            if (!caps.secureLtf && instance->fAWDLIf)
                instance->fAWDLIf->publishRangingSignal(mac, bytes[40]);
#endif
            const auto role = ItlFtm::read32(bytes + 4);
            // Static roles continue synchronously in IO80211RangingManager.
            // An additional Event84 would start the same burst a second time.
            if (role == 3 || role == 4)
                return kIOReturnSuccess;
            if (useRssiSim) {
                if (!ensureRangingSimTimer())
                    return kIOReturnNoMemory;
                memcpy(fRangingSimAuthMac, mac, sizeof(fRangingSimAuthMac));
                const uint64_t nowUs = rangingHostUs();
                fRangingSimAuthAtUs = nowUs + uint64_t(RssiSimAuthDelayMs) * 1000ULL;
                fRangingSimAuthPending = true;
                armRangingSimTimer(nowUs);
                return kIOReturnSuccess;
            }
#ifdef ITL_AWDL_TARGET
            if (ItlFtm::protectedSupported(caps)) {
                if (!instance->fAWDLIf || fRanging.cookie)
                    return kIOReturnNotReady;
                return rangingIOReturn(instance->fAWDLIf->beginRangingKey(mac, bytes + 48, role == 1, bytes[40]));
            }
#endif
            rangingAuthResult(mac, true);
            return kIOReturnSuccess;
        }
        case RangingOperation::SetStart:
            break;
        case RangingOperation::Stop:
            return kIOReturnSuccess;
    }

    ItlRangingApple::Start start;
    if (const int error = decodeStart(bytes, StartSize, start)) {
        XYLog("%s: FTM start rejected error=%d\n", __FUNCTION__, error);
        return rangingIOReturn(error);
    }
#ifdef ITL_AWDL_TARGET
    if (start.enabled && instance->fAWDLIf && !useRssiSim) {
        for (unsigned i = 0; i < start.count; ++i) {
            const auto &peer = start.peers[i];
            if (!hwFtm || (peer.keyLength && !caps.secureLtf))
                instance->fAWDLIf->publishRangingSignal(peer.mac, peer.channel);
        }
    }
#endif
    if (!hwFtm && !useRssiSim) {
        fHalService->observeTiming(start.enabled && start.count == 1 ? start.peers[0].mac : nullptr);
        return kIOReturnUnsupported;
    }
    if (useRssiSim) {
        if (!start.enabled) {
            if (fRangingSimActive && fRanging.matchesStop(start)) {
                fRangingSimActive = false;
                ItlRangingApple::Start discarded;
                fRanging.complete(fRanging.cookie, discarded);
                armRangingSimTimer(rangingHostUs());
            }
            return kIOReturnSuccess;
        }
        if (!fRanging.enabled)
            return kIOReturnNotReady;
        if (fRanging.cookie)
            return kIOReturnBusy;
        if (!ensureRangingSimTimer())
            return kIOReturnNoMemory;
        const auto cookie = fRanging.begin(start);
        const uint64_t nowUs = rangingHostUs();
        fRangingSimActive = true;
        fRangingSimStartUs = nowUs;
        armRangingSimTimer(nowUs);
        XYLog("%s: RSSI-sim start cookie=%llu peers=%u channel=%u samples=%u thresh=%d\n",
              __FUNCTION__, cookie, start.count, start.peers[0].channel,
              start.peers[0].samples, int(fRangingRssiSim.thresholdDbm));
        return kIOReturnSuccess;
    }
    if (!start.enabled) {
        if (!fRanging.matchesStop(start))
            return kIOReturnSuccess;
        return cancelActive();
    }
    if (!fRanging.enabled)
        return kIOReturnNotReady;
    if (fRanging.cookie)
        return kIOReturnBusy;

    ItlFtm::Request request = {};
    request.count = start.count;
    request.timeoutMs = start.timeoutMs ? start.timeoutMs : 500;
    request.useRadioSource = true;
    memset(request.bssid, 0xff, sizeof(request.bssid));
    for (unsigned i = 0; i < start.count; ++i) {
        const auto &native = start.peers[i];
        auto &peer = request.peers[i];
        // Native peer records carry a channel number without a band. Only the
        // associated BSSID disambiguates an overlapping 6 GHz channel.
        const bool associated = homeIndex && !memcmp(native.mac, ic->ic_bss->ni_bssid, 6);
        if (associated && (native.keyLength || native.channel != ieee80211_chan2number(ic, home)))
            return kIOReturnUnsupported;
        const uint8_t index = associated ? homeIndex : native.channel;
        const auto &channel = ic->ic_channels[index];
        if (!isset(ic->ic_chan_active, index) ||
            (!IEEE80211_IS_CHAN_2GHZ(&channel) && !IEEE80211_IS_CHAN_5GHZ(&channel) &&
             !(associated && home6 && caps.requestVersion >= 13)))
            return kIOReturnUnsupported;
#ifdef ITL_AWDL_TARGET
        if (instance->fAWDLIf) {
            const auto *material = bytes + StartHeaderSize + i * PeerSize + 40;
            const int status = instance->fAWDLIf->rangingKeyStatus(native.mac, material, native.keyLength);
            if (status == 0)
                peer.protection = ItlFtm::Protection::Pmf;
            else if (status != ENOENT)
                return rangingIOReturn(status);
        }
#endif
        memcpy(peer.address, native.mac, sizeof(peer.address));
        peer.channel = native.channel;
        peer.band = IEEE80211_IS_CHAN_2GHZ(&channel) ? 1 : IEEE80211_IS_CHAN_6GHZ(&channel) ? 2 : 0;
        peer.widthMHz = native.width;
        peer.samples = native.samples ? native.samples : 8;
        if (native.width != 20) {
            const auto width = native.width == 40 ? IEEE80211_CHAN_WIDTH_40 : IEEE80211_CHAN_WIDTH_80;
            bool fallback20 = index != homeIndex || ic->ic_bss->ni_chw != width;
            if (!fallback20) {
                const int offset = home->ic_freq - home->ic_center_freq1;
                const int distance = abs(offset);
                if (distance != 10 && (native.width != 80 || distance != 30)) {
                    fallback20 = true;
                } else {
                    peer.controlPosition = (distance - 10) / 20 + (offset > 0 ? 4 : 0);
                }
            }
            if (fallback20) {
                peer.widthMHz = 20;
                peer.controlPosition = 0;
            }
        }
    }

    // The interface cookie and native token/peer stay local. HAL owns the firmware token and generation fence.
    const auto cookie = fRanging.begin(start);
    request.cookie = cookie;
    const int error = fHalService->startFtm(request, rangingCompletion, this);
    XYLog("%s: FTM start cookie=%llu peers=%u channel=%u samples=%u timeoutMs=%u error=%d\n",
          __FUNCTION__, cookie, request.count, request.peers[0].channel, request.peers[0].samples,
          request.timeoutMs, error);
    if (error) {
        ItlRangingApple::Start discarded;
        fRanging.complete(cookie, discarded);
    }
    return rangingIOReturn(error);
}

void AirportItlwmSkywalkInterface::rangingCompletion(void *context, const ItlFtm::Event &event)
{
    using namespace ItlRangingApple;
    auto *self = static_cast<AirportItlwmSkywalkInterface *>(context);
    self->fRanging.recordEvent(event);
    if (event.end == ItlFtm::End::None)
        return;
    ItlRangingApple::Start request;
    PeerAccum accums[MaxStartPeers];
    if (!self->fRanging.complete(event.cookie, request, accums))
        return;
    for (unsigned i = 0; i < request.count; ++i) {
        uint8_t result[PeerSize];
        XYLog("%s: FTM result cookie=%llu peer=%u end=%u observations=%u\n",
              __FUNCTION__, event.cookie, i, unsigned(event.end), accums[i].validCount);
        const auto &peer = request.peers[i];
        // A batch can finish with only a subset of its protected peers complete.
        const bool needsProtection = peer.keyLength || (event.protectedPeers & (1U << i));
        const bool finished = !needsProtection || (event.finishedProtectedPeers & (1U << i));
        if (event.end == ItlFtm::End::Complete && finished && accums[i].validCount) {
            resultSuccess(peer, accums[i], result);
        } else {
            int8_t dbm = 0;
#ifdef ITL_AWDL_TARGET
            if (!accums[i].validCount && peer.keyLength && event.end != ItlFtm::End::Cancelled &&
                event.end != ItlFtm::End::Restart && self->instance->fAWDLIf &&
                !self->fHalService->ftmCapabilities().secureLtf)
                dbm = self->instance->fAWDLIf->publishRangingSignal(peer.mac, peer.channel);
#endif
            resultFailure(peer, event.end == ItlFtm::End::Cancelled, dbm, result);
        }
        self->postRangingMessage(ResultEvent, result, sizeof(result));
    }
    // IO80211RangingManager::rangingResult requires a trailing NULL Event 0x55
    // to finalize the burst and post Event 0x53 (measurement-done).
    self->postRangingMessage(ResultEvent, nullptr, 0);
}
