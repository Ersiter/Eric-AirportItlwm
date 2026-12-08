#pragma once

#include "if_iwxmld.h"

namespace IwxBE {
enum Family { None, GL, BZ, SC };

inline Family pciFamily(unsigned device)
{
    switch (device) {
    case 0x272b: return GL;
    case 0xa840:
    case 0x7740:
    case 0x4d40: return BZ;
    case 0xe440:
    case 0xe340:
    case 0xd340:
    case 0x6e70:
    case 0xd240:
    case 0x9327: return SC;
    default: return None;
    }
}

inline bool macMatches(Family family, unsigned mac)
{
    return family == GL ? mac == IWL_CFG_MAC_TYPE_GL :
        family == BZ ? (mac == IWL_CFG_MAC_TYPE_BZ || mac == IWL_CFG_MAC_TYPE_BZ_W) :
        family == SC && (mac == IWL_CFG_MAC_TYPE_SC ||
            mac == IWL_CFG_MAC_TYPE_SC2 || mac == IWL_CFG_MAC_TYPE_SC2F);
}

inline unsigned bzStep(unsigned mac, unsigned cnvi)
{
    unsigned step = (cnvi >> 24) & 0xf;
    if (mac == IWL_CFG_MAC_TYPE_BZ_W || ((cnvi & 0xfff) == 0x930 && step == 0))
        return 1;
    return step;
}

inline uint32_t mappedRF(unsigned crf, unsigned cnvi, unsigned otp)
{
    unsigned type;
    switch (crf & 0xfff) {
    case 0x910: type = IWL_CFG_RF_TYPE_FM; break;
    case 0x410: type = IWL_CFG_RF_TYPE_GF; break;
    default: return 0;
    }
    return (type << 12) | (((crf >> 24) & 0xf) << 8) |
        (((crf & (1U << 19)) || (otp & (1U << 4))) ? (1U << 28) : 0) |
        (((cnvi & (1U << 19)) || (otp & (1U << 5))) ? (1U << 29) : 0);
}

inline bool reducedCapability(uint32_t rfid, uint32_t sku)
{
    return CSR_HW_RFID_TYPE(rfid) == IWL_CFG_RF_TYPE_FM && (sku & (1U << 25));
}

inline bool supports320(uint32_t rfid, uint32_t sku, bool integrated, unsigned linkSpeed)
{
    return !reducedCapability(rfid, sku) && (integrated || linkSpeed >= 3);
}

struct Selection {
    Family family;
    unsigned max_api;
    unsigned selected_api;
    bool pinned;
    char prefix[40];
    char firmware[64];
    char pnvm[64];
};

inline bool makePrefix(Selection &selection, unsigned mac, unsigned step, uint32_t rfid)
{
    const char *rf;
    const char *family;
    const unsigned rf_type = CSR_HW_RFID_TYPE(rfid);
    unsigned rfstep = CSR_HW_RFID_STEP(rfid);
    bool cdb = CSR_HW_RFID_IS_CDB(rfid);
    if (!macMatches(selection.family, mac) || step > 3 || rfstep > 3)
        return false;
    if (selection.family == SC)
        family = mac == IWL_CFG_MAC_TYPE_SC ? "sc" : "sc2";
    else
        family = selection.family == GL ? "gl" : "bz";
    switch (rf_type) {
    case IWL_CFG_RF_TYPE_FM: rf = "fm"; break;
    case IWL_CFG_RF_TYPE_WH:
        /* Phase 1 ships WH only for SC/SC2; BZ keeps its FM/GF table. */
        if (selection.family != SC)
            return false;
        rf = "wh";
        break;
    case IWL_CFG_RF_TYPE_GF:
        /* SC c10x GF assets are not bundled in Phase 1. */
        if (selection.family == SC)
            return false;
        rf = "gf";
        break;
    default: return false;
    }
    if (rf_type == IWL_CFG_RF_TYPE_WH && rfstep == 0)
        return false;
    if (selection.family == GL &&
            (rf_type != IWL_CFG_RF_TYPE_FM || cdb))
        return false;
    if (selection.family == SC && cdb)
        return false;
    int length = snprintf(selection.prefix, sizeof(selection.prefix), "iwlwifi-%s-%c0-%s%s-%c0",
        family, 'a' + step, rf, cdb ? "4" : "", 'a' + rfstep);
    return length > 0 && (unsigned)length < sizeof(selection.prefix);
}

inline unsigned apiAt(const Selection &selection, unsigned index)
{
    unsigned limit = selection.max_api;
    if (selection.family == SC) {
        /* SC/SC2 have no 92 (or 86) assets: core API only, no shipped fallback. */
        if (!limit)
            limit = 107;
        if (limit < 102)
            return 0;
        const unsigned cores[] = {107, 106, 103, 102};
        for (unsigned api : cores) {
            if (api > limit)
                continue;
            if (index-- == 0)
                return api;
        }
        return 0;
    }
    if (!limit)
        limit = 92;
    if (selection.family == BZ && limit >= 102) {
        const unsigned cores[] = {107, 106, 103, 102};
        for (unsigned api : cores) {
            if (api > limit)
                continue;
            if (index-- == 0)
                return api;
        }
        /* 92 stays the unconditional fallback for every gated core build. */
        return index == 0 ? 92 : 0;
    }
    const unsigned adapted[] = {92, 86};
    for (unsigned api : adapted) {
        if (api > limit || (api == 86 && selection.family != GL))
            continue;
        if (index-- == 0)
            return api;
    }
    return 0;
}

inline bool candidate(Selection &selection, unsigned index)
{
    unsigned api = apiAt(selection, index);
    if (!api)
        return false;
    selection.selected_api = api;
    const char *prefix = selection.prefix;
    if (api >= 100)
        snprintf(selection.firmware, sizeof(selection.firmware), "%s-c%u.ucode", prefix, api);
    else
        snprintf(selection.firmware, sizeof(selection.firmware), "%s-%u.ucode", prefix, api);
    if (selection.family == SC) {
        /* SC/SC2 publish no external PNVM; the ucode carries no TLV 62. */
        selection.pnvm[0] = '\0';
        return true;
    }
    // GL86 retains its shipped calibration; GL92 uses the independently pinned resource.
    if (api == 92 && strcmp(prefix, "iwlwifi-gl-c0-fm-c0") == 0)
        snprintf(selection.pnvm, sizeof(selection.pnvm), "%s-92.pnvm", prefix);
    else if (api >= 100)
        // The core images were published with a different PNVM payload than
        // the shipped 92 one; keep 92 byte-identical and use a separate file.
        snprintf(selection.pnvm, sizeof(selection.pnvm), "%s-c10x.pnvm", prefix);
    else
        snprintf(selection.pnvm, sizeof(selection.pnvm), "%s.pnvm", prefix);
    return true;
}

template <typename Lookup>
inline bool compatible(unsigned api, bool mld, Lookup version, Family family = None)
{
    if (!mld)
        return false;
    const unsigned phy = version(IWX_LONG_GROUP, IWX_PHY_CONTEXT_CMD);
    const unsigned mac = version(IWX_MAC_CONF_GROUP, IWX_MLD_MAC_CONFIG_CMD);
    const unsigned link = version(IWX_MAC_CONF_GROUP, IWX_MLD_LINK_CONFIG_CMD);
    const unsigned sta = version(IWX_MAC_CONF_GROUP, IWX_MLD_STA_CONFIG_CMD);
    const unsigned sec = version(IWX_DATA_PATH_GROUP, IWX_MLD_SEC_KEY_CMD);
    const unsigned baid = version(IWX_DATA_PATH_GROUP, IWX_MLD_RX_BAID_CONFIG_CMD);
    const unsigned rlc = version(IWX_DATA_PATH_GROUP, IWX_MLD_RLC_CONFIG_CMD);
    const unsigned scd = version(IWX_DATA_PATH_GROUP, IWX_MLD_SCD_QUEUE_CONFIG_CMD);
    if (family == SC) {
        /*
         * Phase 1: c102/103/106/107 only. LINK v7 (c101/GF-100) and
         * LINK v9 (c108/c109) have no matching command layout yet.
         */
        return api >= 102 && api <= 107 &&
            phy >= 3 && phy <= 6 &&
            mac >= 2 && mac <= 4 &&
            link == 8 &&
            sta >= 1 && sta <= 3 &&
            (rlc == 2 || rlc == 3) &&
            sec == 1 && scd == 3 && baid == 2;
    }
    if (api == 86 || api == 92) {
        /* The shipped set: unchanged, command versions included. */
        return phy >= 3 && phy <= 5 &&
            mac == 2 &&
            (link == 1 || link == 2 || (api == 86 && link == IWX_FW_CMD_VER_UNKNOWN)) &&
            (sta == 1 || sta == 2 || sta == IWX_FW_CMD_VER_UNKNOWN) &&
            sec == 1 && scd == 3 && baid == 2 && rlc == 2;
    }
    if (api < 102 || api > 109)
        return false;
    /* Core 102-109: measured command versions from the ucode TLV, not the API guess. */
    return phy >= 3 && phy <= 6 &&
        mac >= 2 && mac <= 4 &&
        (link == 1 || link == 2 || link == 8) &&
        sta >= 1 && sta <= 3 &&
        (rlc == 2 || rlc == 3) &&
        sec == 1 && scd == 3 && baid == 2;
}
}
