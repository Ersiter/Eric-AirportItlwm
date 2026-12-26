#pragma once

// Intel platform DSM functions (Linux iwlwifi fw/regulatory.h).
namespace ItlLari {
enum Function : uint8_t {
    Query = 0, DisableSrd = 1, Indonesia5G2 = 2, Enable6E = 3, Regulatory = 4,
    Enable11ax = 6, Unii4 = 7, ActiveChannels = 8, DisableChannels = 9,
    EnergyThreshold = 10, Enable11be = 12, Enable11bn = 13, Unii9 = 14, Count
};
enum Source : uint8_t { None, Acpi, Uefi };

struct Tables {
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

Tables read(IOPCIDevice *device);
}
