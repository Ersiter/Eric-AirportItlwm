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
    case 0x501: type = IWL_CFG_RF_TYPE_HR1; break;
    case 0x503:
    case 0x504: type = IWL_CFG_RF_TYPE_HR2; break;
    case 0xa10: type = IWL_CFG_RF_TYPE_WH; break;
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
    case IWL_CFG_RF_TYPE_HR1:
    case IWL_CFG_RF_TYPE_HR2:
        if (selection.family != BZ || cdb)
            return false;
        rf = "hr";
        rfstep = 1;
        break;
    case IWL_CFG_RF_TYPE_WH:
        if (selection.family == GL || rfstep != 1 || cdb)
            return false;
        rf = "wh";
        break;
    case IWL_CFG_RF_TYPE_GF:
        if (selection.family == SC && mac != IWL_CFG_MAC_TYPE_SC)
            return false;
        rf = "gf";
        rfstep = 0;
        break;
    default: return false;
    }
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
    if (selection.family == GL) {
        const unsigned gl[] = {107, 92, 86};
        for (unsigned api : gl) {
            if ((!limit || api <= limit) && index-- == 0)
                return api;
        }
        return 0;
    }
    if (strcmp(selection.prefix, "iwlwifi-bz-b0-hr-b0") == 0) {
        const unsigned hr[] = {100, 93};
        for (unsigned api : hr) {
            if ((!limit || api <= limit) && index-- == 0)
                return api;
        }
        return 0;
    }
    if (strcmp(selection.prefix, "iwlwifi-sc-a0-gf-a0") == 0)
        return !index && (!limit || limit >= 100) ? 100 : 0;
    if (strcmp(selection.prefix, "iwlwifi-bz-b0-wh-b0") == 0)
        return !index && (!limit || limit >= 107) ? 107 : 0;
    if (selection.family == SC) {
        /* The remaining SC/SC2 radios use core firmware. */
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
    return !index && limit >= 92 ? 92 : 0;
}

inline unsigned fallbackApi(const Selection &selection)
{
    if (selection.family == GL && selection.selected_api == 107)
        return 92;
    if (selection.family != BZ)
        return 0;
    if (selection.selected_api == 100)
        return 93;
    if (selection.selected_api >= 102 && strcmp(selection.prefix, "iwlwifi-bz-b0-fm-c0") == 0)
        return 92;
    return 0;
}

inline bool candidate(Selection &selection, unsigned index)
{
    unsigned api = apiAt(selection, index);
    if (!api)
        return false;
    selection.selected_api = api;
    const char *prefix = selection.prefix;
    if (api >= 102)
        snprintf(selection.firmware, sizeof(selection.firmware), "%s-c%u.ucode", prefix, api);
    else
        snprintf(selection.firmware, sizeof(selection.firmware), "%s-%u.ucode", prefix, api);
    if (selection.family == SC || (selection.family == GL && api == 107) ||
        api == 100 || strcmp(prefix, "iwlwifi-bz-b0-wh-b0") == 0) {
        // These images carry PNVM in TLV 74. No independent file is published.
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
    if (family == GL && api == 107)
        return phy == 6 && mac == 4 && link == 8 && sta == 3 && rlc == 3 &&
            sec == 1 && scd == 3 && baid == 2 &&
            version(IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC) == 18;
    if (api == 100)
        return (family == BZ || family == SC) && phy == 4 && mac == 3 &&
            link == 7 && sta == 2 && rlc == 3 && sec == 1 && scd == 3 && baid == 2 &&
            version(IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC) == 17;
    if (api == 93)
        return family == BZ && phy == 4 && mac == 2 && link == 2 &&
            sta == IWX_FW_CMD_VER_UNKNOWN && rlc == 2 && sec == 1 && scd == 3 &&
            baid == 2 && version(IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC) == 17;
    if (family == SC) {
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
