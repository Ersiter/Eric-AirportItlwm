#pragma once

namespace ItlRadio {
enum class Profile { Unknown, IwxMld, IwxLegacy, Iwm, Iwn };
enum Feature : unsigned {
    Scan = 1u << 0, ScanAbort = 1u << 1, ScanRestart = 1u << 2,
    AwdlListen = 1u << 3, AwdlData = 1u << 4, AwdlStanding = 1u << 5,
    SoftAP = 1u << 6, WFD = 1u << 7, FTM = 1u << 8, WoWLAN = 1u << 9
};

struct Bands {
    bool band2GHz, band5GHz, band6GHz;
    unsigned maxWidthMhz;
};

struct Capabilities : Bands {
    Profile profile;
    unsigned supported, available, active;
};

struct Inputs {
    Profile profile;
    Bands bands;
    bool scan, abortScan, restart, listen, transmit, standing;
    bool softAP, wfd, ftm, wow;
    bool running, station, associated, scanChannel, socialChannel, apChannel;
    bool awdlEnabled, displayAttached, wakeEnabled;
    unsigned runningFeatures;
};

constexpr bool has(unsigned mask, Feature bit) { return (mask & bit) != 0; }

inline Capabilities derive(const Inputs &i)
{
    Capabilities c{};
    if (i.profile == Profile::Unknown)
        return c;
    c.profile = i.profile;
    static_cast<Bands &>(c) = i.bands;
    const bool iwx = i.profile == Profile::IwxMld || i.profile == Profile::IwxLegacy;
    if (i.scan) {
        c.supported |= Scan;
        if (i.abortScan) {
            c.supported |= ScanAbort;
            if (iwx && i.restart)
                c.supported |= ScanRestart;
        }
    }
    if (i.listen) {
        c.supported |= AwdlListen;
        if (i.transmit)
            c.supported |= AwdlData;
        if (i.standing)
            c.supported |= AwdlStanding;
    }
    if (i.softAP) c.supported |= SoftAP;
    if (i.wfd) c.supported |= WFD;
    if (i.ftm) c.supported |= FTM;
    if (i.wow) c.supported |= WoWLAN;

    // An owned resource can outlive permission to start it during teardown.
    c.active = i.runningFeatures & c.supported;
    if (!i.running || !i.station || has(c.active, WoWLAN))
        return c;
    unsigned permitted = 0;
    if (i.scanChannel) {
        permitted |= Scan;
        if (has(c.active, Scan))
            permitted |= ScanRestart;
        if (i.associated && i.wakeEnabled)
            permitted |= WoWLAN;
        if (!has(c.active, SoftAP) && !has(c.active, WFD))
            permitted |= FTM;
    }
    if (has(c.active, Scan))
        permitted |= ScanAbort;
    if (i.apChannel && !has(c.active, WFD))
        permitted |= SoftAP;
    if (i.socialChannel && !has(c.active, SoftAP)) {
        if (i.awdlEnabled && !has(c.active, WFD) &&
            (i.profile != Profile::Iwn || i.associated))
            permitted |= AwdlListen | AwdlStanding | AwdlData;
        if (i.displayAttached)
            permitted |= WFD;
    }
    c.available = permitted & c.supported;
    return c;
}

inline const char *profileName(Profile p)
{
    switch (p) {
    case Profile::IwxMld: return "IwxMld";
    case Profile::IwxLegacy: return "IwxLegacy";
    case Profile::Iwm: return "Iwm";
    case Profile::Iwn: return "Iwn";
    default: return "Unknown";
    }
}

template <typename Printer>
inline int format(const Capabilities &c, char *out, unsigned size, Printer print)
{
    return print(out, size, "profile=%s supported=0x%03x available=0x%03x active=0x%03x "
                 "bands=%d/%d/%d maxWidthMhz=%u", profileName(c.profile),
                 c.supported, c.available, c.active, c.band2GHz, c.band5GHz,
                 c.band6GHz, c.maxWidthMhz);
}
} // namespace ItlRadio
