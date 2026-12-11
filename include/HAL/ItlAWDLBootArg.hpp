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

// -itlawdl149roc (optional, off by default): reach a 5 GHz channel the firmware's NVM
//   profile has no IBSS bit for (CN: 149) with the same AUX ROC the discovery channel
//   uses, receive-only. A standing GO there is refused (EBUSY, stage 6) and touching
//   149 with one tripped four firmware errors on 2026-12-11 09:45, so this keeps to the
//   control plane: the MAC stays promiscuous on the window and no data station is built.
inline bool itlAWDL149RocFlag()
{
    int value = 0;
    return PE_parse_boot_argn("-itlawdl149roc", &value, sizeof(value));
}

// -itlawdl149ok (optional, off by default): keep channel 149 in the channel capability list
//   IO80211AWDLPeerManager::configureValidAWDLChannels() reads, even in a regulatory domain
//   where ItlAWDLRegdom::awdlChannelAllowed() refuses it. Without this boot-arg 149 is left
//   out of that list under CN (and under the domains RTLAirLink lists), isValidChannel(149)
//   returns false and macOS schedules AWDL on 44 instead. The STA channel list is a different
//   ioctl and is never filtered. -itlawdl149roc is only useful together with this flag, since
//   macOS stops asking for 149 otherwise.
inline bool itlAWDL149AllowedFlag()
{
    int value = 0;
    return PE_parse_boot_argn("-itlawdl149ok", &value, sizeof(value));
}

// -itlawdlcoex (optional, off by default):
//   off (default): normal STA + AWDL concurrent mode (CN/00 uses IBSS-enabled 36/44, US uses 149)
//   on  (-itlawdlcoex or itlawdlcoex=1): dedicated single-link AWDL during active transfer --
//       suspend BE MLD STA link in firmware (active=0) and pause STA data TX while keeping WCL
//       connected, then reactivate STA link (active=1) automatically when transfer ends.
enum : uint32_t {
    kItlAWDLCoexTimeShare = 0,
    kItlAWDLCoexDedicated = 1,
};

inline uint32_t itlAWDLCoexMode()
{
    int value = 1;
    if (PE_parse_boot_argn("itlawdlcoex", &value, sizeof(value)))
        return value != 0 ? kItlAWDLCoexDedicated : kItlAWDLCoexTimeShare;
    value = 1;
    if (PE_parse_boot_argn("-itlawdlcoex", &value, sizeof(value)))
        return value != 0 ? kItlAWDLCoexDedicated : kItlAWDLCoexTimeShare;
    return kItlAWDLCoexTimeShare;
}

#endif
