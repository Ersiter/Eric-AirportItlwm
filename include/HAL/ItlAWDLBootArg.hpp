#ifndef ItlAWDLBootArg_hpp
#define ItlAWDLBootArg_hpp

#include <pexpert/pexpert.h>

/*
 * -itlawdl alone turns on everything AirDrop needs; the single flags that were once listed one by one in the
 * boot-args (-itlawdllisten, -itlawdltx, -itlawdldata, -itlawdlpromisc, -itlawdlp2p, -itlawdlaw, -itlawdlhunt,
 * -itlawdlbaaccept, -itlawdllistener) still work for a test that wants one of them without
 * the rest.
 *
 * ForbiddenItlwm users already carry -itlawdliface (its "tell macOS the card can do AWDL" switch, the one every
 * working set of its flags contains) and -itlawdlcoexbatx (its Block Ack on transmit). Those two count as
 * -itlawdl and -itlawdllegacyba, so moving from ForbiddenItlwm to this driver keeps AirDrop switched on; the
 * other -itlawdlcoex* names are ForbiddenItlwm's internal steps and mean nothing here.
 */
// AirDrop needs the awdl0 interface this driver creates, which only the WCL targets (macOS 15, 26 and 27) have; on
// the others the listener would only cost airtime, so the switch is off whatever the boot-args say.
inline bool itlAWDLEnabled()
{
#ifdef ITL_AWDL_TARGET
    int value = 0;
    return PE_parse_boot_argn("-itlawdl", &value, sizeof(value)) ||
        PE_parse_boot_argn("-itlawdliface", &value, sizeof(value));
#else
    return false;
#endif
}

inline bool itlAWDLBootFlag(const char *single)
{
    int value = 0;
    return itlAWDLEnabled() || PE_parse_boot_argn(single, &value, sizeof(value));
}

// The native companion request creates llw0 for Sidecar and Continuity Camera.
inline bool itlAWDLLlwFlag()
{
    return itlAWDLEnabled();
}

// On BE (MLD), the AWDL switch also enables the standing GO listener.
inline bool itlAWDLStandingFlag()
{
    return itlAWDLEnabled();
}

inline bool itlAWDLLegacyBaFlag()
{
    int value = 0;
    return itlAWDLEnabled() || PE_parse_boot_argn("-itlawdllegacyba", &value, sizeof(value)) ||
        PE_parse_boot_argn("-itlawdlcoexbatx", &value, sizeof(value));
}

// -itlawdlcoex=0|1|2:
//   0 (default): tiered GO time-sharing (protect STA while idle; do not tear down GO mid-transfer)
//   1 (hybrid):  tighter 64 TU off-home GO dwell for light traffic, full 128 TU for bulk/Sidecar
//   2 (focused): pause STA infrastructure data TX during active AWDL transfer, restore STA+MLO after
enum : uint32_t {
    kItlAWDLCoexTimeShare = 0,
    kItlAWDLCoexHybrid = 1,
    kItlAWDLCoexDedicated = 2,
};

inline uint32_t itlAWDLCoexMode()
{
    uint32_t mode = kItlAWDLCoexTimeShare;
    if (PE_parse_boot_argn("-itlawdlcoex", &mode, sizeof(mode)))
        return mode <= kItlAWDLCoexDedicated ? mode : kItlAWDLCoexDedicated;
    return kItlAWDLCoexTimeShare;
}

#endif
