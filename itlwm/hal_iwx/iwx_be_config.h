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
    char prefix[40];
    char firmware[64];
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

inline bool selectImage(Selection &selection)
{
    static const struct { const char *prefix; const char *revision; } images[] = {
        {"iwlwifi-bz-b0-fm-c0", "c107"},
        {"iwlwifi-bz-b0-gf-a0", "100"},
        {"iwlwifi-bz-b0-hr-b0", "100"},
        {"iwlwifi-bz-b0-wh-b0", "c110"},
        {"iwlwifi-gl-c0-fm-c0", "c110"},
        {"iwlwifi-sc-a0-fm-c0", "c110"},
        {"iwlwifi-sc-a0-gf-a0", "100"},
        {"iwlwifi-sc-a0-wh-b0", "c110"},
        {"iwlwifi-sc2-a0-wh-b0", "c110"},
    };
    for (const auto &image : images) {
        if (strcmp(selection.prefix, image.prefix))
            continue;
        const int n = snprintf(selection.firmware, sizeof(selection.firmware),
            "%s-%s.ucode", selection.prefix, image.revision);
        return n > 0 && (unsigned)n < sizeof(selection.firmware);
    }
    return false;
}

// Validate the wire layouts we send, independently of the firmware release.
template <typename Lookup>
inline bool compatible(Lookup version)
{
    const unsigned phy = version(IWX_LONG_GROUP, IWX_PHY_CONTEXT_CMD);
    const unsigned mac = version(IWX_MAC_CONF_GROUP, IWX_MLD_MAC_CONFIG_CMD);
    const unsigned link = version(IWX_MAC_CONF_GROUP, IWX_MLD_LINK_CONFIG_CMD);
    const unsigned sta = version(IWX_MAC_CONF_GROUP, IWX_MLD_STA_CONFIG_CMD);
    const unsigned key = version(IWX_DATA_PATH_GROUP, IWX_MLD_SEC_KEY_CMD);
    const unsigned rlc = version(IWX_DATA_PATH_GROUP, IWX_MLD_RLC_CONFIG_CMD);
    const unsigned scan = version(IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC);
    // The original MVM MLD station command is not listed in TLV 48.
    return phy >= 3 && phy <= 6 && mac >= 2 && mac <= 4 &&
        (link == 2 || (link >= 7 && link <= 9)) &&
        ((sta == IWX_FW_CMD_VER_UNKNOWN && link == 2) || (sta >= 1 && sta <= 4)) &&
        (key == 1 || key == 2) && (rlc == 2 || rlc == 3) &&
        (scan == 17 || scan == 18) &&
        version(IWX_DATA_PATH_GROUP, IWX_MLD_RX_BAID_CONFIG_CMD) == 2 &&
        version(IWX_DATA_PATH_GROUP, IWX_MLD_SCD_QUEUE_CONFIG_CMD) == 3;
}
}
