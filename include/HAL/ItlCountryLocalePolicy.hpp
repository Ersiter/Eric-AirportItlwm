#pragma once

#include <stdint.h>

namespace ItlCountryLocale {

enum Locale : uint32_t {
    Unknown = 0, FCC = 1, ETSI = 2, Japan = 3, Korea = 4, APAC = 5, ROW = 6, Indonesia = 7
};

inline bool isUpperAscii(char c)
{
    return c >= 'A' && c <= 'Z';
}

inline bool isAlphaNumAscii(char c)
{
    return isUpperAscii(c) || (c >= '0' && c <= '9');
}

inline bool isValidGeoCountryCode(const char *cc)
{
    return cc && isUpperAscii(cc[0]) && isUpperAscii(cc[1]) &&
           cc[0] != 'X' && !(cc[0] == 'Z' && cc[1] == 'Z');
}

inline bool isUnresolvedFirmwareCountry(const char *cc)
{
    return !cc || !isAlphaNumAscii(cc[0]) || !isAlphaNumAscii(cc[1]) ||
           (cc[0] == 'Z' && cc[1] == 'Z') || (cc[0] == '0' && cc[1] == '0');
}

inline const char *selectEffectiveCountryCode(const char *fwCountryCode, const char *geoCountryCode)
{
    if (!isUnresolvedFirmwareCountry(fwCountryCode))
        return fwCountryCode;
    if (isValidGeoCountryCode(geoCountryCode))
        return geoCountryCode;
    if (fwCountryCode && isAlphaNumAscii(fwCountryCode[0]) && isAlphaNumAscii(fwCountryCode[1]))
        return fwCountryCode;
    return "ZZ";
}

inline bool shouldForwardGeoToFirmware(const char *fwCountryCode, bool isStaRun)
{
    return isUnresolvedFirmwareCountry(fwCountryCode) && !isStaRun;
}

inline Locale appleLocale(const char *cc)
{
    if (!cc || !cc[0] || !cc[1])
        return Unknown;
    // IO80211InfraInterface::cc_locales, macOS 26.7 (25G229). JP maps to ETSI.
    static constexpr struct { char code[3]; Locale locale; } entries[] = {
        {"XB", FCC}, {"X0", FCC}, {"US", FCC},
        {"XA", ETSI}, {"X3", ETSI}, {"FR", ETSI}, {"DE", ETSI}, {"JP", ETSI}, {"IE", ETSI},
        {"KR", Korea}, {"X1", APAC}, {"X2", ROW}, {"ID", Indonesia}
    };
    for (const auto &entry : entries)
        if (cc[0] == entry.code[0] && cc[1] == entry.code[1])
            return entry.locale;
    return Unknown;
}

template <typename Byte>
inline void copyCountryCode(Byte (&dst)[3], const char *src)
{
    dst[0] = src ? src[0] : '\0';
    dst[1] = src && src[0] ? src[1] : '\0';
    dst[2] = '\0';
}

} // namespace ItlCountryLocale
