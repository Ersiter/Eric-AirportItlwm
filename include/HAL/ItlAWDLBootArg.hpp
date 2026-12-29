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

// On BE (MLD), the AWDL switch also enables the standing listener.
inline bool itlAWDLStandingFlag()
{
    return itlAWDLEnabled();
}

inline bool itlAWDLIndoor44(unsigned channel)
{
    int value = 0;
    return channel == 44 && itlAWDLEnabled() &&
        PE_parse_boot_argn("-itlawdlindoor", &value, sizeof(value));
}

inline bool itlAWDLIbssFirst()
{
    int value = 0;
    return PE_parse_boot_argn("-itlawdlibssfirst", &value, sizeof(value));
}

inline bool itlAWDLLegacyBaFlag()
{
    int value = 0;
    return itlAWDLEnabled() || PE_parse_boot_argn("-itlawdllegacyba", &value, sizeof(value)) ||
        PE_parse_boot_argn("-itlawdlcoexbatx", &value, sizeof(value));
}

// MLD on 44 follows a scheduled peer on 149 with receive-only AUX ROC
// when the local profile permits listening but not IBSS. -itlawdl149roc
// also allows explicit control-channel requests outside that schedule.
inline bool itlAWDL149RocFlag()
{
    int value = 0;
    return PE_parse_boot_argn("-itlawdl149roc", &value, sizeof(value));
}

// -itlawdl149ok keeps 149 in the channel list even when the AWDL
// country filter would omit it. CN is already allowed by that filter.
// This does not override the radio's active channel or IBSS checks.
inline bool itlAWDL149AllowedFlag()
{
    int value = 0;
    return PE_parse_boot_argn("-itlawdl149ok", &value, sizeof(value));
}

// Share airtime by default. Dedicated mode also covers bulk reception on an advertised ASQUIC socket.
enum : uint32_t {
    kItlAWDLCoexTimeShare = 0,
    kItlAWDLCoexDedicated = 1,
};

static constexpr uint64_t kCoexResumeGapUs = 5000000ULL;

inline uint32_t itlAWDLCoexMode()
{
    int value = 0;
    return PE_parse_boot_argn("-itlawdlcoex", &value, sizeof(value)) ?
        kItlAWDLCoexDedicated : kItlAWDLCoexTimeShare;
}

#endif
