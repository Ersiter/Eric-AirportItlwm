#pragma once

// Intel platform DSM functions (Linux iwlwifi fw/regulatory.h).
namespace ItlLari {
enum Function : uint8_t {
    Query = 0, DisableSrd = 1, Indonesia5G2 = 2, Enable6E = 3, Regulatory = 4,
    Enable11ax = 6, Unii4 = 7, ActiveChannels = 8, DisableChannels = 9,
    EnergyThreshold = 10, Enable11be = 12, Enable11bn = 13, Unii9 = 14, Count
};
enum Source : uint8_t { None, Acpi, Uefi };

// Intel WRDS and WSSS profile 1. The firmware supports two active chains.
struct ChainLimits {
    uint8_t values[2][12];
    uint8_t revision;
    Source source;
    bool enabled;
};

struct Power {
    ChainLimits normal, standalone;
    uint32_t flags;
    uint8_t geo[8][4][3];
    uint8_t geoRevision, geoProfiles;
    Source geoSource;
};

// Wire lengths include the 10-byte common header. The first table is used
// on these radios, matching iwl_sar_fill_profile(IWL_NUM_CHAIN_TABLES).
struct PowerCommand {
    uint8_t bytes[136];

    unsigned chains(const ChainLimits &profile, uint32_t flags, unsigned version, bool standalone)
    {
        uint8_t offset, bands, length, flagsOffset = 0;
        switch (version) {
        case 3: offset = 16; bands = 5; length = 36; break;
        case 4: offset = 16; bands = 5; length = 40; break;
        case 5: offset = 16; bands = 5; length = 44; break;
        case 8: offset = 16; bands = 11; flagsOffset = 112; length = 120; break;
        case 9: offset = 12; bands = 5; length = 40; break;
        case 10: offset = 10; bands = 11; flagsOffset = 104; length = 108; break;
        case 11:
        case 12: offset = 10; bands = 12; flagsOffset = 112; length = 116; break;
        default: return 0;
        }
        memset(bytes, 0, sizeof(bytes));
        bytes[0] = standalone ? 8 : 2;
        for (unsigned chain = 0; chain < 2; chain++)
            for (unsigned band = 0; band < bands; band++)
                bytes[offset + 2 * (chain * bands + band)] = profile.values[chain][band];
        if (flagsOffset && !standalone) {
            const uint32_t value = htole32(flags);
            memcpy(bytes + flagsOffset, &value, sizeof(value));
        }
        return length;
    }

    unsigned geography(const Power &power, unsigned version)
    {
        if (version < 1 || version > 6)
            return 0;
        unsigned profiles = version < 4 ? 3 : 8;
        unsigned bands = version == 6 ? 4 : version == 5 || version == 3 ? 3 : 2;
        memset(bytes, 0, sizeof(bytes));
        // PER_CHAIN_LIMIT_OFFSET_SET_TABLES is zero. Each entry is LE16 + u8 + u8.
        unsigned pos = 4;
        for (unsigned i = 0; i < profiles; i++)
            for (unsigned j = 0; j < bands; j++) {
                const auto &band = power.geo[i][j];
                bytes[pos] = band[0];
                bytes[pos + 2] = band[1];
                bytes[pos + 3] = band[2];
                pos += 4;
            }
        if (version == 1)
            return pos;
        if (version == 6) {
            bytes[pos] = power.geoSource;
            bytes[pos + 1] = power.geoRevision;
        } else {
            bytes[pos] = power.geoRevision == 1;
        }
        return pos + 4;
    }
};

template<class Send>
int configurePower(const Power &power, unsigned chainVersion, unsigned geoVersion, Send send)
{
    if (!power.normal.enabled)
        return 0;
    PowerCommand cmd;
    unsigned length = cmd.chains(power.normal, power.flags, chainVersion, false);
    if (!length)
        return ENOTSUP;
    int error = send(false, cmd.bytes, length);
    if (!error && chainVersion == 12 && power.standalone.enabled) {
        length = cmd.chains(power.standalone, 0, chainVersion, true);
        error = send(false, cmd.bytes, length);
    }
    if (!error && geoVersion && power.geoSource != None) {
        length = cmd.geography(power, geoVersion);
        error = length ? send(true, cmd.bytes, length) : ENOTSUP;
    }
    return error;
}

struct Antenna {
    uint8_t revision;
    Source source;
    uint32_t flags;
    int8_t gain[2][12];
};

struct Tas {
    uint32_t selection;
    uint16_t blocked[16];
    uint8_t count, revision;
    Source source;

    bool block(uint16_t country)
    {
        for (unsigned i = 0; i < count; i++)
            if (blocked[i] == country)
                return true;
        if (count >= 16)
            return false;
        blocked[count++] = country;
        return true;
    }
};

struct Maps {
    struct {
        uint8_t entries[26 * 13];
        uint16_t reserved;
    } sar;
    struct {
        uint8_t uats[26 * 13], uneb[26 * 13];
    } ap;
    bool hasSar, hasAp;
};

void readMaps(Maps &, unsigned geoProfiles, unsigned apVersion);

struct Tables {
    Power power;
    Antenna antenna;
    Tas tas;
    uint32_t dsm[Count];
    uint32_t valid;
    uint32_t wbem;
    uint32_t puncturing;
    Source source, wbemSource, puncturingSource;

    bool has(Function f) const { return valid & (1U << f); }

    uint32_t config(bool legacyRadio, bool china22) const
    {
        uint32_t bits = 0;
        if (dsm[DisableSrd] == 1)
            bits |= 1U << 1;
        else if (dsm[DisableSrd] == 2)
            bits |= 1U << 2;
        if (legacyRadio && dsm[Indonesia5G2] == 1)
            bits |= 1U << 3;
        if (china22 && (!has(Regulatory) || (dsm[Regulatory] & (1U << 2))))
            bits |= 1U << 7;
        return bits;
    }
};

Tables read(IOPCIDevice *device, bool antennas = false);
}
