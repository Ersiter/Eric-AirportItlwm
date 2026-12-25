// Copyright and license notices are in ItlIwxInternal.hpp.

#include "ItlIwxInternal.hpp"

const struct iwx_rate iwx_rates[] = {
    /* Legacy */        /* HT */
    {   2,    IWX_RATE_1M_PLCP,    IWX_RATE_HT_SISO_MCS_INV_PLCP  },
    {   4,    IWX_RATE_2M_PLCP,    IWX_RATE_HT_SISO_MCS_INV_PLCP },
    {  11,    IWX_RATE_5M_PLCP,    IWX_RATE_HT_SISO_MCS_INV_PLCP  },
    {  22,    IWX_RATE_11M_PLCP,    IWX_RATE_HT_SISO_MCS_INV_PLCP },
    {  12,    IWX_RATE_6M_PLCP,    IWX_RATE_HT_SISO_MCS_0_PLCP },
    {  18,    IWX_RATE_9M_PLCP,    IWX_RATE_HT_SISO_MCS_INV_PLCP  },
    {  24,    IWX_RATE_12M_PLCP,    IWX_RATE_HT_SISO_MCS_1_PLCP },
    {  26,    IWX_RATE_12M_PLCP,    IWX_RATE_HT_MIMO2_MCS_8_PLCP },
    {  36,    IWX_RATE_18M_PLCP,    IWX_RATE_HT_SISO_MCS_2_PLCP },
    {  48,    IWX_RATE_24M_PLCP,    IWX_RATE_HT_SISO_MCS_3_PLCP },
    {  52,    IWX_RATE_24M_PLCP,    IWX_RATE_HT_MIMO2_MCS_9_PLCP },
    {  72,    IWX_RATE_36M_PLCP,    IWX_RATE_HT_SISO_MCS_4_PLCP },
    {  78,    IWX_RATE_36M_PLCP,    IWX_RATE_HT_MIMO2_MCS_10_PLCP },
    {  96,    IWX_RATE_48M_PLCP,    IWX_RATE_HT_SISO_MCS_5_PLCP },
    { 104,    IWX_RATE_48M_PLCP,    IWX_RATE_HT_MIMO2_MCS_11_PLCP },
    { 108,    IWX_RATE_54M_PLCP,    IWX_RATE_HT_SISO_MCS_6_PLCP },
    { 128,    IWX_RATE_54M_PLCP,    IWX_RATE_HT_SISO_MCS_7_PLCP },
    { 156,    IWX_RATE_54M_PLCP,    IWX_RATE_HT_MIMO2_MCS_12_PLCP },
    { 208,    IWX_RATE_54M_PLCP,    IWX_RATE_HT_MIMO2_MCS_13_PLCP },
    { 234,    IWX_RATE_54M_PLCP,    IWX_RATE_HT_MIMO2_MCS_14_PLCP },
    { 260,    IWX_RATE_54M_PLCP,    IWX_RATE_HT_MIMO2_MCS_15_PLCP },
};
#define IWX_RIDX_MAX    (nitems(iwx_rates)-1)

/* Convert an MCS index into an iwx_rates[] index. */
const int iwx_mcs2ridx[] = {
    IWX_RATE_MCS_0_INDEX,
    IWX_RATE_MCS_1_INDEX,
    IWX_RATE_MCS_2_INDEX,
    IWX_RATE_MCS_3_INDEX,
    IWX_RATE_MCS_4_INDEX,
    IWX_RATE_MCS_5_INDEX,
    IWX_RATE_MCS_6_INDEX,
    IWX_RATE_MCS_7_INDEX,
    IWX_RATE_MCS_8_INDEX,
    IWX_RATE_MCS_9_INDEX,
    IWX_RATE_MCS_10_INDEX,
    IWX_RATE_MCS_11_INDEX,
    IWX_RATE_MCS_12_INDEX,
    IWX_RATE_MCS_13_INDEX,
    IWX_RATE_MCS_14_INDEX,
    IWX_RATE_MCS_15_INDEX,
};
#define IWX_LAST_HE_RATE IWX_RATE_MCS_11_INDEX
#define IWL_RATE_COUNT IWX_LAST_HE_RATE
#define IWX_MAX_MCS_DISPLAY_SIZE    12

#define IWL_RATE_60M_PLCP 3

enum {
    IWX_RATE_INVM_INDEX = IWX_RATE_COUNT,
    IWX_RATE_INVALID = IWX_RATE_COUNT,
};

struct iwx_rate_mcs_info {
    char    mbps[IWX_MAX_MCS_DISPLAY_SIZE];
    char    mcs[IWX_MAX_MCS_DISPLAY_SIZE];
};

/* mbps, mcs */
static const struct iwx_rate_mcs_info iwx_rate_mcs[IWX_RATE_COUNT] = {
    {  "1", "BPSK DSSS"},
    {  "2", "QPSK DSSS"},
    {"5.5", "BPSK CCK"},
    { "11", "QPSK CCK"},
    {  "6", "BPSK 1/2"},
    {  "9", "BPSK 1/2"},
    { "12", "QPSK 1/2"},
    { "18", "QPSK 3/4"},
    { "24", "16QAM 1/2"},
    { "36", "16QAM 3/4"},
    { "48", "64QAM 2/3"},
    { "54", "64QAM 3/4"},
    { "60", "64QAM 5/6"},
};

#define IWX_MCS_INDEX_PER_STREAM    (8)

static const char *iwx_rs_pretty_ant(u8 ant)
{
    static const char * const ant_name[] = {
        [IWX_ANT_NONE] = "None",
        [IWX_ANT_A]    = "A",
        [IWX_ANT_B]    = "B",
        [IWX_ANT_AB]   = "AB",
    };

    if (ant > ARRAY_SIZE(ant_name))
        return "UNKNOWN";

    return ant_name[ant];
}

static const char *iwx_rs_pretty_bw(u8 bw)
{
    static const char * const pretty_bw[] = {
        "20Mhz",
        "40Mhz",
        "80Mhz",
        "160 Mhz",
        "320Mhz",
    };

    if (bw > ARRAY_SIZE(pretty_bw))
        return "UNKNOWN";

    return pretty_bw[bw];
}

static uint8_t iwx_rs_extract_rate(uint32_t rate_n_flags)
{
    /* also works for HT because bits 7:6 are zero there */
    return (uint8_t)(rate_n_flags & IWX_RATE_LEGACY_RATE_MSK_V1);
}

static int iwx_hwrate_to_plcp_idx(uint32_t rate_n_flags)
{
    int idx = 0;

    if (rate_n_flags & IWX_RATE_MCS_HT_MSK_V1) {
        idx = rate_n_flags & IWX_RATE_HT_MCS_RATE_CODE_MSK_V1;
        idx += IWX_RATE_MCS_0_INDEX;

        /* skip 9M not supported in HT*/
        if (idx >= IWX_RATE_9M_INDEX)
            idx += 1;
        if ((idx >= IWX_FIRST_HT_RATE) && (idx <= IWX_LAST_HT_RATE))
            return idx;
    } else if (rate_n_flags & IWX_RATE_MCS_VHT_MSK_V1 ||
           rate_n_flags & IWX_RATE_MCS_HE_MSK_V1) {
        idx = rate_n_flags & IWX_RATE_VHT_MCS_RATE_CODE_MSK;
        idx += IWX_RATE_MCS_0_INDEX;

        /* skip 9M not supported in VHT*/
        if (idx >= IWX_RATE_9M_INDEX)
            idx++;
        if ((idx >= IWX_FIRST_VHT_RATE) && (idx <= IWX_LAST_VHT_RATE))
            return idx;
        if ((rate_n_flags & IWX_RATE_MCS_HE_MSK_V1) &&
            (idx <= IWX_LAST_HE_RATE))
            return idx;
    } else {
        /* legacy rate format, search for match in table */

        uint8_t legacy_rate = iwx_rs_extract_rate(rate_n_flags);
        for (idx = 0; idx < ARRAY_SIZE(iwx_rates); idx++)
            if (iwx_rates[idx].plcp == legacy_rate)
                return idx;
    }

    return IWX_RATE_INVALID;
}

static int iwx_rs_pretty_print_rate_v1(char *buf, int bufsz, const u32 rate)
{
    char *type;
    uint8_t mcs = 0, nss = 0;
    uint8_t ant = (rate & IWX_RATE_MCS_ANT_AB_MSK) >> IWX_RATE_MCS_ANT_POS;
    uint32_t bw = (rate & IWX_RATE_MCS_CHAN_WIDTH_MSK_V1) >>
        IWX_RATE_MCS_CHAN_WIDTH_POS;

    if (!(rate & IWX_RATE_MCS_HT_MSK_V1) &&
        !(rate & IWX_RATE_MCS_VHT_MSK_V1) &&
        !(rate & IWX_RATE_MCS_HE_MSK_V1)) {
        int index = iwx_hwrate_to_plcp_idx(rate);

        return snprintf(buf, bufsz, "Legacy | ANT: %s Rate: %s Mbps",
                 iwx_rs_pretty_ant(ant),
                 index == IWX_RATE_INVALID ? "BAD" :
                 iwx_rate_mcs[index].mbps);
    }

    if (rate & IWX_RATE_MCS_VHT_MSK_V1) {
        type = "VHT";
        mcs = rate & IWX_RATE_VHT_MCS_RATE_CODE_MSK;
        nss = ((rate & IWX_RATE_VHT_MCS_NSS_MSK)
               >> IWX_RATE_VHT_MCS_NSS_POS) + 1;
    } else if (rate & IWX_RATE_MCS_HT_MSK_V1) {
        type = "HT";
        mcs = rate & IWX_RATE_HT_MCS_INDEX_MSK_V1;
        nss = ((rate & IWX_RATE_HT_MCS_NSS_MSK_V1)
               >> IWX_RATE_HT_MCS_NSS_POS_V1) + 1;
    } else if (rate & IWX_RATE_MCS_HE_MSK_V1) {
        type = "HE";
        mcs = rate & IWX_RATE_VHT_MCS_RATE_CODE_MSK;
        nss = ((rate & IWX_RATE_VHT_MCS_NSS_MSK)
               >> IWX_RATE_VHT_MCS_NSS_POS) + 1;
    } else {
        type = "Unknown"; /* shouldn't happen */
    }

    return snprintf(buf, bufsz,
             "0x%x: %s | ANT: %s BW: %s MCS: %d NSS: %d %s%s%s%s%s",
             rate, type, iwx_rs_pretty_ant(ant), iwx_rs_pretty_bw(bw), mcs, nss,
             (rate & IWX_RATE_MCS_SGI_MSK_V1) ? "SGI " : "NGI ",
             (rate & IWX_RATE_MCS_STBC_MSK) ? "STBC " : "",
             (rate & IWX_RATE_MCS_LDPC_MSK_V1) ? "LDPC " : "",
             (rate & IWX_RATE_HE_DUAL_CARRIER_MODE_MSK) ? "DCM " : "",
             (rate & IWX_RATE_MCS_BF_MSK) ? "BF " : "");
}

static bool iwx_he_is_sgi(u32 rate_n_flags)
{
    u32 type = rate_n_flags & IWX_RATE_MCS_HE_TYPE_MSK;
    u32 ltf_gi = rate_n_flags & IWX_RATE_MCS_HE_GI_LTF_MSK;

    if (type == IWX_RATE_MCS_HE_TYPE_SU ||
        type == IWX_RATE_MCS_HE_TYPE_EXT_SU)
        return ltf_gi == IWX_RATE_MCS_HE_SU_4_LTF_08_GI;
    return false;
}

static int iwx_rs_pretty_print_rate(char *buf, int bufsz, const uint32_t rate)
{
    char *type;
    u8 mcs = 0, nss = 0;
    u8 ant = (rate & IWX_RATE_MCS_ANT_AB_MSK) >> IWX_RATE_MCS_ANT_POS;
    u32 bw = (rate & IWX_RATE_MCS_CHAN_WIDTH_MSK) >>
        IWX_RATE_MCS_CHAN_WIDTH_POS;
    u32 format = rate & IWX_RATE_MCS_MOD_TYPE_MSK;
    bool sgi;

    if (format == IWX_RATE_MCS_CCK_MSK ||
        format == IWX_RATE_MCS_LEGACY_OFDM_MSK) {
        int legacy_rate = rate & IWX_RATE_LEGACY_RATE_MSK;
        int index = format == IWX_RATE_MCS_CCK_MSK ?
            legacy_rate :
            legacy_rate + IWX_FIRST_OFDM_RATE;

        return snprintf(buf, bufsz, "Legacy | ANT: %s Rate: %s Mbps",
                 iwx_rs_pretty_ant(ant),
                 index == IWX_RATE_INVALID ? "BAD" :
                 iwx_rate_mcs[index].mbps);
    }

    if (format ==  IWX_RATE_MCS_VHT_MSK)
        type = "VHT";
    else if (format == IWX_RATE_MCS_HT_MSK)
        type = "HT";
    else if (format == IWX_RATE_MCS_HE_MSK)
        type = "HE";
    else if (format == IWX_RATE_MCS_EHT_MSK)
        type = "EHT";
    else
        type = "Unknown"; /* shouldn't happen */

    mcs = format == IWX_RATE_MCS_HT_MSK ?
        IWX_RATE_HT_MCS_INDEX(rate) :
        rate & IWX_RATE_MCS_CODE_MSK;
    nss = ((rate & IWX_RATE_MCS_NSS_MSK)
           >> IWX_RATE_MCS_NSS_POS) + 1;
    sgi = format == IWX_RATE_MCS_HE_MSK ?
        iwx_he_is_sgi(rate) :
        rate & IWX_RATE_MCS_SGI_MSK;

    return snprintf(buf, bufsz,
             "0x%x: %s | ANT: %s BW: %s MCS: %d NSS: %d %s%s%s%s%s",
             rate, type, iwx_rs_pretty_ant(ant), iwx_rs_pretty_bw(bw), mcs, nss,
             (sgi) ? "SGI " : "NGI ",
             (rate & IWX_RATE_MCS_STBC_MSK) ? "STBC " : "",
             (rate & IWX_RATE_MCS_LDPC_MSK) ? "LDPC " : "",
             (rate & IWX_RATE_HE_DUAL_CARRIER_MODE_MSK) ? "DCM " : "",
             (rate & IWX_RATE_MCS_BF_MSK) ? "BF " : "");
}

uint8_t ItlIwx::
iwx_ridx2rate(struct ieee80211_rateset *rs, int ridx)
{
    int i;
    uint8_t rval;

    for (i = 0; i < rs->rs_nrates; i++) {
        rval = (rs->rs_rates[i] & IEEE80211_RATE_VAL);
        if (rval == iwx_rates[ridx].rate)
            return rs->rs_rates[i];
    }

    return 0;
}

int ItlIwx::
iwx_rval2ridx(int rval)
{
    int ridx;

    for (ridx = 0; ridx < nitems(iwx_rates); ridx++) {
        if (iwx_rates[ridx].plcp == IWX_RATE_INVM_PLCP)
            continue;
        if (rval == iwx_rates[ridx].rate)
            break;
    }

    return ridx;
}

int ItlIwx::
iwx_rate2idx(int rate)
{
    const struct ieee80211_rateset *rs = &ieee80211_std_rateset_11a;
    int idx;

    for (idx = 0; idx < rs->rs_nrates; idx++) {
        if (rs->rs_rates[idx] == rate)
            return idx;
    }

    return 0;
}

void ItlIwx::
iwx_ack_rates(struct iwx_softc *sc, struct iwx_node *in, int *cck_rates,
              int *ofdm_rates)
{
    struct ieee80211_node *ni = &in->in_ni;
    struct ieee80211_rateset *rs = &ni->ni_rates;
    int lowest_present_ofdm = -1;
    int lowest_present_cck = -1;
    uint8_t cck = 0;
    uint8_t ofdm = 0;
    int i;

    if (ni->ni_chan == IEEE80211_CHAN_ANYC ||
        IEEE80211_IS_CHAN_2GHZ(ni->ni_chan)) {
        for (i = IWX_FIRST_CCK_RATE; i < IWX_FIRST_OFDM_RATE; i++) {
            if ((iwx_ridx2rate(rs, i) & IEEE80211_RATE_BASIC) == 0)
                continue;
            cck |= (1 << i);
            if (lowest_present_cck == -1 || lowest_present_cck > i)
                lowest_present_cck = i;
        }
    }
    for (i = IWX_FIRST_OFDM_RATE; i <= IWX_LAST_NON_HT_RATE; i++) {
        if ((iwx_ridx2rate(rs, i) & IEEE80211_RATE_BASIC) == 0)
            continue;
        ofdm |= (1 << (i - IWX_FIRST_OFDM_RATE));
        if (lowest_present_ofdm == -1 || lowest_present_ofdm > i)
            lowest_present_ofdm = i;
    }

    /*
     * Now we've got the basic rates as bitmaps in the ofdm and cck
     * variables. This isn't sufficient though, as there might not
     * be all the right rates in the bitmap. E.g. if the only basic
     * rates are 5.5 Mbps and 11 Mbps, we still need to add 1 Mbps
     * and 6 Mbps because the 802.11-2007 standard says in 9.6:
     *
     *    [...] a STA responding to a received frame shall transmit
     *    its Control Response frame [...] at the highest rate in the
     *    BSSBasicRateSet parameter that is less than or equal to the
     *    rate of the immediately previous frame in the frame exchange
     *    sequence ([...]) and that is of the same modulation class
     *    ([...]) as the received frame. If no rate contained in the
     *    BSSBasicRateSet parameter meets these conditions, then the
     *    control frame sent in response to a received frame shall be
     *    transmitted at the highest mandatory rate of the PHY that is
     *    less than or equal to the rate of the received frame, and
     *    that is of the same modulation class as the received frame.
     *
     * As a consequence, we need to add all mandatory rates that are
     * lower than all of the basic rates to these bitmaps.
     */

    if (IWX_RATE_24M_INDEX < lowest_present_ofdm)
        ofdm |= IWX_RATE_BIT_MSK(24) >> IWX_FIRST_OFDM_RATE;
    if (IWX_RATE_12M_INDEX < lowest_present_ofdm)
        ofdm |= IWX_RATE_BIT_MSK(12) >> IWX_FIRST_OFDM_RATE;
    /* 6M already there or needed so always add */
    ofdm |= IWX_RATE_BIT_MSK(6) >> IWX_FIRST_OFDM_RATE;

    /*
     * CCK is a bit more complex with DSSS vs. HR/DSSS vs. ERP.
     * Note, however:
     *  - if no CCK rates are basic, it must be ERP since there must
     *    be some basic rates at all, so they're OFDM => ERP PHY
     *    (or we're in 5 GHz, and the cck bitmap will never be used)
     *  - if 11M is a basic rate, it must be ERP as well, so add 5.5M
     *  - if 5.5M is basic, 1M and 2M are mandatory
     *  - if 2M is basic, 1M is mandatory
     *  - if 1M is basic, that's the only valid ACK rate.
     * As a consequence, it's not as complicated as it sounds, just add
     * any lower rates to the ACK rate bitmap.
     */
    if (IWX_RATE_11M_INDEX < lowest_present_cck)
        cck |= IWX_RATE_BIT_MSK(11) >> IWX_FIRST_CCK_RATE;
    if (IWX_RATE_5M_INDEX < lowest_present_cck)
        cck |= IWX_RATE_BIT_MSK(5) >> IWX_FIRST_CCK_RATE;
    if (IWX_RATE_2M_INDEX < lowest_present_cck)
        cck |= IWX_RATE_BIT_MSK(2) >> IWX_FIRST_CCK_RATE;
    /* 1M already there or needed so always add */
    cck |= IWX_RATE_BIT_MSK(1) >> IWX_FIRST_CCK_RATE;

    *cck_rates = cck;
    *ofdm_rates = ofdm;
}

uint8_t iwx_mvm_mac80211_ac_to_ucode_ac(enum ieee80211_edca_ac ac)
{
   static const uint8_t mac80211_ac_to_ucode_ac[] = {
       IWX_AC_BE,
       IWX_AC_BK,
       IWX_AC_VI,
       IWX_AC_VO
   };

   return mac80211_ac_to_ucode_ac[ac];
}

int ItlIwx::
iwx_rs_rval2idx(uint8_t rval)
{
   /* Firmware expects indices which match our 11g rate set. */
   const struct ieee80211_rateset *rs = &ieee80211_std_rateset_11g;
   int i;

   for (i = 0; i < rs->rs_nrates; i++) {
       if ((rs->rs_rates[i] & IEEE80211_RATE_VAL) == rval)
           return i;
   }

   return -1;
}

uint16_t ItlIwx::
iwx_rs_ht_rates(struct iwx_softc *sc, struct ieee80211_node *ni, int rsidx)
{
   struct ieee80211com *ic = &sc->sc_ic;
   const struct ieee80211_ht_rateset *rs;
   uint16_t htrates = 0;
   int mcs;

   rs = &ieee80211_std_ratesets_11n[rsidx];
   for (mcs = rs->min_mcs; mcs <= rs->max_mcs; mcs++) {
       if (!isset(ni->ni_rxmcs, mcs) ||
           !isset(ic->ic_sup_mcs, mcs))
           continue;
       htrates |= (1 << (mcs - rs->min_mcs));
   }

   return htrates;
}

static uint8_t iwx_rs_fw_bw_from_sta_bw(uint8_t bw)
{
    uint8_t fw_bw;
    switch (bw) {
        case IEEE80211_CHAN_WIDTH_20:
            fw_bw = IWX_TLC_MNG_CH_WIDTH_20MHZ;
            break;
        case IEEE80211_CHAN_WIDTH_40:
            fw_bw = IWX_TLC_MNG_CH_WIDTH_40MHZ;
            break;
        case IEEE80211_CHAN_WIDTH_80:
            fw_bw = IWX_TLC_MNG_CH_WIDTH_80MHZ;
            break;
        case IEEE80211_CHAN_WIDTH_80P80:
        case IEEE80211_CHAN_WIDTH_160:
            fw_bw = IWX_TLC_MNG_CH_WIDTH_160MHZ;
            break;
        case IEEE80211_CHAN_WIDTH_320:
            fw_bw = IWX_TLC_MNG_CH_WIDTH_320MHZ;
            break;
        default:
            fw_bw = IWX_TLC_MNG_CH_WIDTH_20MHZ;
            break;
    }
    return fw_bw;
}

uint16_t ItlIwx::
iwx_rs_fw_get_config_flags(struct iwx_softc *sc, struct ieee80211_node *ni)
{
    struct ieee80211com *ic = &sc->sc_ic;
    uint16_t flags = 0;

    if (ic->ic_state < IEEE80211_S_ASSOC) {
        return flags;
    }

    if (iwx_num_of_ant(iwx_fw_valid_tx_ant(sc)) > 1) {
        if (ni->ni_flags & IEEE80211_NODE_HE) {
            if (ni->ni_he_cap_elem.phy_cap_info[2] & IEEE80211_HE_PHY_CAP2_STBC_RX_UNDER_80MHZ)
                flags |= IWX_TLC_MNG_CFG_FLAGS_STBC_MSK;
        } else if (ni->ni_vhtcaps & IEEE80211_VHTCAP_RXSTBC_MASK)
            flags |= IWX_TLC_MNG_CFG_FLAGS_STBC_MSK;
        else if (ni->ni_htcaps & IEEE80211_HTCAP_RXSTBC_MASK)
            flags |= IWX_TLC_MNG_CFG_FLAGS_STBC_MSK;
    }

    if (((ni->ni_htcaps & IEEE80211_HTCAP_LDPC) ||
         ((ic->ic_flags & IEEE80211_F_VHTON) && (ni->ni_vhtcaps & IEEE80211_VHTCAP_RXLDPC))))
        flags |= IWX_TLC_MNG_CFG_FLAGS_LDPC_MSK;

    /* consider LDPC support in case of HE */
    if ((ni->ni_flags & IEEE80211_NODE_HE) &&
        (ni->ni_he_cap_elem.phy_cap_info[1] &
        IEEE80211_HE_PHY_CAP1_LDPC_CODING_IN_PAYLOAD))
        flags |= IWX_TLC_MNG_CFG_FLAGS_LDPC_MSK;

    if ((ni->ni_flags & IEEE80211_NODE_HE) &&
        !(ni->ni_he_cap_elem.phy_cap_info[1] &
         IEEE80211_HE_PHY_CAP1_LDPC_CODING_IN_PAYLOAD))
        flags &= ~IWX_TLC_MNG_CFG_FLAGS_LDPC_MSK;

    if ((ni->ni_flags & IEEE80211_NODE_HE) &&
        (ic->ic_he_cap_elem.phy_cap_info[3] & IEEE80211_HE_PHY_CAP3_DCM_MAX_CONST_TX_MASK) &&
        (ni->ni_he_cap_elem.phy_cap_info[3] &
         IEEE80211_HE_PHY_CAP3_DCM_MAX_CONST_RX_MASK))
        flags |= IWX_TLC_MNG_CFG_FLAGS_HE_DCM_NSS_1_MSK;

    return flags;
}

static
int rs_fw_vht_highest_rx_mcs_index(struct ieee80211_node *ni,
                   int nss)
{
    uint16_t rx_mcs = le16toh(ni->ni_vht_mcsinfo.rx_mcs_map) &
        (0x3 << (2 * (nss - 1)));
    rx_mcs >>= (2 * (nss - 1));

    switch (rx_mcs) {
    case IEEE80211_VHT_MCS_SUPPORT_0_7:
        return IWX_TLC_MNG_HT_RATE_MCS7;
    case IEEE80211_VHT_MCS_SUPPORT_0_8:
        return IWX_TLC_MNG_HT_RATE_MCS8;
    case IEEE80211_VHT_MCS_SUPPORT_0_9:
        return IWX_TLC_MNG_HT_RATE_MCS9;
    default:
        WARN_ON_ONCE(1);
        break;
    }

    return 0;
}

static void
iwx_rs_fw_vht_set_enabled_rates(struct iwx_softc *sc,
                struct ieee80211_node *ni,
                struct iwx_tlc_config_cmd_v4 *cmd)
{
    uint16_t supp;
    int i, highest_mcs;

    for (i = 0; i < IWX_TLC_NSS_MAX && i < ni->ni_rx_nss; i++) {
        highest_mcs = rs_fw_vht_highest_rx_mcs_index(ni, i + 1);
        if (!highest_mcs)
            continue;

        supp = (1 << (highest_mcs + 1)) - 1;
        if (ni->ni_chw == IEEE80211_CHAN_WIDTH_20)
            supp &= ~(1 << IWX_TLC_MNG_HT_RATE_MCS9);

        cmd->ht_rates[i][IWX_TLC_MCS_PER_BW_80] = htole16(supp);
        if (ni->ni_chw == IEEE80211_CHAN_WIDTH_80P80 || ni->ni_chw == IEEE80211_CHAN_WIDTH_160)
            cmd->ht_rates[i][1] = cmd->ht_rates[i][0];
    }
}

static uint16_t rs_fw_he_ieee80211_mcs_to_rs_mcs(uint16_t mcs)
{
    switch (mcs) {
    case IEEE80211_HE_MCS_SUPPORT_0_7:
        return BIT(IWX_TLC_MNG_HT_RATE_MCS7 + 1) - 1;
    case IEEE80211_HE_MCS_SUPPORT_0_9:
        return BIT(IWX_TLC_MNG_HT_RATE_MCS9 + 1) - 1;
    case IEEE80211_HE_MCS_SUPPORT_0_11:
        return BIT(IWX_TLC_MNG_HT_RATE_MCS11 + 1) - 1;
    case IEEE80211_HE_MCS_NOT_SUPPORTED:
        return 0;
    }

    XYLogE("invalid HE MCS %d\n", mcs);
    return 0;
}

static uint8_t iwx_rs_fw_set_active_chains(uint8_t chains)
{
    uint8_t fw_chains = 0;

    if (chains & IWX_ANT_A)
        fw_chains |= IWX_TLC_MNG_CHAIN_A_MSK;
    if (chains & IWX_ANT_B)
        fw_chains |= IWX_TLC_MNG_CHAIN_B_MSK;

    return fw_chains;
}

static void
iwx_rs_fw_he_set_enabled_rates(struct iwx_softc *sc,
    struct ieee80211_node *ni, struct iwx_tlc_config_cmd_v4 *cmd)
{
    struct ieee80211com *ic = &sc->sc_ic;
    uint16_t maps[2] = {
        ieee80211_he_mcs_intersection(le16toh(ni->ni_he_mcs_nss_supp.rx_mcs_80),
            le16toh(ic->ic_he_mcs_nss_supp.tx_mcs_80)),
        ieee80211_he_mcs_intersection(le16toh(ni->ni_he_mcs_nss_supp.rx_mcs_160),
            le16toh(ic->ic_he_mcs_nss_supp.tx_mcs_160))
    };
    if (ni->ni_chw != IEEE80211_CHAN_WIDTH_160)
        maps[IWX_TLC_MCS_PER_BW_160] = 0xffff;
    bool ldpc = ni->ni_he_cap_elem.phy_cap_info[1] & IEEE80211_HE_PHY_CAP1_LDPC_CODING_IN_PAYLOAD;
    for (unsigned ss = 0; ss < IWX_TLC_NSS_MAX; ss++) {
        for (unsigned bw = 0; bw < 2; bw++) {
            uint16_t mask = ss < ni->ni_rx_nss ?
                rs_fw_he_ieee80211_mcs_to_rs_mcs((maps[bw] >> (2 * ss)) & 3) : 0;
            if (!ldpc)
                mask &= 0x03ff; /* HE MCS10/11 requires LDPC. */
            cmd->ht_rates[ss][bw] = htole16(mask);
        }
    }
}

static uint8_t
iwx_eht_peer_mcs_nss(const struct ieee80211_node *ni, unsigned int bw,
    unsigned int group)
{
    unsigned int offset;

    if (ni->ni_eht_mcs_nss_len == 4) {
        if (bw != IWX_TLC_MCS_PER_BW_80)
            return 0;
        offset = group;
    } else {
        if (ni->ni_eht_mcs_nss_len < (bw + 1) * 3)
            return 0;
        offset = bw * 3 + (group < 2 ? 0 : group - 1);
    }
    return ni->ni_eht_mcs_nss[offset];
}

static uint8_t
iwx_eht_local_mcs_nss(const struct ieee80211com *ic, unsigned int bw,
    unsigned int group)
{
    const uint8_t *mcs = (const uint8_t *)&ic->ic_eht_mcs_nss_supp;
    unsigned int offset = bw * 3 + (group < 2 ? 0 : group - 1);

    return mcs[offset];
}

static bool
iwx_rs_fw_eht_set_enabled_rates(const struct ieee80211com *ic,
    const struct ieee80211_node *ni, struct iwx_tlc_config_cmd_v6 *cmd)
{
    static const uint32_t eht_mcs_mask_80[] = {
        0x00ff, 0x0300, 0x0c00, 0x3000
    };
    static const uint32_t eht_mcs_mask_wide[] = {
        0x03ff, 0x0c00, 0x3000
    };
    unsigned int max_bw = MIN(cmd->max_ch_width,
        IWX_TLC_MNG_CH_WIDTH_320MHZ);
    unsigned int last_bw = max_bw > IWX_TLC_MNG_CH_WIDTH_80MHZ ?
        max_bw - IWX_TLC_MNG_CH_WIDTH_80MHZ : IWX_TLC_MCS_PER_BW_80;
    bool supported = false;

    for (unsigned int bw = IWX_TLC_MCS_PER_BW_80; bw <= last_bw; bw++) {
        unsigned int groups = bw == IWX_TLC_MCS_PER_BW_80 ? 4 : 3;
        for (unsigned int group = 0; group < groups; group++) {
            unsigned int mcs_group = bw == IWX_TLC_MCS_PER_BW_80 ?
                group : (group == 0 ? 0 : group + 1);
            uint8_t peer = iwx_eht_peer_mcs_nss(ni, bw, mcs_group);
            uint8_t local = iwx_eht_local_mcs_nss(ic, bw, mcs_group);
            unsigned int rx_nss = peer & 0x0f;
            unsigned int tx_nss = (local >> 4) & 0x0f;
            unsigned int max_nss = MIN(MIN(rx_nss, tx_nss), ni->ni_rx_nss);
            uint32_t mask = bw == IWX_TLC_MCS_PER_BW_80 ?
                eht_mcs_mask_80[group] : eht_mcs_mask_wide[group];

            if (max_nss >= 1) {
                cmd->ht_rates[IWX_TLC_NSS_1][bw] |= htole32(mask);
                supported = true;
            }
            if (max_nss >= 2)
                cmd->ht_rates[IWX_TLC_NSS_2][bw] |= htole32(mask);
        }
    }
    return supported;
}

static uint8_t
iwx_he_ppe_value(const uint8_t *ppe, unsigned bit)
{
    unsigned value = ppe[bit / 8] >> (bit % 8);
    if (bit % 8 > 5)
        value |= unsigned(ppe[bit / 8 + 1]) << (8 - bit % 8);
    return value & 7;
}

static void
iwx_build_he_sta(const struct ieee80211_node *ni, struct iwx_he_sta_context_cmd *cmd)
{
    memset(cmd, 0, sizeof(*cmd));
    cmd->sta_id = IWX_STATION_ID;
    cmd->tid_limit = 1; /* single TID aggregation */
    uint32_t flags = IWX_HE_NIC_NOT_ACK_ENABLED;
    uint32_t op = ni->ni_he_oper_params;
    cmd->bss_color = (op >> 24) & 0x3f;
    if (op & IEEE80211_HE_OPERATION_BSS_COLOR_DISABLED)
        flags |= IWX_HE_BSS_COLOR_DIS;
    if (op & IEEE80211_HE_OPERATION_PARTIAL_BSS_COLOR)
        flags |= IWX_HE_PARTIAL_BSS_COLOR;
    cmd->htc_trig_based_pkt_ext = op & 7;
    cmd->frame_time_rts_th = htole16((op >> 4) & 0x3ff);
    const uint8_t *mac = ni->ni_he_cap_elem.mac_cap_info;
    uint32_t htc = (mac[0] & IEEE80211_HE_MAC_CAP0_HTC_HE) ? 1 : 0;
    if (mac[2] & IEEE80211_HE_MAC_CAP2_BSR) htc |= 1U << 4;
    if (mac[3] & IEEE80211_HE_MAC_CAP3_OMI_CONTROL) htc |= 1U << 5;
    if (mac[4] & IEEE80211_HE_MAC_CAP4_BQR) htc |= 1U << 6;
    cmd->htc_flags = htole32(htc);
    if (mac[2] & IEEE80211_HE_MAC_CAP2_32BIT_BA_BITMAP) flags |= IWX_HE_32BIT_BA_BITMAP;
    if (mac[2] & IEEE80211_HE_MAC_CAP2_ACK_EN) flags |= IWX_HE_ACK_ENABLED;
    memset(cmd->pkt_ext, 7, sizeof(cmd->pkt_ext));
    if (ni->ni_he_cap_elem.phy_cap_info[6] & IEEE80211_HE_PHY_CAP6_PPE_THRESHOLD_PRESENT) {
        unsigned nss = (ni->ni_ppe_thres[0] & 7) + 1;
        unsigned mask = (ni->ni_ppe_thres[0] >> 3) & 15;
        unsigned bit = 7;
        for (unsigned ss = 0; ss < nss && ss < 2; ss++) {
            for (unsigned bw = 0; bw < 4; bw++) {
                if (!(mask & (1U << bw))) continue;
                cmd->pkt_ext[ss][bw][1] = iwx_he_ppe_value(ni->ni_ppe_thres, bit);
                cmd->pkt_ext[ss][bw][0] = iwx_he_ppe_value(ni->ni_ppe_thres, bit + 3);
                bit += 6;
            }
        }
        flags |= IWX_HE_PACKET_EXT;
    } else {
        unsigned padding = (ni->ni_he_cap_elem.phy_cap_info[9] >> 6) & 3;
        if (padding != 3) {
            for (unsigned ss = 0; ss < 2; ss++)
                for (unsigned bw = 0; bw < 4; bw++) {
                    cmd->pkt_ext[ss][bw][0] = padding == 1 ? 0 : 7;
                    cmd->pkt_ext[ss][bw][1] = padding == 2 ? 0 : 7;
                }
            flags |= IWX_HE_PACKET_EXT;
        }
    }
    if (ni->ni_flags & IEEE80211_NODE_HE_MU_EDCA) {
        flags |= IWX_HE_MU_EDCA_CW;
        for (unsigned ac = 0; ac < 4; ac++) {
            const uint8_t *rec = ni->ni_he_mu_edca + 1 + 3 * ac;
            unsigned fw_ac = iwx_mvm_mac80211_ac_to_ucode_ac((enum ieee80211_edca_ac)ac);
            cmd->trig_based_txf[fw_ac].cwmin = htole16(rec[1] & 15);
            cmd->trig_based_txf[fw_ac].cwmax = htole16(rec[1] >> 4);
            cmd->trig_based_txf[fw_ac].aifsn = htole16(rec[0] & 15);
            cmd->trig_based_txf[fw_ac].mu_time = htole16(rec[2]);
        }
    }
    cmd->flags = htole32(flags);
}

int ItlIwx::
iwx_config_he_sta(struct iwx_softc *sc, struct ieee80211_node *ni)
{
    if (!(ni->ni_flags & IEEE80211_NODE_HE))
        return 0;
    if ((ni->ni_flags & (IEEE80211_NODE_HECAP | IEEE80211_NODE_HEOP)) !=
        (IEEE80211_NODE_HECAP | IEEE80211_NODE_HEOP))
        return EINVAL;
    struct iwx_he_sta_context_cmd cmd;
    static_assert(sizeof(cmd) == 88, "HE context v2 ABI");
    static_assert(__offsetof(struct iwx_he_sta_context_cmd, max_bssid_indicator) == 80, "HE context v1 ABI");
    uint8_t ver = iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IWX_STA_HE_CTXT_CMD);
    if (ver != 1 && ver != 2)
        return EOPNOTSUPP;
    iwx_build_he_sta(ni, &cmd);
    int err = iwx_send_cmd_pdu(sc, iwx_cmd_id(IWX_STA_HE_CTXT_CMD, IWX_DATA_PATH_GROUP, 0),
        0, ver == 1 ? 80 : sizeof(cmd), &cmd);
    XYLog("HE context: version=%u color=%u flags=%08x result=%d\n",
        ver, cmd.bss_color, le32toh(cmd.flags), err);
    return err;
}

static struct ieee80211_node *
iwx_mld_rate_node(struct iwx_softc *sc, uint32_t sta_id)
{
    struct ieee80211com *ic = &sc->sc_ic;

    if (!sc->sc_use_mld_api)
        return sta_id == IWX_STATION_ID ? ic->ic_bss : NULL;
    if (ic->ic_mld_link_count == 0)
        return sta_id == IWX_STATION_ID ? ic->ic_bss : NULL;
    for (int i = 0; i < ic->ic_mld_link_count; i++) {
        if (sc->sc_mld_sta_ids[i] != sta_id)
            continue;
        return i == 0 ? ic->ic_bss : ic->ic_mld_links[i].ni;
    }
    return NULL;
}

void ItlIwx::
iwx_rs_reset_amsdu(struct iwx_node *in)
{
    int s = splnet();
    in->in_max_mpdu_len = 0;
    in->in_amsdu_size = 0;
    in->in_amsdu_tids = 0;
    in->in_amsdu_generation = 0;
    splx(s);
}


/* The TLC request is what a firmware assert on TX_CMD most needs next to it: keep the bytes that were sent. */
static void
iwx_note_tlc_request(struct iwx_softc *sc, uint8_t version, const void *cmd, size_t size)
{
    sc->sc_tlc_req_len = (uint8_t)MIN(size, sizeof(sc->sc_tlc_req));
    sc->sc_tlc_req_ver = version;
    memcpy(sc->sc_tlc_req, cmd, sc->sc_tlc_req_len);
}

int ItlIwx::
iwx_rs_init(struct iwx_softc *sc, struct iwx_node *in, bool update, bool awdlPeer, uint8_t awdlStation)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = &in->in_ni;
    struct ieee80211_rateset *rs = &ni->ni_rates;
    struct iwx_tlc_config_cmd_v4 cfg_cmd;
    uint32_t cmd_id;
    int i;
    uint16_t cmd_size;
    uint8_t cmdver;
    uint8_t sta_id = IWX_STATION_ID;

    memset(&cfg_cmd, 0, sizeof(cfg_cmd));

    for (i = 0; i < rs->rs_nrates; i++) {
        uint8_t rval = rs->rs_rates[i] & IEEE80211_RATE_VAL;
        int idx = iwx_rs_rval2idx(rval);
        if (idx == -1)
            return EINVAL;
        cfg_cmd.non_ht_rates |= (1 << idx);
    }
    if (ni->ni_flags & IEEE80211_NODE_EHT) {
        if (!sc->sc_use_mld_api || !ic->ic_eht_cap_valid ||
            (ni->ni_flags & (IEEE80211_NODE_HE | IEEE80211_NODE_EHTCAP |
                IEEE80211_NODE_EHTOP)) != (IEEE80211_NODE_HE |
                IEEE80211_NODE_EHTCAP | IEEE80211_NODE_EHTOP))
            return EINVAL;
        cfg_cmd.mode = IWX_TLC_MNG_MODE_EHT;
    } else if (ni->ni_flags & IEEE80211_NODE_HE) {
        cfg_cmd.mode = IWX_TLC_MNG_MODE_HE;
        iwx_rs_fw_he_set_enabled_rates(sc, ni, &cfg_cmd);
    } else if (ni->ni_flags & IEEE80211_NODE_VHT) {
        cfg_cmd.mode = IWX_TLC_MNG_MODE_VHT;
        iwx_rs_fw_vht_set_enabled_rates(sc, ni, &cfg_cmd);
    } else if (ni->ni_flags & IEEE80211_NODE_HT) {
        cfg_cmd.mode = IWX_TLC_MNG_MODE_HT;
        cfg_cmd.ht_rates[IWX_TLC_NSS_1][IWX_TLC_MCS_PER_BW_80] = htole16(iwx_rs_ht_rates(sc, ni, ni->ni_chw == IEEE80211_CHAN_WIDTH_40 ? IEEE80211_HT_RATESET_CBW40_SISO : IEEE80211_HT_RATESET_SISO));
        if (ni->ni_rx_nss > 1)
            cfg_cmd.ht_rates[IWX_TLC_NSS_2][IWX_TLC_MCS_PER_BW_80] = htole16(iwx_rs_ht_rates(sc, ni, ni->ni_chw == IEEE80211_CHAN_WIDTH_40 ? IEEE80211_HT_RATESET_CBW40_MIMO2 : IEEE80211_HT_RATESET_MIMO2));
    } else
        cfg_cmd.mode = IWX_TLC_MNG_MODE_NON_HT;

    if (!awdlPeer && (ni->ni_flags & IEEE80211_NODE_HE))
        XYLog("HE TLC: mode=%u width=%s nss=%u rates80=%04x/%04x rates160=%04x/%04x\n",
            cfg_cmd.mode, ieee80211_chan_width_name[ni->ni_chw], ni->ni_rx_nss,
            le16toh(cfg_cmd.ht_rates[0][0]), le16toh(cfg_cmd.ht_rates[1][0]),
            le16toh(cfg_cmd.ht_rates[0][1]), le16toh(cfg_cmd.ht_rates[1][1]));
    if (sc->sc_use_mld_api) {
        sta_id = 0xff;
        if (ic->ic_mld_link_count == 0 && ni == ic->ic_bss)
            sta_id = IWX_STATION_ID;
        for (int link = 0; sta_id == 0xff && link < ic->ic_mld_link_count; link++)
            if ((link == 0 && ni == ic->ic_bss) ||
                (link != 0 && ni == ic->ic_mld_links[link].ni)) {
                sta_id = sc->sc_mld_sta_ids[link];
                break;
            }
        if (sta_id == 0xff)
            return ENOENT;
    }
    cfg_cmd.sta_id = sta_id;
    cfg_cmd.max_ch_width = update ? iwx_rs_fw_bw_from_sta_bw(ni->ni_chw) : IWX_RATE_MCS_CHAN_WIDTH_20;
    // Match the protected STA ciphers accepted by iwx_tx_amsdu.
    const bool amsdu = ni->ni_rsncipher == IEEE80211_CIPHER_CCMP ||
        ni->ni_rsncipher == IEEE80211_CIPHER_GCMP_256;
    if (ni->ni_flags & (IEEE80211_NODE_HE | IEEE80211_NODE_EHT |
        IEEE80211_NODE_VHT))
        cfg_cmd.max_mpdu_len = htole16(amsdu ? 3895 : 0);
    else if (ni->ni_flags & IEEE80211_NODE_HT)
        cfg_cmd.max_mpdu_len = htole16(amsdu ? 3839 : 0);
    else
        cfg_cmd.max_mpdu_len = htole16(IEEE80211_MAX_LEN);
    if (!awdlPeer)
        in->in_max_mpdu_len = le16toh(cfg_cmd.max_mpdu_len);
    cfg_cmd.chains = iwx_rs_fw_set_active_chains(iwx_fw_valid_tx_ant(sc));
    cfg_cmd.flags = iwx_rs_fw_get_config_flags(sc, ni);
    if ((ni->ni_flags & IEEE80211_NODE_HE) == 0) {
        if (ieee80211_node_supports_ht_sgi20(ni))
            cfg_cmd.sgi_ch_width_supp = (1 << IWX_TLC_MNG_CH_WIDTH_20MHZ);

        if (ieee80211_node_supports_ht_sgi40(ni))
            cfg_cmd.sgi_ch_width_supp |= (1 << IWX_TLC_MNG_CH_WIDTH_40MHZ);

        if (ieee80211_node_supports_vht_sgi80(ni)) {
            cfg_cmd.sgi_ch_width_supp |= (1 << IWX_TLC_MNG_CH_WIDTH_80MHZ);
        }

        if (ieee80211_node_supports_vht_sgi160(ni)) {
            cfg_cmd.sgi_ch_width_supp |= (1 << IWX_TLC_MNG_CH_WIDTH_160MHZ);
        }
    }

    if (awdlPeer) {
        const int tlcVer = iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IWX_TLC_MNG_CONFIG_CMD);
        if (tlcVer <= 4 || tlcVer == 6 || tlcVer == IWX_FW_CMD_VER_UNKNOWN) {
            if (const auto *peer = iwx_legacy_peer_find(sc, nullptr, -1, awdlStation))
                if (peer->ht.hc_id == IEEE80211_ELEMID_HTCAPS) {
                    const uint16_t maxMpdu = iwx_awdl_tx_amsdu_enabled() ? kAwdlAmsduMaxMpdu : 0;
                    return iwx_awdl_configure_tlc(sc, 1U << awdlStation, awdlStation,
                        sc->sc_phyctxt[IWX_NUM_PHY_CTX - 1].id, &peer->ht,
                        peer->vht.ie ? &peer->vht : nullptr, maxMpdu);
                }
        }
        // Fallback before peer-cache HT/VHT IEs arrive: match listener width and local streams.
        const bool twoStreams = sc->sc_ic.ic_sup_mcs[1] != 0;
        const bool wide80 = !sc->sc_use_mld_api && sc->sc_listener_width == 80;
        cfg_cmd = {};
        cfg_cmd.sta_id = awdlStation;
        cfg_cmd.chains = iwx_rs_fw_set_active_chains(iwx_fw_valid_tx_ant(sc));
        cfg_cmd.non_ht_rates = htole16(sc->sc_listener_chan <= 14 ? 0xfff : 0xff0);
        cfg_cmd.sgi_ch_width_supp = (1 << IWX_TLC_MNG_CH_WIDTH_20MHZ);
        if (wide80) {
            cfg_cmd.max_ch_width = IWX_TLC_MNG_CH_WIDTH_80MHZ;
            cfg_cmd.mode = IWX_TLC_MNG_MODE_VHT;
            cfg_cmd.ht_rates[IWX_TLC_NSS_1][IWX_TLC_MCS_PER_BW_80] = htole16(0x03ff);
            cfg_cmd.ht_rates[IWX_TLC_NSS_2][IWX_TLC_MCS_PER_BW_80] = twoStreams ? htole16(0x03ff) : 0;
            cfg_cmd.sgi_ch_width_supp |= (1 << IWX_TLC_MNG_CH_WIDTH_80MHZ);
        } else {
            cfg_cmd.max_ch_width = IWX_TLC_MNG_CH_WIDTH_20MHZ;
            cfg_cmd.mode = IWX_TLC_MNG_MODE_HT;
            cfg_cmd.ht_rates[IWX_TLC_NSS_1][IWX_TLC_MCS_PER_BW_80] = htole16(0xff);
            cfg_cmd.ht_rates[IWX_TLC_NSS_2][IWX_TLC_MCS_PER_BW_80] = twoStreams ? htole16(0xff) : 0;
        }
    }
    cmd_id = iwx_cmd_id(IWX_TLC_MNG_CONFIG_CMD, IWX_DATA_PATH_GROUP, 0);
    cmdver = iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IWX_TLC_MNG_CONFIG_CMD);
    XYLog("%s cmdver %d\n", __FUNCTION__, cmdver);
    if (!awdlPeer && (ni->ni_flags & IEEE80211_NODE_EHT) && !iwx_fw_supports_eht(sc))
        return ENOTSUP;
    if (!awdlPeer && (ni->ni_flags & IEEE80211_NODE_EHT) && cmdver == 4) {
        struct iwx_tlc_config_cmd_v6 rates = {};
        rates.max_ch_width = cfg_cmd.max_ch_width;
        if (!iwx_rs_fw_eht_set_enabled_rates(ic, ni, &rates))
            return EINVAL;
        cfg_cmd.flags &= ~(IWX_TLC_MNG_CFG_FLAGS_STBC_MSK |
            IWX_TLC_MNG_CFG_FLAGS_HE_STBC_160MHZ_MSK |
            IWX_TLC_MNG_CFG_FLAGS_HE_DCM_NSS_1_MSK |
            IWX_TLC_MNG_CFG_FLAGS_HE_DCM_NSS_2_MSK);
        for (unsigned int ss = 0; ss < IWX_TLC_NSS_MAX; ss++)
            for (unsigned int bw = 0; bw < IWX_TLC_MCS_PER_BW_NUM_V4; bw++)
                cfg_cmd.ht_rates[ss][bw] = htole16(le32toh(rates.ht_rates[ss][bw]));
    }
    if (sc->sc_use_mld_api &&
        iwx_fw_cmd_ver_at_least(sc, IWX_DATA_PATH_GROUP, IWX_TLC_MNG_CONFIG_CMD, 6)) {
        struct iwx_tlc_config_cmd_v6 cfg_cmd_v6 = {};

        cfg_cmd_v6.sta_mask = htole32(1U << sta_id);
        cfg_cmd_v6.phy_id = htole32(in->in_phyctxt ?
            in->in_phyctxt->id : IWX_FW_CTXT_INVALID);
        cfg_cmd_v6.max_ch_width = cfg_cmd.max_ch_width;
        cfg_cmd_v6.mode = cfg_cmd.mode;
        cfg_cmd_v6.chains = cfg_cmd.chains;
        cfg_cmd_v6.sgi_ch_width_supp = cfg_cmd.sgi_ch_width_supp;
        cfg_cmd_v6.flags = cfg_cmd.flags;
        cfg_cmd_v6.non_ht_rates = cfg_cmd.non_ht_rates;
        cfg_cmd_v6.max_mpdu_len = cfg_cmd.max_mpdu_len;
        cfg_cmd_v6.max_tx_op = cfg_cmd.max_tx_op;
        if (cfg_cmd.mode == IWX_TLC_MNG_MODE_EHT) {
            cfg_cmd_v6.flags &= ~(IWX_TLC_MNG_CFG_FLAGS_STBC_MSK |
                IWX_TLC_MNG_CFG_FLAGS_HE_STBC_160MHZ_MSK |
                IWX_TLC_MNG_CFG_FLAGS_HE_DCM_NSS_1_MSK |
                IWX_TLC_MNG_CFG_FLAGS_HE_DCM_NSS_2_MSK);
            if (!iwx_rs_fw_eht_set_enabled_rates(ic, ni, &cfg_cmd_v6))
                return EINVAL;
        } else {
            for (unsigned int ss = 0; ss < IWX_TLC_NSS_MAX; ss++)
                for (unsigned int bw = 0; bw < IWX_TLC_MCS_PER_BW_NUM_V3; bw++)
                    cfg_cmd_v6.ht_rates[ss][bw] =
                        htole32(le16toh(cfg_cmd.ht_rates[ss][bw]));
        }
        if (cfg_cmd_v6.phy_id == htole32(IWX_FW_CTXT_INVALID))
            return ENXIO;
        iwx_note_tlc_request(sc, 6, &cfg_cmd_v6, sizeof(cfg_cmd_v6));
        return iwx_send_cmd_pdu(sc, cmd_id, IWX_CMD_ASYNC,
            sizeof(cfg_cmd_v6), &cfg_cmd_v6);
    }
    if (cmdver == 4) {
        iwx_note_tlc_request(sc, 4, &cfg_cmd, sizeof(cfg_cmd));
        return iwx_send_cmd_pdu(sc, cmd_id, IWX_CMD_ASYNC,
                                sizeof(cfg_cmd), &cfg_cmd);
    } else if (cmdver < 4 || cmdver == IWX_FW_CMD_VER_UNKNOWN) {
        if (awdlPeer && iwx_awdl_tx_amsdu_enabled())
            cfg_cmd.max_mpdu_len = htole16(kAwdlAmsduMaxMpdu);
        struct iwl_tlc_config_cmd_v3 cfg_cmd_v3 = {
            .sta_id = cfg_cmd.sta_id,
            .max_ch_width = cfg_cmd.max_ch_width,
            .mode = cfg_cmd.mode,
            .chains = cfg_cmd.chains,
            .amsdu = cfg_cmd.mode != IWX_TLC_MNG_MODE_NON_HT && cfg_cmd.max_mpdu_len != 0,
            .flags = cfg_cmd.flags,
            .non_ht_rates = cfg_cmd.non_ht_rates,
            .ht_rates[0][0] = cfg_cmd.ht_rates[0][0],
            .ht_rates[0][1] = cfg_cmd.ht_rates[0][1],
            .ht_rates[1][0] = cfg_cmd.ht_rates[1][0],
            .ht_rates[1][1] = cfg_cmd.ht_rates[1][1],
            .sgi_ch_width_supp = cfg_cmd.sgi_ch_width_supp,
            .max_mpdu_len = cfg_cmd.max_mpdu_len,
        };

        cmd_size = sizeof(cfg_cmd_v3);

        /* In old versions of the API the struct is 4 bytes smaller */
        if (cmdver == IWX_FW_CMD_VER_UNKNOWN || cmdver < 3)
            cmd_size -= 4;

        iwx_note_tlc_request(sc, 3, &cfg_cmd_v3, cmd_size);
        return iwx_send_cmd_pdu(sc, cmd_id, IWX_CMD_ASYNC, cmd_size,
                                &cfg_cmd_v3);
    } else {
        return -EINVAL;
    }
}

static uint32_t iwx_new_rate_from_v1(uint32_t rate_v1)
{
    uint32_t rate_v2 = 0;
    uint32_t dup = 0;

    if (rate_v1 == 0)
        return rate_v1;
    /* convert rate */
    if (rate_v1 & IWX_RATE_MCS_HT_MSK_V1) {
        uint32_t nss = 0;

        rate_v2 |= IWX_RATE_MCS_HT_MSK;
        rate_v2 |=
        rate_v1 & IWX_RATE_HT_MCS_RATE_CODE_MSK_V1;
        nss = (rate_v1 & IWX_RATE_HT_MCS_MIMO2_MSK) >>
        IWX_RATE_HT_MCS_NSS_POS_V1;
        rate_v2 |= nss << IWX_RATE_MCS_NSS_POS;
    } else if (rate_v1 & IWX_RATE_MCS_VHT_MSK_V1 ||
               rate_v1 & IWX_RATE_MCS_HE_MSK_V1) {
        rate_v2 |= rate_v1 & IWX_RATE_VHT_MCS_RATE_CODE_MSK;

        rate_v2 |= rate_v1 & IWX_RATE_VHT_MCS_MIMO2_MSK;

        if (rate_v1 & IWX_RATE_MCS_HE_MSK_V1) {
            uint32_t he_type_bits = rate_v1 & IWX_RATE_MCS_HE_TYPE_MSK_V1;
            uint32_t he_type = he_type_bits >> IWX_RATE_MCS_HE_TYPE_POS_V1;
            uint32_t he_106t = (rate_v1 & IWX_RATE_MCS_HE_106T_MSK_V1) >>
            IWX_RATE_MCS_HE_106T_POS_V1;
            uint32_t he_gi_ltf = (rate_v1 & IWX_RATE_MCS_HE_GI_LTF_MSK_V1) >>
            IWX_RATE_MCS_HE_GI_LTF_POS;

            if ((he_type_bits == IWX_RATE_MCS_HE_TYPE_SU_V1 ||
                 he_type_bits == IWX_RATE_MCS_HE_TYPE_EXT_SU_V1) &&
                he_gi_ltf == IWX_RATE_MCS_HE_SU_4_LTF)
            /* the new rate have an additional bit to
             * represent the value 4 rather then using SGI
             * bit for this purpose - as it was done in the old
             * rate */
                he_gi_ltf += (rate_v1 & IWX_RATE_MCS_SGI_MSK_V1) >>
                IWX_RATE_MCS_SGI_POS_V1;

            rate_v2 |= he_gi_ltf << IWX_RATE_MCS_HE_GI_LTF_POS;
            rate_v2 |= he_type << IWX_RATE_MCS_HE_TYPE_POS;
            rate_v2 |= he_106t << IWX_RATE_MCS_HE_106T_POS;
            rate_v2 |= rate_v1 & IWX_RATE_HE_DUAL_CARRIER_MODE_MSK;
            rate_v2 |= IWX_RATE_MCS_HE_MSK;
        } else {
            rate_v2 |= IWX_RATE_MCS_VHT_MSK;
        }
        /* if legacy format */
    } else {
        uint32_t legacy_rate = iwx_hwrate_to_plcp_idx(rate_v1);

        WARN_ON(legacy_rate < 0);
        rate_v2 |= legacy_rate;
        if (!(rate_v1 & IWX_RATE_MCS_CCK_MSK_V1))
            rate_v2 |= IWX_RATE_MCS_LEGACY_OFDM_MSK;
    }

    /* convert flags */
    if (rate_v1 & IWX_RATE_MCS_LDPC_MSK_V1)
        rate_v2 |= IWX_RATE_MCS_LDPC_MSK;
    rate_v2 |= (rate_v1 & IWX_RATE_MCS_CHAN_WIDTH_MSK_V1) |
    (rate_v1 & IWX_RATE_MCS_ANT_AB_MSK) |
    (rate_v1 & IWX_RATE_MCS_STBC_MSK) |
    (rate_v1 & IWX_RATE_MCS_BF_MSK);

    dup = (rate_v1 & IWX_RATE_MCS_DUP_MSK_V1) >> IWX_RATE_MCS_DUP_POS_V1;
    if (dup) {
        rate_v2 |= IWX_RATE_MCS_DUP_MSK;
        rate_v2 |= dup << IWX_RATE_MCS_CHAN_WIDTH_POS;
    }

    if ((!(rate_v1 & IWX_RATE_MCS_HE_MSK_V1)) &&
        (rate_v1 & IWX_RATE_MCS_SGI_MSK_V1))
        rate_v2 |= IWX_RATE_MCS_SGI_MSK;

    return rate_v2;
}

/* Bitrate follows the firmware's current modulation, independently of peer capabilities. */
static uint32_t
iwx_rate_kbps(uint32_t rate)
{
    const uint32_t format = rate & IWX_RATE_MCS_MOD_TYPE_MSK;
    const unsigned code = rate & IWX_RATE_MCS_CODE_MSK;
    const unsigned width = (rate & IWX_RATE_MCS_CHAN_WIDTH_MSK) >> IWX_RATE_MCS_CHAN_WIDTH_POS;
    const unsigned streams = ((rate & IWX_RATE_MCS_NSS_MSK) >> IWX_RATE_MCS_NSS_POS) + 1;
    const unsigned shortGi = (rate & IWX_RATE_MCS_SGI_MSK) != 0;
    if (format == IWX_RATE_MCS_CCK_MSK) {
        static const uint32_t rates[] = {1000, 2000, 5500, 11000};
        return code < nitems(rates) ? rates[code] : 0;
    }
    if (format == IWX_RATE_MCS_LEGACY_OFDM_MSK) {
        static const uint32_t rates[] = {6000, 9000, 12000, 18000, 24000, 36000, 48000, 54000};
        return code < nitems(rates) ? rates[code] : 0;
    }
    if (format == IWX_RATE_MCS_HT_MSK) {
        if (width > 1 || code > 7)
            return 0;
        const auto &rates = ieee80211_std_ratesets_11n[width * 8 + (streams - 1) * 2 + shortGi];
        return rates.rates[code] * 500;
    }
    if (format == IWX_RATE_MCS_VHT_MSK) {
        if (width > 3)
            return 0;
        const auto &rates = ieee80211_std_ratesets_11ac[width * 4 + (streams - 1) * 2 + shortGi];
        return code < rates.nrates ? rates.rates[code] * 500 : 0;
    }
    if (format != IWX_RATE_MCS_HE_MSK)
        return 0;
    unsigned type = (rate & IWX_RATE_MCS_HE_TYPE_MSK) >> IWX_RATE_MCS_HE_TYPE_POS;
    unsigned bw = (rate & IWX_RATE_MCS_CHAN_WIDTH_MSK) >> IWX_RATE_MCS_CHAN_WIDTH_POS;
    unsigned mcs = rate & IWX_RATE_MCS_CODE_MSK;
    unsigned gi = (rate & IWX_RATE_MCS_HE_GI_LTF_MSK) >> IWX_RATE_MCS_HE_GI_LTF_POS;
    unsigned nss = ((rate & IWX_RATE_MCS_NSS_MSK) >> IWX_RATE_MCS_NSS_POS) + 1;
    if (bw > 3 || mcs > 11 || gi > (type == 3 ? 2U : type == 2 ? 3U : 4U))
        return 0;
    static const unsigned tones[] = {234, 468, 980, 1960};
    static const unsigned bits[] = {1, 2, 2, 4, 4, 6, 6, 6, 8, 8, 10, 10};
    static const unsigned num[] = {1, 1, 3, 1, 3, 2, 3, 5, 3, 5, 3, 5};
    static const unsigned den[] = {2, 2, 4, 2, 4, 3, 4, 6, 4, 6, 4, 6};
    /* Linux iwl_mvm_rx_he(): trigger GI 0/1=1.6us, 2=3.2us. */
    unsigned guard = type == 3 ? (gi == 2 ? 32 : 16) :
        gi == 2 ? 16 : gi == 3 ? 32 : 8;
    unsigned symbol = 128 + guard;
    unsigned nsd = (rate & IWX_RATE_MCS_HE_106T_MSK) ? 102 : tones[bw];
    unsigned divisor = den[mcs] * symbol;
    if (rate & IWX_RATE_HE_DUAL_CARRIER_MODE_MSK) divisor *= 2;
    return nsd * nss * bits[mcs] * num[mcs] * 10000 / divisor;
}

/* Linux cfg80211_calculate_bitrate_eht(), full-bandwidth portion, in kbit/s.
 * TLC has no RU allocation; punctured and trigger-based rates remain unknown. */
static uint32_t
iwx_eht_rate_kbps(uint32_t rate, uint16_t puncture)
{
    if ((rate & IWX_RATE_MCS_MOD_TYPE_MSK) != IWX_RATE_MCS_EHT_MSK ||
        (rate & IWX_RATE_MCS_HE_TYPE_MSK) == IWX_RATE_MCS_HE_TYPE_TRIG ||
        (rate & IWX_RATE_MCS_HE_106T_MSK) || puncture)
        return 0;
    unsigned bw = (rate & IWX_RATE_MCS_CHAN_WIDTH_MSK) >> IWX_RATE_MCS_CHAN_WIDTH_POS;
    unsigned mcs = rate & IWX_RATE_MCS_CODE_MSK;
    unsigned gi = (rate & IWX_RATE_MCS_HE_GI_LTF_MSK) >> IWX_RATE_MCS_HE_GI_LTF_POS;
    unsigned nss = ((rate & IWX_RATE_MCS_NSS_MSK) >> IWX_RATE_MCS_NSS_POS) + 1;
    if (bw > 4 || gi > 3 || (mcs == 14 && bw < 2))
        return 0;
    /* Linux iwl_mvm_rx_eht(): non-trigger GI 0/2=0.8us, 1=1.6us, 3=3.2us. */
    unsigned guard = gi == 1 ? 1 : gi == 3 ? 2 : 0;
    static const uint32_t divisors[] = {102399, 51201, 34134, 25599,
        17067, 12801, 11377, 10239, 8532, 7680, 6828, 6144,
        5690, 5120, 409600, 204800};
    static const uint32_t rates_996[] = {480388888, 453700000, 408333333};
    static const uint32_t rates_484[] = {229411111, 216666666, 195000000};
    static const uint32_t rates_242[] = {114711111, 108333333, 97500000};
    uint32_t base = bw == 0 ? rates_242[guard] : bw == 1 ?
        rates_484[guard] : rates_996[guard] * (1U << (bw - 2));
    uint64_t result = uint64_t(base) * 6144 / divisors[mcs];
    return uint32_t(result * nss / 8 / 100);
}

void ItlIwx::
iwx_rs_update(struct iwx_softc *sc, struct iwx_tlc_update_notif *notif)
{
    struct ieee80211_node *ni;
    struct ieee80211_rateset *rs;
    uint32_t rate_n_flags;
    int i;
    char pretty_rate[100];
    uint8_t notifver;
    uint32_t format;

    uint32_t flags = le32toh(notif->flags);
    if (auto *peer = iwx_legacy_peer_find(sc, nullptr, -1, notif->sta_id)) {
        const uint32_t size = le32toh(notif->amsdu_size);
        if (flags & IWX_TLC_NOTIF_FLAG_AMSDU)
            peer->legacy_tx_amsdu_limit =
                ((le32toh(notif->amsdu_enabled) & 1) && size >= 2000) ?
                    static_cast<uint16_t>(MIN(size, static_cast<uint32_t>(kAwdlAmsduMaxMpdu))) : 0;
        return;
    }
    if (sc->sc_use_mld_api && notif->sta_id == IWX_AWDL_PEER_STA_ID) {
        sc->sc_awdl_tlc_notif_count++;
        if (flags & IWX_TLC_NOTIF_FLAG_AMSDU) {
            sc->sc_awdl_tlc_amsdu_notifs++;
            sc->sc_awdl_tlc_amsdu_size = le32toh(notif->amsdu_size);
            sc->sc_awdl_tlc_amsdu_enabled = le32toh(notif->amsdu_enabled);
            sc->sc_awdl_tlc_amsdu_valid = true;
        }
        if (flags & IWX_TLC_NOTIF_FLAG_RATE) {
            sc->sc_awdl_tlc_rate = le32toh(notif->rate);
            sc->sc_awdl_tlc_rate_kbps = iwx_rate_kbps(sc->sc_awdl_tlc_rate);
        }
        if (sc->sc_pcitag) {
            char rateStr[96] = {};
            if (sc->sc_awdl_tlc_rate)
                iwx_rs_pretty_print_rate(rateStr, sizeof(rateStr), sc->sc_awdl_tlc_rate);
            char info[192];
            snprintf(info, sizeof(info),
                "cnt=%u flags=0x%x amsdu_en=0x%x amsdu_sz=%u rate=0x%x (%s)",
                sc->sc_awdl_tlc_notif_count, flags,
                sc->sc_awdl_tlc_amsdu_enabled, sc->sc_awdl_tlc_amsdu_size,
                sc->sc_awdl_tlc_rate, rateStr[0] ? rateStr : "-");
            sc->sc_pcitag->setProperty("AWDLTlcNotif", info);
            // A RATE-only notification leaves the stored A-MSDU fields untouched, so
            // AWDLTlcNotif alone cannot separate "FW never reported A-MSDU" from
            // "FW reported it disabled". Publish the raw per-notification values.
            char raw[160];
            snprintf(raw, sizeof(raw),
                "cnt=%u amsduNotifs=%u flags=0x%x size=%u enabled=0x%x valid=%d rate=0x%x",
                sc->sc_awdl_tlc_notif_count, sc->sc_awdl_tlc_amsdu_notifs, flags,
                le32toh(notif->amsdu_size), le32toh(notif->amsdu_enabled),
                sc->sc_awdl_tlc_amsdu_valid ? 1 : 0, le32toh(notif->rate));
            sc->sc_pcitag->setProperty("AWDLTlcNotifRaw", raw);
        }
        return;
    }
    ni = iwx_mld_rate_node(sc, notif->sta_id);
    if (ni == NULL)
        return;
    struct iwx_node *in = (struct iwx_node *)ni;
    if (flags & IWX_TLC_NOTIF_FLAG_AMSDU) {
        uint32_t size = le32toh(notif->amsdu_size);
        uint32_t enabled = le32toh(notif->amsdu_enabled);
        if (size < 2000) {
            size = 0;
            enabled = 0;
        }
        /* Linux rs-fw.c rejects limits beyond the configured peer maximum. */
        if (size <= in->in_max_mpdu_len) {
            int s = splnet();
            in->in_amsdu_size = uint16_t(size);
            in->in_amsdu_tids = uint8_t(enabled & ((1U << IWX_MAX_TID_COUNT) - 1));
            in->in_amsdu_generation = sc->sc_generation;
            splx(s);
        } else {
            XYLog("%s: rejected A-MSDU size %u beyond configured MPDU %u\n",
                __FUNCTION__, size, in->in_max_mpdu_len);
        }
    }
    if (!(flags & IWX_TLC_NOTIF_FLAG_RATE))
        return;
    rs = &ni->ni_rates;

    rate_n_flags = le32toh(notif->rate);
    notifver = iwx_lookup_notif_ver(sc, IWX_DATA_PATH_GROUP, IWX_TLC_MNG_UPDATE_NOTIF);
    if (notifver < 3 || notifver == IWX_FW_CMD_VER_UNKNOWN) {
        iwx_rs_pretty_print_rate_v1(pretty_rate, sizeof(pretty_rate),
                                    rate_n_flags);
        rate_n_flags = iwx_new_rate_from_v1(rate_n_flags);
    } else {
        iwx_rs_pretty_print_rate(pretty_rate, sizeof(pretty_rate),
                                 rate_n_flags);
    }
    XYLog("%s new rate: %s\n", __FUNCTION__, pretty_rate);
    format = rate_n_flags & IWX_RATE_MCS_MOD_TYPE_MSK;
    ni->ni_he_txrate_kbps = format == IWX_RATE_MCS_EHT_MSK ?
        iwx_eht_rate_kbps(rate_n_flags, ni->ni_eht_puncture) :
        iwx_rate_kbps(rate_n_flags);
    ni->ni_he_tx_nss = (format == IWX_RATE_MCS_HT_MSK ||
        format == IWX_RATE_MCS_VHT_MSK || format == IWX_RATE_MCS_HE_MSK ||
        format == IWX_RATE_MCS_EHT_MSK) ?
        ((rate_n_flags & IWX_RATE_MCS_NSS_MSK) >> IWX_RATE_MCS_NSS_POS) + 1 : 0;
    if (format == IWX_RATE_MCS_VHT_MSK ||
        format == IWX_RATE_MCS_HE_MSK ||
        format == IWX_RATE_MCS_EHT_MSK) {
        ni->ni_txmcs = rate_n_flags & IWX_RATE_MCS_CODE_MSK;
    } else if (format == IWX_RATE_MCS_HT_MSK) {
        ni->ni_txmcs = IWX_RATE_HT_MCS_INDEX(rate_n_flags);
    } else {
        uint8_t plcp = (rate_n_flags & IWX_RATE_LEGACY_RATE_MSK_V1);
        uint8_t rval = 0;
        for (i = IWX_RATE_1M_INDEX; i < nitems(iwx_rates); i++) {
            if (iwx_rates[i].plcp == plcp) {
                rval = iwx_rates[i].rate;
                break;
            }
        }
        if (rval) {
            uint8_t rv;
            for (i = 0; i < rs->rs_nrates; i++) {
                rv = rs->rs_rates[i] & IEEE80211_RATE_VAL;
                if (rv == rval) {
                    ni->ni_txrate = i;
                    break;
                }
            }
        }
    }
}

int ItlIwx::
iwx_media_change(struct _ifnet *ifp)
{
    struct iwx_softc *sc = (struct iwx_softc *)ifp->if_softc;
    struct ieee80211com *ic = &sc->sc_ic;
    uint8_t rate, ridx;
    int err;

    err = ieee80211_media_change(ifp);
    if (err != ENETRESET)
        return err;

    if (ic->ic_fixed_mcs != -1)
        sc->sc_fixed_ridx = iwx_mcs2ridx[ic->ic_fixed_mcs];
    else if (ic->ic_fixed_rate != -1) {
        rate = ic->ic_sup_rates[ic->ic_curmode].
        rs_rates[ic->ic_fixed_rate] & IEEE80211_RATE_VAL;
        /* Map 802.11 rate to HW rate index. */
        for (ridx = 0; ridx <= IWX_RIDX_MAX; ridx++)
            if (iwx_rates[ridx].rate == rate)
                break;
        sc->sc_fixed_ridx = ridx;
    }

    if ((ifp->if_flags & (IFF_UP | IFF_RUNNING)) ==
        (IFF_UP | IFF_RUNNING)) {
        iwx_stop(ifp);
        err = iwx_init(ifp);
    }
    return err;
}
