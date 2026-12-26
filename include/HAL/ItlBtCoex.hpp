#pragma once

// Intel fw/api/coex.h. The legacy profile has two channel LUTs and one
// activity grade. The newer MLD notification carries only per-chain loss.
namespace ItlBtCoex {
struct LegacyProfile {
    uint32_t mailbox[4], message, compliance, primary, secondary, grade;
    uint8_t ttc, rrc, low, high;
} __packed;
struct Profile {
    uint8_t low[3][2], high[3][2];
} __packed;
static_assert(sizeof(LegacyProfile) == 40 && offsetof(LegacyProfile, grade) == 32 &&
    sizeof(Profile) == 12, "BT profile v4/v5 and BT_COEX_GROUP v1");

struct Activity {
    enum { Low = 2, High = 3, Loose = 1 };
    uint8_t grade, primary, ttc;

    bool update(const void *bytes, size_t size)
    {
        if (size != sizeof(LegacyProfile))
            return false;
        const auto &p = *static_cast<const LegacyProfile *>(bytes);
        if (le32toh(p.grade) > 4)
            return false;
        grade = le32toh(p.grade);
        primary = le32toh(p.primary) <= 2 ? le32toh(p.primary) : 0xff;
        ttc = p.ttc;
        return true;
    }

    bool exclusive() const { return grade >= High; }
    bool constrained(unsigned phy) const { return exclusive() && !(ttc & (1U << phy)); }
};

struct Channels {
    uint64_t primary;
    uint32_t primaryPhy;
    uint64_t secondary;
    uint32_t secondaryPhy;
} __packed;
static_assert(sizeof(Channels) == 24, "BT_CI_MSG_API_S_VER_2");

// iwl_ci_mask: 40 Bluetooth frequency slots with 2 MHz spacing. HT40
// occupies ten extra slots above or below the 20 MHz primary channel.
inline uint64_t mask(int channel, int extension)
{
    if (channel < 1 || channel > 14 || (extension < 0 && (channel < 5 || channel == 14)) ||
        (extension > 0 && channel > 9))
        return 0;
    const int start = channel == 14 ? 33 : channel * 5 / 2 - 5;
    int first = start - (extension < 0 ? 10 : 0);
    int end = start + 16 + (extension > 0 ? 10 : 0);
    return ((1ULL << (end > 40 ? 40 : end)) - 1) &
        ~((1ULL << (first < 0 ? 0 : first)) - 1);
}

inline uint64_t primaryMask(const struct ieee80211_node *station)
{
    if (!station || !station->ni_chan || !IEEE80211_IS_CHAN_2GHZ(station->ni_chan))
        return 0;
    const auto *c = station->ni_chan;
    const int extension = station->ni_chw == IEEE80211_CHAN_WIDTH_40 ?
        (c->ic_center_freq1 > c->ic_freq ? 1 : -1) : 0;
    return mask(ieee80211_mhz2ieee(c->ic_freq, c->ic_flags), extension);
}
}
