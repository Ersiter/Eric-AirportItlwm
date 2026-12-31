//
//  AirportItlwmAWDLInterface.cpp
//  AirportItlwm
//
//  awdl0 for macOS 14-27: the AWDL control plane and its data path.
//

#include "AirportItlwmV2.hpp"
#include "AirportItlwmAWDLInterface.hpp"
#include "../itlwm/hal_iwm/IwmAwdlRefill.hpp"
#include "AirportItlwmAWDLPlane.hpp"
#include "AirportItlwmAWDLTimeline.hpp"
#include "AirportItlwmSkywalkInterface.hpp"
#include "AirportItlwmSapInterface.hpp"
#include <HAL/ItlAWDLBootArg.hpp>
#include <HAL/ItlAWDLLegacyPolicy.hpp>
#include <HAL/ItlAwdlSchedulePolicy.hpp>
#include <HAL/ItlAWDLWindow.hpp>
#include <HAL/ItlAWDLPeerCounts.hpp>
#include <netinet/in.h>

#ifdef ITL_AWDL_TARGET
#include <net80211/ieee80211_priv.h>
#include <sys/_arc4random.h>
#include <HAL/ItlRangingExchange.hpp>

// Match the native-cache activity interval used by ForbiddenItlwm.
static constexpr uint64_t kPeerCacheActiveUs = 2000000;
// Without a frame from the peer for this long, go back to listening blindly.
static constexpr uint64_t kPeerStaleUs = 6000000;
static constexpr size_t kAWDLBulkFrameMin = 600;

// The protocol object is smaller than a proxy interface has any reason to be;
// the 88304-byte object of 518e5b96 could not boot. Data lives behind pointers.
static_assert(sizeof(AirportItlwmAWDLInterface) <= 32768, "AWDL protocol object stays small");

extern IOCommandGate *_fCommandGate;

OSDefineMetaClassAndStructors(AirportItlwmAWDLInterface, IO80211AWDLProtocol);
#ifdef AIRPORT_WCL
OSDefineMetaClassAndStructors(AirportItlwmLowLatencyEthernetInterface, AirportItlwmEthernetInterface);
#endif

extern "C" {
unsigned int awdlGetInterfaceId(IO80211SkywalkInterface *)
    __asm__("__ZN23IO80211SkywalkInterface14getInterfaceIdEv");
void awdlSetLowLatencyEnabled(IO80211SkywalkInterface *, bool)
    __asm__("__ZN23IO80211SkywalkInterface20setLowLatencyEnabledEb");
void awdlSetCompanionInterfaceId(IO80211SkywalkInterface *, unsigned int)
    __asm__("__ZN23IO80211SkywalkInterface23setCompanionInterfaceIdEj");
void awdlSetParentInterface(IO80211SkywalkInterface *, IO80211VirtualInterface *)
    __asm__("__ZN23IO80211SkywalkInterface18setParentInterfaceEP23IO80211VirtualInterface");
void awdlSetCompanionLowLatencySkywalkInterface(IO80211VirtualInterface *, IO80211SkywalkInterface *)
    __asm__("__ZN23IO80211VirtualInterface38setCompanionLowLatencySkywalkInterfaceEP23IO80211SkywalkInterface");
}

// The internal channel index keeps 5 GHz channel numbers distinct from 6 GHz.
static uint8_t awdlChannelIndex(ieee80211com *ic, unsigned number, unsigned band)
{
    if (band != IEEE80211_CHAN_6GHZ) {
        if (!number || number >= IEEE80211_CHAN_MAX ||
            (ic && IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[number])))
            return 0;
        return (uint8_t)number;
    }
    if (!ic || !ic->ic_awdl_listen_home)
        return 0;
    const unsigned index = ieee80211_ieee2chanidx(ic, number, band);
    if (!index || !isset(ic->ic_chan_active, index))
        return 0;
    const auto &channel = ic->ic_channels[index];
    if ((channel.ic_flags & (IEEE80211_CHAN_DFS | IEEE80211_CHAN_PASSIVE | IEEE80211_CHAN_NOADHOC)) ||
        (channel.ic_reg_flags & IEEE80211_CHAN_NO_HE))
        return 0;
    return (uint8_t)index;
}

#pragma mark - native table check

/*
 * This class overrides Apple's IO80211AWDLProtocol slot for slot. On a macOS build whose table moved,
 * IO80211 would call the wrong function in this object and panic, so awdl0 is only created when the
 * running table still has known functions at anchor slots spread over its whole length, its own pure
 * methods where expected, and ends where expected. Anchors as in ForbiddenItlwm's AWDLBuildGuard
 * (retropineaple/ForbiddenItlwm, GPL-2.0), checked against the AWDL-ABI reports of 25G229, 25G332 and
 * 25G342 (identical 568-slot tables) and of 24H232 (563 slots). Slots count from the address point.
 */
extern "C" {
extern const uintptr_t awdlNativeProtocolVtable[] __asm__("__ZTV19IO80211AWDLProtocol");
void awdlAnchorProtocolD1() __asm__("__ZN19IO80211AWDLProtocolD1Ev");
void awdlAnchorWakeFlags() __asm__("__ZN25IOSkywalkNetworkInterface21getSupportedWakeFlagsEPj");
void awdlAnchorInterfaceCCA() __asm__("__ZN23IO80211SkywalkInterface15setInterfaceCCAE18apple80211_channeli");
void awdlAnchorStatsDump() __asm__("__ZN23IO80211SkywalkInterface9statsDumpEv");
void awdlAnchorMIBdot11() __asm__("__ZN23IO80211SkywalkInterface20setInterfaceMIBdot11EP22apple80211_stat_reportP50apple80211_ManagementInformationBasedot11_counters");
void awdlAnchorVirtualInit() __asm__("__ZN23IO80211VirtualInterface4initEP17IO80211ControllerP10ether_addrjPKc");
#if !(__IO80211_TARGET == __MAC_14_4 || __IO80211_TARGET == __MAC_14_0)
void awdlAnchorSyncDPSStats() __asm__("__ZN23IO80211SkywalkInterface12syncDPSStatsEP26apple82011_postMessage_dps");
#endif
void awdlAnchorReserved15() __asm__("__ZN23IO80211VirtualInterface34_RESERVEDIO80211VirtualInterface15Ev");
void awdlAnchorPureVirtual() __asm__("___cxa_pure_virtual");
}

const char *AirportItlwmAWDLInterface::
nativeTableMismatch()
{
    struct Anchor { unsigned slot; uintptr_t expected; };
    const uintptr_t pure = reinterpret_cast<uintptr_t>(&awdlAnchorPureVirtual);
    const Anchor anchors[] = {
        {0, reinterpret_cast<uintptr_t>(&awdlAnchorProtocolD1)},
#if defined(ITL_SEQUOIA_24D_ABI)
        {297, reinterpret_cast<uintptr_t>(&awdlAnchorWakeFlags)},
        {379, reinterpret_cast<uintptr_t>(&awdlAnchorInterfaceCCA)},
        {414, pure},
        {419, reinterpret_cast<uintptr_t>(&awdlAnchorStatsDump)},
        {453, reinterpret_cast<uintptr_t>(&awdlAnchorVirtualInit)},
        {492, reinterpret_cast<uintptr_t>(&awdlAnchorReserved15)},
        {493, pure},
        {556, pure},
        {557, 0},
#elif __IO80211_TARGET == __MAC_15_2
        {299, reinterpret_cast<uintptr_t>(&awdlAnchorWakeFlags)},
        {380, reinterpret_cast<uintptr_t>(&awdlAnchorInterfaceCCA)},
        {415, pure},        // setMacAddress, pure in IO80211SkywalkInterface on macOS 15
        {420, reinterpret_cast<uintptr_t>(&awdlAnchorStatsDump)},
        {460, reinterpret_cast<uintptr_t>(&awdlAnchorVirtualInit)},
        {499, reinterpret_cast<uintptr_t>(&awdlAnchorReserved15)},
        {500, pure},        // first IO80211AWDLProtocol method
        {562, pure},        // last one
        {563, 0},
#elif __IO80211_TARGET == __MAC_14_4
        // 14.8.9 (23J631), 549 slots: 62 AWDL methods on top of a 487-slot
        // VirtualInterface. No syncDPSStats on this build.
        {297, reinterpret_cast<uintptr_t>(&awdlAnchorWakeFlags)},
        {379, reinterpret_cast<uintptr_t>(&awdlAnchorInterfaceCCA)},
        {386, reinterpret_cast<uintptr_t>(&awdlAnchorMIBdot11)},
        {420, reinterpret_cast<uintptr_t>(&awdlAnchorStatsDump)},
        {446, reinterpret_cast<uintptr_t>(&awdlAnchorVirtualInit)},
        {484, reinterpret_cast<uintptr_t>(&awdlAnchorReserved15)},
        {485, pure},        // first IO80211AWDLProtocol method
        {546, pure},        // last one
        {547, 0},
#elif __IO80211_TARGET == __MAC_14_0
        // 14.0-14.3 has no setInfraSpecificFrameStats declaration, so this
        // build's table is one slot shorter from that method on. No local KDK
        // for the range: these anchors only confirm the expected 14.0 shape, and
        // a different table keeps AWDL off.
        {297, reinterpret_cast<uintptr_t>(&awdlAnchorWakeFlags)},
        {379, reinterpret_cast<uintptr_t>(&awdlAnchorInterfaceCCA)},
        {386, reinterpret_cast<uintptr_t>(&awdlAnchorMIBdot11)},
        {419, reinterpret_cast<uintptr_t>(&awdlAnchorStatsDump)},
        {445, reinterpret_cast<uintptr_t>(&awdlAnchorVirtualInit)},
        {483, reinterpret_cast<uintptr_t>(&awdlAnchorReserved15)},
        {484, pure},        // first IO80211AWDLProtocol method
        {545, pure},        // last one
        {546, 0},
#elif defined(ITL_MACOS27)
        // 27.2.1 (26B131), 579 slots: IOSkywalkNetworkInterface gained five IPsec virtuals at slot 323 and
        // IO80211SkywalkInterface / IO80211VirtualInterface three and two more of their own.
        {300, reinterpret_cast<uintptr_t>(&awdlAnchorWakeFlags)},
        {386, reinterpret_cast<uintptr_t>(&awdlAnchorInterfaceCCA)},
        {426, reinterpret_cast<uintptr_t>(&awdlAnchorStatsDump)},
        {468, reinterpret_cast<uintptr_t>(&awdlAnchorSyncDPSStats)},
        {514, reinterpret_cast<uintptr_t>(&awdlAnchorReserved15)},
        {515, pure},        // first IO80211AWDLProtocol method
        {578, pure},        // last one
        {579, 0},
#else
        {300, reinterpret_cast<uintptr_t>(&awdlAnchorWakeFlags)},
        {380, reinterpret_cast<uintptr_t>(&awdlAnchorInterfaceCCA)},
        {420, reinterpret_cast<uintptr_t>(&awdlAnchorStatsDump)},
        {460, reinterpret_cast<uintptr_t>(&awdlAnchorSyncDPSStats)},
        {504, reinterpret_cast<uintptr_t>(&awdlAnchorReserved15)},
        {505, pure},        // first IO80211AWDLProtocol method
        {567, pure},        // last one
        {568, 0},
#endif
    };
    const uintptr_t *slots = awdlNativeProtocolVtable + 2;
    for (const Anchor &a : anchors)
        if (slots[a.slot] != a.expected)
            return a.expected ? "blocked: IO80211AWDLProtocol table differs" :
                "blocked: IO80211AWDLProtocol table is longer than expected";
    return nullptr;
}

// The framework frees mExpansionData[2]->fRegistrationInfo with kfree_type when an interface is stopped (Tahoe
// IOSkywalkFamily: deregisterNetworkInterface and deregisterEthernetInterface null-check the pointer, then free it as a typed
// 288-byte / Ethernet object). Our own IOMalloc'd records are in other zones. In a normal run registerEthernetInterface
// replaces them with typed copies; when it was never reached, stop() would free ours. So: if the pointer is still ours, take
// it out before stop(), and release our buffers ourselves afterwards.
static void takeOutOwnRegistrationInfo(IOSkywalkNetworkInterface *netIf, IOSkywalkEthernetInterface *ethIf, void *ownNet, void *ownEth)
{
    if (netIf && netIf->mExpansionData && ownNet && netIf->mExpansionData->fRegistrationInfo == ownNet)
        netIf->mExpansionData->fRegistrationInfo = nullptr;
    if (ethIf && ethIf->mExpansionData2 && ownEth && ethIf->mExpansionData2->fRegistrationInfo == ownEth)
        ethIf->mExpansionData2->fRegistrationInfo = nullptr;
}

static void freeOwnRegistrationInfo(void *&ownNet, void *&ownEth)
{
    if (ownNet) IOFree(ownNet, sizeof(IOSkywalkNetworkInterface::RegistrationInfo));
    if (ownEth) IOFree(ownEth, sizeof(IOSkywalkEthernetInterface::RegistrationInfo));
    ownNet = ownEth = nullptr;
}

#define AWDL_LOG(fmt, ...) XYLogE("AWDL %s: " fmt "\n", __FUNCTION__, ##__VA_ARGS__)

static bool awDataAllowed();
static bool awTxAllowed();
static uint64_t hostUs();
static const uint64_t kNdSeedIntervalUs = 30 * 1000000ULL;

#pragma mark - llw0 BSD interface

#ifdef AIRPORT_WCL
void AirportItlwmLowLatencyEthernetInterface::
setLowLatencyAddress(const ether_addr &mac)
{
    memcpy(&fMac, &mac, sizeof(fMac));
    memcpy(fUniqueId, mac.octet, sizeof(mac.octet));
    fUniqueId[6] = kAirportItlwmLowLatencyInterfaceId;
}

bool AirportItlwmLowLatencyEthernetInterface::
initIfnetParams(struct ifnet_init_params *params)
{
    setProperty(kIOMACAddress, (void *)&fMac, kIOEthernetAddressSize);
    setProperty("HiddenInterface", kOSBooleanTrue);
    if (!AirportItlwmEthernetInterface::initIfnetParams(params))
        return false;
    params->uniqueid = fUniqueId;
    params->uniqueid_len = sizeof(fUniqueId);
    return true;
}

IOReturn AirportItlwmLowLatencyEthernetInterface::
attachToDataLinkLayer(IOOptionBits options, void *parameter)
{
    IOReturn ret = AirportItlwmEthernetInterface::attachToDataLinkLayer(options, parameter);
    if (ret == kIOReturnSuccess && getIfnet())
        ifnet_set_lladdr(getIfnet(), &fMac, sizeof(fMac));
    fBSDRegistrationResult = ret;
    __atomic_store_n(&fBSDRegistrationComplete, true, __ATOMIC_RELEASE);
    if (_fCommandGate)
        _fCommandGate->commandWakeup(this);
    return ret;
}

IOReturn AirportItlwmLowLatencyEthernetInterface::
getInterfaceAddress(IOEthernetAddress *addr)
{
    memcpy(addr, &fMac, sizeof(fMac));
    return kIOReturnSuccess;
}

bool AirportItlwmLowLatencyEthernetInterface::
setLinkState(IO80211LinkState state)
{
    if (!getIfnet())
        return false;
    return ifnet_set_flags(getIfnet(),
        state == kIO80211NetworkLinkUp ? IFF_RUNNING : 0, IFF_RUNNING) == 0;
}

SInt32 AirportItlwmLowLatencyEthernetInterface::
performCommand(IONetworkController *controller, unsigned long cmd, void *arg0, void *arg1)
{
    if (cmd == SIOCSIFFLAGS) {
        auto *driver = OSDynamicCast(AirportItlwm, getController());
        auto *llw = OSDynamicCast(AirportItlwmLowLatencyInterface, getProvider());
        if (driver && driver->fHalService && llw) {
            ifnet_t ifp = getIfnet();
            bool up = ifp && (ifnet_flags(ifp) & IFF_UP) &&
                driver->fHalService->get80211Controller()->ic_state == IEEE80211_S_RUN;
            if (!setLinkState(up ? kIO80211NetworkLinkUp : kIO80211NetworkLinkDown))
                return EIO;
            llw->setRunningState(up);
            llw->reportLinkStatus(up ? 3 : 1, up ? 0x80 : 0);
        }
        return 0;
    }
    return AirportItlwmEthernetInterface::performCommand(controller, cmd, arg0, arg1);
}

UInt32 AirportItlwmLowLatencyEthernetInterface::
outputLowLatency(mbuf_t packet, void *)
{
    AirportItlwm *controller = OSDynamicCast(AirportItlwm, getController());
    if (!controller) {
#ifdef DEBUG
        XYLog("%s: missing controller\n", __FUNCTION__);
#endif
        if (packet)
            mbuf_freem(packet);
        return kIOReturnOutputDropped;
    }
    auto *ic = controller->fHalService->get80211Controller();
    if (!ic || !ic->ic_awdl_llw_tx || !controller->fAWDLIf || !_fCommandGate) {
#ifdef DEBUG
        XYLog("%s: LLW not ready\n", __FUNCTION__);
#endif
        if (controller->fLLWBsdIf && controller->fLLWBsdIf->getIfnet())
            ifnet_stat_increment_out(controller->fLLWBsdIf->getIfnet(), 0, 0, 1);
        if (packet)
            mbuf_freem(packet);
        return kIOReturnOutputDropped;
    }
    IOReturn result = _fCommandGate->runAction(
        [](OSObject *target, void *pkt, void *sender, void *, void *) -> IOReturn {
            auto *driver = static_cast<AirportItlwm *>(target);
            auto *llw = driver->fLLWBsdIf;
            if (!driver->fAWDLIf || !llw || llw != sender ||
                !llw->bsdRegistrationComplete() ||
                llw->bsdRegistrationResult() != kIOReturnSuccess)
                return kIOReturnNotReady;
            return driver->fAWDLIf->enqueueLowLatencyData((mbuf_t)pkt) ?
                kIOReturnSuccess : kIOReturnNoSpace;
        }, packet, this);
    if (result != kIOReturnSuccess)
        mbuf_freem(packet);
    return result == kIOReturnSuccess ? kIOReturnOutputSuccess : kIOReturnOutputDropped;
}

#endif

void AirportItlwmAWDLInterface::
clearNeighborSeeds()
{
    memset(fNdPeers, 0, sizeof(fNdPeers));
}

/*
 * XNU's IFEF_AWDL forces IFEF_IPV6_ND6ALT, and ifnet_set_eflags refuses to clear it. awdl0 therefore has no
 * fe80::/64 route and does no neighbour discovery of its own: its entries are meant to come from wifip2pd. On this
 * driver none was ever installed, so an iPhone's SYN to port 8770 arrived and the SYN-ACK died in ip6_output
 * (ping6 to the peer: "No route to host"; adding the route and the entry by hand made the frames flow).
 * A neighbour solicitation from the peer creates such an entry inside the kernel (nd6_ns_input ->
 * nd6_cache_lladdr: REACHABLE with no expiry on an ND6ALT interface), host route included. So when the first IPv6
 * frame of a peer arrives, one is built from it and handed to the stack ahead of the frame. m starts with the
 * Ethernet header.
 */
void AirportItlwmAWDLInterface::
seedNeighbor(mbuf_t m)
{
    uint8_t head[14 + 40 + 1];
    if (mbuf_pkthdr_len(m) < sizeof(head) || mbuf_copydata(m, 0, sizeof(head), head))
        return;
    if (head[12] != 0x86 || head[13] != 0xdd)
        return;
    const uint8_t *peerMac = head + 6, *ip6 = head + 14;
    const uint8_t *peerLL = ip6 + 8;
    // Neighbour discovery of the peer itself, or a source that is not link-local, teaches nothing.
    if ((ip6[0] >> 4) != 6 || IEEE80211_IS_MULTICAST(peerMac) || IEEE80211_ADDR_EQ(peerMac, &fMac) ||
        peerLL[0] != 0xfe || (peerLL[1] & 0xc0) != 0x80 ||
        (ip6[6] == 58 && head[14 + 40] >= 133 && head[14 + 40] <= 137))
        return;
    seedNeighborAddress(peerMac, peerLL, false);
}

void AirportItlwmAWDLInterface::
refreshNeighbor(const uint8_t *mac)
{
    // The system can remove the /128 when a peer goes absent. Replay only
    // a binding learned on this link, including non-EUI-64 IPv6 addresses.
    for (const auto &entry : fNdPeers) {
        if (entry.us && IEEE80211_ADDR_EQ(entry.mac, mac)) {
            const NdPeer saved = entry;
            seedNeighborAddress(saved.mac, saved.linkLocal, true);
            return;
        }
    }
}

void AirportItlwmAWDLInterface::
seedNeighborAddress(const uint8_t *peerMac, const uint8_t *peerLL, bool refresh)
{
    const uint64_t now = hostUs();
    NdPeer *slot = nullptr, *oldest = &fNdPeers[0];
    for (auto &entry : fNdPeers) {
        if (entry.us && IEEE80211_ADDR_EQ(entry.mac, peerMac))
            slot = &entry;
        if (entry.us < oldest->us)
            oldest = &entry;
    }
    if (slot && !memcmp(slot->linkLocal, peerLL, sizeof(slot->linkLocal)) &&
        now - slot->us < (refresh ? kPeerStaleUs : kNdSeedIntervalUs)) {
        this->fNdSeedSkipped++;
        return;
    }
    ifnet_t ifp = getBSDInterface();
    if (!ifp || !dataPlaneActive())
        return;

    // Our own link-local address, as the kernel holds it (it keeps the interface index inside the address).
    uint8_t ownLL[16] = {};
    bool haveOwn = false;
    ifaddr_t *addresses = nullptr;
    if (ifnet_get_address_list_family(ifp, &addresses, AF_INET6) == 0 && addresses) {
        for (ifaddr_t *a = addresses; *a && !haveOwn; a++) {
            struct sockaddr_in6 sin6 = {};
            if (ifaddr_address(*a, (struct sockaddr *)&sin6, sizeof(sin6)) == 0 && sin6.sin6_family == AF_INET6 &&
                sin6.sin6_addr.s6_addr[0] == 0xfe && (sin6.sin6_addr.s6_addr[1] & 0xc0) == 0x80) {
                memcpy(ownLL, &sin6.sin6_addr, sizeof(ownLL));
                ownLL[2] = ownLL[3] = 0;
                haveOwn = true;
            }
        }
        ifnet_free_address_list(addresses);
    }
    if (!haveOwn || !memcmp(ownLL, peerLL, sizeof(ownLL))) {
        this->fNdSeedFailed++;
        return;
    }

    uint8_t ns[14 + 40 + 32] = {};
    memcpy(ns, &fMac, 6);
    memcpy(ns + 6, peerMac, 6);
    ns[12] = 0x86;
    ns[13] = 0xdd;
    uint8_t *ip = ns + 14, *icmp = ip + 40;
    ip[0] = 0x60;
    ip[5] = 32;                         // payload length
    ip[6] = 58;                         // ICMPv6
    ip[7] = 255;                        // hop limit, as neighbour discovery requires
    memcpy(ip + 8, peerLL, 16);
    memcpy(ip + 24, ownLL, 16);
    icmp[0] = 135;                      // neighbour solicitation
    memcpy(icmp + 8, ownLL, 16);        // for our address
    icmp[24] = 1;                       // option: source link-layer address
    icmp[25] = 1;
    memcpy(icmp + 26, peerMac, 6);
    uint32_t sum = 32 + 58;             // upper-layer length and next header of the pseudo header
    for (unsigned i = 0; i < 32; i += 2)
        sum += (ip[8 + i] << 8) | ip[9 + i];
    for (unsigned i = 0; i < 32; i += 2)
        sum += (icmp[i] << 8) | icmp[i + 1];
    while (sum >> 16)
        sum = (sum & 0xffff) + (sum >> 16);
    icmp[2] = (uint8_t)(~sum >> 8);
    icmp[3] = (uint8_t)(~sum);

    mbuf_t pkt = nullptr;
    if (mbuf_gethdr(MBUF_DONTWAIT, MBUF_TYPE_DATA, &pkt) || !pkt) {
        this->fNdSeedFailed++;
        return;
    }
    if (mbuf_copyback(pkt, 0, sizeof(ns), ns, MBUF_DONTWAIT)) {
        mbuf_freem(pkt);
        this->fNdSeedFailed++;
        return;
    }
    mbuf_pkthdr_setlen(pkt, sizeof(ns));
    mbuf_pkthdr_setrcvif(pkt, ifp);
    const bool delivered = fDataPlane->deliverRx(pkt);
    mbuf_freem(pkt);
    if (!delivered) {
        this->fNdSeedFailed++;
        return;
    }
    // Do not suppress the next attempt when Skywalk was full.
    for (auto &entry : fNdPeers) {
        if (entry.us && !memcmp(entry.linkLocal, peerLL, sizeof(entry.linkLocal))) {
            entry.us = 0;
            if (!slot)
                slot = &entry;
        }
    }
    if (!slot)
        slot = oldest;
    memcpy(slot->mac, peerMac, sizeof(slot->mac));
    memcpy(slot->linkLocal, peerLL, sizeof(slot->linkLocal));
    slot->us = now;
    this->fNdSeeded++;
    ifnet_stat_increment_in(ifp, 1, sizeof(ns), 0);
    this->publishDataState();
}

// What arrives on awdl0, as the stack sees it: the last frames, with the IPv6 header and the TCP flags or the ICMPv6
// type decoded. A peer that never sends neighbour discovery, or whose SYN is retried, shows here.
void AirportItlwmAWDLInterface::
recordRxIp(mbuf_t m)
{
    constexpr size_t udpPayload = 14 + 40 + 8;
    constexpr size_t dnsHeaderLength = 12;
    uint8_t h[udpPayload + dnsHeaderLength] = {};
    size_t length = mbuf_pkthdr_len(m), n = length < sizeof(h) ? length : sizeof(h);
    if (n < 14 || mbuf_copydata(m, 0, n, h))
        return;
    const bool group = IEEE80211_IS_MULTICAST(h);
    if (group)
        this->fRxGroupData++;
    uint32_t sequence = __sync_add_and_fetch(&this->fRxIpCount, 1);
    auto *r = &this->fRxIp[(sequence - 1) % AirportItlwmAWDLInterface::kRxIpRecords];
    __atomic_store_n(&r->sequence, 0, __ATOMIC_RELEASE);
    r->us = hostUs();
    memcpy(r->dst, h, 6);
    memcpy(r->src, h + 6, 6);
    r->ethType = (uint16_t)((h[12] << 8) | h[13]);
    r->len = (uint16_t)(length > 0xffff ? 0xffff : length);
    r->nextHeader = r->type = r->flags = 0;
    r->dnsQr = 0;
    r->srcPort = r->dstPort = 0;
    if (r->ethType == 0x86dd && n >= 14 + 40) {
        r->nextHeader = h[14 + 6];
        if (r->nextHeader == 6 && n >= 14 + 40 + 14) {
            r->srcPort = (uint16_t)((h[54] << 8) | h[55]);
            r->dstPort = (uint16_t)((h[56] << 8) | h[57]);
            r->flags = h[14 + 40 + 13];
        } else if (r->nextHeader == 17 && n >= 14 + 40 + 4) {
            r->srcPort = (uint16_t)((h[54] << 8) | h[55]);
            r->dstPort = (uint16_t)((h[56] << 8) | h[57]);
            if (group && r->dstPort == 5353) {
                this->fRxGroupUdp5353++;
                if (n >= udpPayload + dnsHeaderLength &&
                    ((h[58] << 8) | h[59]) >= 8 + dnsHeaderLength) {
                    memcpy(r->ip6Dst, h + 14 + 24, sizeof(r->ip6Dst));
                    r->dnsQr = (h[udpPayload + 2] & 0x80) ? 2 : 1;
                }
            }
        } else if (r->nextHeader == 58 && n > 14 + 40) {
            r->type = h[14 + 40];
        }
    }
    __atomic_store_n(&r->sequence, sequence, __ATOMIC_RELEASE);
}

bool AirportItlwmAWDLPlane::
duplicateRx(const RxIdentity &frame, bool retry)
{
    static_assert(kRxHistory == IEEE80211_BA_MAX_WINSZ, "AWDL BA window");
    static_assert(sizeof(RxIdentity) == 10, "RxIdentity must have no padding");
    if (retry) {
        for (unsigned i = 0; i < kRxHistory && i < fRxNext; ++i) {
            if (!memcmp(&fRxHistory[i], &frame, sizeof(frame)))
                return true;
        }
    }
    fRxHistory[fRxNext++ % kRxHistory] = frame;
    return false;
}

struct ItlRangingKeys {
    ItlRangingExchange entries[ItlRangingApple::MaxStartPeers];

    ItlRangingExchange *find(const uint8_t *mac)
    {
        for (auto &key : entries)
            if (key.state != ItlRangingExchange::State::Empty && !memcmp(key.peer, mac, 6))
                return &key;
        return nullptr;
    }
};

static void removeRangingKey(ItlHalService *hal, ItlRangingExchange &key)
{
    if (key.state == ItlRangingExchange::State::Ready) {
        ItlFtm::PeerKey remove = {};
        memcpy(remove.source, key.local, 6);
        memcpy(remove.peer, key.peer, 6);
        hal->setFtmKey(remove);
    }
    ItlFtm::erase(&key, sizeof(key));
}

void AirportItlwmAWDLInterface::
clearRangingKeys()
{
    if (!fRangingKeys)
        return;
    for (auto &key : fRangingKeys->entries)
        if (key.state != ItlRangingExchange::State::Empty)
            removeRangingKey(fController->fHalService, key);
    if (fAWRunning)
        updatePeerChannels(fController->fHalService->get80211Controller(), hostUs());
}

int AirportItlwmAWDLInterface::
beginRangingKey(const uint8_t *address, const uint8_t *hex, bool authenticator, uint8_t channel)
{
    if (!fAWRunning || !fTxTimer || !awTxAllowed() || !awDataAllowed() ||
        !ItlRangingApple::validMac(fMac.octet) || !memcmp(address, fMac.octet, 6))
        return ENXIO;
    if (!fRangingKeys) {
        fRangingKeys = new ItlRangingKeys{};
        if (!fRangingKeys)
            return ENOMEM;
    }
    auto *key = fRangingKeys->find(address);
    if (!key) {
        for (auto &candidate : fRangingKeys->entries)
            if (candidate.state == ItlRangingExchange::State::Empty ||
                candidate.state == ItlRangingExchange::State::Failed) {
                key = &candidate;
                break;
            }
    }
    if (!key || key->pending())
        return EBUSY;
    removeRangingKey(fController->fHalService, *key);
    const auto now = hostUs();
    key->start(fMac.octet, address, hex, authenticator, now);
    key->channel = channel;
    updatePeerChannels(fController->fHalService->get80211Controller(), now);
    XYLog("FTM key exchange started auth=%u channel=%u\n", authenticator, channel);
    if (authenticator)
        kickDataTx(now, address, ItlRangingExchange::Header);
    return 0;
}

int AirportItlwmAWDLInterface::
rangingKeyStatus(const uint8_t *address, const uint8_t *material, uint16_t length) const
{
    auto *key = fRangingKeys ? fRangingKeys->find(address) : nullptr;
    if (!key)
        return ENOENT;
    if (key->state != ItlRangingExchange::State::Ready || hostUs() >= key->deadline ||
        memcmp(key->local, fMac.octet, 6))
        return ENXIO;
    if (length == 32)
        return timingsafe_bcmp(material, key->pmk, 32) ? EINVAL : 0;
    if (length == 64) {
        uint8_t diff = 0;
        for (unsigned i = 0; i < length; ++i) {
            const auto c = material[i];
            if ((c < '0' || c > '9') && ((c | 32) < 'a' || (c | 32) > 'f'))
                return EINVAL;
            diff |= key->digit(c) ^ ((key->pmk[i/2] >> ((i & 1) ? 0 : 4)) & 15);
        }
        return diff ? EINVAL : 0;
    }
    return length ? EINVAL : 0;
}

void AirportItlwmAWDLInterface::
finishRangingKey(ItlRangingExchange &key, bool verified)
{
    ItlFtm::PeerKey install = {};
    memcpy(install.source, key.local, 6);
    memcpy(install.peer, key.peer, 6);
    int error = ETIMEDOUT;
    if (verified && !memcmp(key.local, fMac.octet, 6)) {
        install.cipher = 0; // IWL_LOCATION_CIPHER_CCMP_128
        install.tkLength = 16;
        memcpy(install.tk, key.ptk.tk, install.tkLength);
        error = fController->fHalService->setFtmKey(install);
        ItlFtm::erase(install.tk, sizeof(install.tk));
    }
    if (error) {
        ItlFtm::erase(&key, sizeof(key));
        memcpy(key.peer, install.peer, 6);
        key.state = ItlRangingExchange::State::Failed;
    } else {
        key.state = ItlRangingExchange::State::Ready;
        key.deadline = hostUs() + 5000000;
        ItlFtm::erase(key.ptk.tk, sizeof(key.ptk.tk));
        ItlFtm::erase(key.snonce, sizeof(key.snonce));
        if (key.authenticator)
            ItlFtm::erase(&key.ptk, sizeof(key.ptk));
    }
    XYLog("FTM key exchange complete error=%d\n", error);
    auto *infra = static_cast<AirportItlwmSkywalkInterface *>(fController->fNetIf);
    if (infra)
        infra->rangingAuthResult(install.peer, !error);
}

bool AirportItlwmAWDLInterface::
receiveRangingKey(mbuf_t m, size_t offset, const uint8_t *source)
{
    auto *key = fRangingKeys->find(source);
    if (!key || !key->deadline || memcmp(key->local, fMac.octet, 6))
        return false;
    uint8_t frame[ItlRangingExchange::Header + ItlRangingExchange::MaxData];
    const size_t length = mbuf_pkthdr_len(m) - offset;
    const auto now = hostUs();
    if (length <= sizeof(frame) && !mbuf_copydata(m, offset, length, frame) &&
        key->receive(frame, length, now)) {
        XYLog("FTM key received state=%u\n", unsigned(key->state));
        if (key->state == ItlRangingExchange::State::Ready && !key->repeatM4)
            finishRangingKey(*key, true);
        else
            kickDataTx(now, key->peer, ItlRangingExchange::Header);
    }
    ItlFtm::erase(frame, sizeof(frame));
    return true;
}

int AirportItlwmAWDLInterface::
receiveData(mbuf_t m, ieee80211com *ic, const ieee80211_rxinfo *rxi)
{
    if (fRangingKeys && fAWRunning && mbuf_len(m) >= sizeof(ieee80211_frame)) {
        const auto *wh = mtod(m, const struct ieee80211_frame *);
        const size_t header = ieee80211_get_hdrlen(wh);
        static const uint8_t snap[] = {0xaa,0xaa,3,0,0,0,0x88,0x8e};
        uint8_t llc[sizeof(snap)];
        if (mbuf_pkthdr_len(m) >= header + sizeof(llc) + ItlRangingExchange::Header &&
            !(wh->i_fc[1] & (IEEE80211_FC1_DIR_MASK | IEEE80211_FC1_PROTECTED | IEEE80211_FC1_MORE_FRAG)) &&
            !memcmp(wh->i_addr1, fMac.octet, 6) && !(wh->i_seq[0] & 15) &&
            !mbuf_copydata(m, header, sizeof(llc), llc) && !memcmp(llc, snap, sizeof(llc)) &&
            receiveRangingKey(m, header + sizeof(llc), wh->i_addr2)) {
            mbuf_freem(m);
            return 1;
        }
    }
    if (!awDataAllowed() || !dataPlaneActive())
        return 0;
    if (mbuf_pullup(&m, mbuf_pkthdr_len(m) < 64 ? mbuf_pkthdr_len(m) : 64) != 0 || !m) {
        fDataRxBad++;
        return 1;   // mbuf_pullup freed it
    }
    if (ic && ic->ic_awdl_crypto &&
        (mtod(m, struct ieee80211_frame *)->i_fc[1] & IEEE80211_FC1_PROTECTED)) {
        int err = ic->ic_awdl_crypto(ic, &m, 0);
        if (err || !m) {
            fDataRxBad++;
            if (m)
                mbuf_freem(m);
            return 1;
        }
    }
    const uint8_t *p = (const uint8_t *)mbuf_data(m);
    size_t len = mbuf_len(m);
    const struct ieee80211_frame *wh = (const struct ieee80211_frame *)p;
    size_t hdr = sizeof(*wh);
    const auto notePeer = [&](const uint8_t *source) {
        const uint8_t channel = ic && ic->ic_awdl_listen_home && rxi ?
            awdlChannelIndex(ic, rxi->rxi_chan, rxi->rxi_band) : 0;
        if (channel && !(ic->ic_channels[channel].ic_flags & (IEEE80211_CHAN_DFS | IEEE80211_CHAN_NOADHOC)))
            notePeerChannel(source, channel);
    };
    static const uint8_t kSnap[6] = { 0xaa, 0xaa, 0x03, 0x00, 0x17, 0xf2 };
    static const uint8_t kLlwSnap[6] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00 };
#ifdef AIRPORT_WCL
    auto *llw = fController ? fController->fLLWBsdIf : nullptr;
    ifnet_t llwIf = llw && llw->bsdRegistrationComplete() &&
        llw->bsdRegistrationResult() == kIOReturnSuccess ? llw->getIfnet() : nullptr;
#else
    // Sonoma: this build has no llw0 companion interface.
    ifnet_t llwIf = nullptr;
#endif
    ifnet_t awdlIf = getBSDInterface();
    // A-MSDU subframes share one over-the-air timestamp, including hardware splits.
    uint32_t rxTsf = rxi && !rxi->rxi_subframe && !IEEE80211_IS_MULTICAST(wh->i_addr1) ?
        rxi->rxi_tstamp : 0;
    uint8_t transmitter[IEEE80211_ADDR_LEN];
    IEEE80211_ADDR_COPY(transmitter, wh->i_addr2);
    const auto deliver = [&](mbuf_t frame, const uint8_t *ethernetHeader) {
        const bool submitted = fDataPlane->deliverRx(frame);
        if (submitted && IEEE80211_ADDR_EQ(ethernetHeader, &fMac)) {
            const uint64_t rxNowUs = hostUs();
            const uint8_t *peerAddr = ethernetHeader + IEEE80211_ADDR_LEN;
            const uint8_t rxChan = ic && rxi ?
                awdlChannelIndex(ic, rxi->rxi_chan, rxi->rxi_band) : 0;
            const size_t length = mbuf_pkthdr_len(frame);
            const bool direct = IEEE80211_ADDR_EQ(transmitter, peerAddr);
            uint8_t header[ItlAWDL::BulkRx::Header];
            const bool bulk = fTrackBulkRx && direct && length >= kAWDLBulkFrameMin &&
                mbuf_copydata(frame, 0, sizeof(header), header) == 0;
            notePeerData(peerAddr, rxNowUs, length, true, rxChan,
                direct ? rxTsf : 0, bulk ? header : nullptr);
            rxTsf = 0;
            if (fNativePeerCache)
                notePeerCacheData(peerAddr, rxNowUs);
        }
        // Wake queued replies only after the new unicast observation is visible.
        notePeer(ethernetHeader + IEEE80211_ADDR_LEN);
        mbuf_freem(frame);
        if (!submitted)
            publishDataState();
    };
    const bool hasQos = ieee80211_has_qos(wh);
    if (hasQos) {
        hdr = ieee80211_get_hdrlen(wh);
        if (len < hdr) {
            fDataRxBad++;
            mbuf_freem(m);
            return 1;
        }
    }
    const uint16_t qos = hasQos ? ieee80211_get_qos(wh) : 0;
    if (!IEEE80211_IS_MULTICAST(wh->i_addr1)) {
        AirportItlwmAWDLPlane::RxIdentity frame;
        memcpy(frame.source, wh->i_addr2, sizeof(frame.source));
        memcpy(&frame.seqControl, wh->i_seq, sizeof(frame.seqControl));
        frame.tid = hasQos ? qos & IEEE80211_QOS_TID : IEEE80211_QOS_TID + 1;
        frame.subframe = rxi ? rxi->rxi_subframe : 0;
        if (fDataPlane->duplicateRx(frame, wh->i_fc[1] & IEEE80211_FC1_RETRY)) {
            fDataRxDuplicate++;
            mbuf_freem(m);
            return 1;
        }
    }
    if (qos & IEEE80211_QOS_AMSDU) {
        bool deliveredAWDL = false;
        size_t offset = hdr, total = mbuf_pkthdr_len(m);
        while (offset + 22 <= total) {
            uint8_t subhdr[30];
            if (mbuf_copydata(m, offset, 22, subhdr) != 0) {
                fDataRxBad++;
                break;
            }
            size_t sublen = (subhdr[12] << 8) | subhdr[13];
            if (sublen < 8 || offset + 14 + sublen > total) {
                fDataRxBad++;
                break;
            }
            const bool lowLatency = memcmp(subhdr + 14, kLlwSnap, sizeof(kLlwSnap)) == 0;
            const size_t payloadOffset = lowLatency ? 22 : 30;
            const size_t consumed = 14 + sublen;
            bool validSubframe = !lowLatency;
            if (lowLatency) {
                validSubframe = (llwIf != nullptr);
            } else {
                validSubframe = sublen >= 16 &&
                    memcmp(subhdr + 14, kSnap, sizeof(kSnap)) == 0 &&
                    subhdr[20] == 0x08 && subhdr[21] == 0x00 &&
                    mbuf_copydata(m, offset + 22, 8, subhdr + 22) == 0 &&
                    subhdr[22] == 0x03 &&
                    (subhdr[23] == 0x00 || subhdr[23] == 0x04) &&
                    subhdr[26] == 0x00 && subhdr[27] == 0x00;
            }
            if (!validSubframe) {
                fDataRxBad++;
                offset += (consumed + 3) & ~size_t(3);
                continue;
            }
            ifnet_t inputIf = lowLatency ? llwIf : awdlIf;
            mbuf_t sub = nullptr;
            if (mbuf_gethdr(MBUF_DONTWAIT, MBUF_TYPE_DATA, &sub) || !sub) {
                fDataRxNoBuf++;
                break;
            }
            uint8_t eh[14];
            memcpy(eh, subhdr, 12);
            eh[12] = lowLatency ? subhdr[20] : subhdr[28];
            eh[13] = lowLatency ? subhdr[21] : subhdr[29];
            int err = mbuf_copyback(sub, 0, sizeof(eh), eh, MBUF_DONTWAIT);
            size_t payload = sublen - (lowLatency ? 8 : 16);
            uint8_t chunk[512];
            for (size_t pos = 0; !err && pos < payload;) {
                size_t n = MIN(sizeof(chunk), payload - pos);
                err = mbuf_copydata(m, offset + payloadOffset + pos, n, chunk);
                if (!err)
                    err = mbuf_copyback(sub, sizeof(eh) + pos, n, chunk, MBUF_DONTWAIT);
                pos += n;
            }
            if (err) {
                mbuf_freem(sub);
                fDataRxBad++;
                break;
            }
            mbuf_pkthdr_setlen(sub, sizeof(eh) + payload);
            if (inputIf)
                mbuf_pkthdr_setrcvif(sub, inputIf);
            if (lowLatency) {
                notePeer(eh + 6);
            } else {
                deliveredAWDL = true;
                fDataRx++;
                fDataRxLastLen = (uint32_t)mbuf_pkthdr_len(sub);
                fDataRxLastType = (uint16_t)((eh[12] << 8) | eh[13]);
                seedNeighbor(sub);
                recordRxIp(sub);
            }
            if (inputIf)
                ifnet_stat_increment_in(inputIf, 1, (u_int32_t)mbuf_pkthdr_len(sub), 0);
            if (lowLatency) {
#ifdef AIRPORT_WCL
                if (llw->inputPacket(sub, (UInt32)mbuf_pkthdr_len(sub), 0, sub) != kIOReturnSuccess) {
                    fDataRxBad++;
#ifdef DEBUG
                    XYLog("%s: llw->inputPacket failed (AMSDU)\n", __FUNCTION__);
#endif
                }
#else
                mbuf_freem(sub);
#endif
            } else {
                deliver(sub, eh);
            }
            offset += (consumed + 3) & ~size_t(3);
        }
        if (deliveredAWDL)
            fDataRxAmsdu++;
        mbuf_freem(m);
        return 1;
    }
    if (len >= hdr + 16 && !memcmp(p + hdr, kLlwSnap, sizeof(kLlwSnap)) &&
        !memcmp(p + hdr + 8, kSnap, sizeof(kSnap)) &&
        p[hdr + 14] == 0x08 && p[hdr + 15] == 0x00) {
        hdr += 8;
    }
    if (len >= hdr + 8 && !memcmp(p + hdr, kLlwSnap, sizeof(kLlwSnap))) {
        if (!llwIf) {
            fDataRxBad++;
            mbuf_freem(m);
            return 1;
        }
        uint8_t ethType[2] = { p[hdr + 6], p[hdr + 7] };
        uint8_t dst[6], src[6];
        memcpy(dst, wh->i_addr1, 6);
        memcpy(src, wh->i_addr2, 6);
        notePeer(src);
        mbuf_adj(m, (int)(hdr + 8 - 14));
        uint8_t *eh = (uint8_t *)mbuf_data(m);
        memcpy(eh, dst, 6);
        memcpy(eh + 6, src, 6);
        eh[12] = ethType[0];
        eh[13] = ethType[1];
        mbuf_pkthdr_setrcvif(m, llwIf);
        ifnet_stat_increment_in(llwIf, 1, (u_int32_t)mbuf_pkthdr_len(m), 0);
#ifdef AIRPORT_WCL
        if (llw->inputPacket(m, (UInt32)mbuf_pkthdr_len(m), 0, m) != kIOReturnSuccess) {
            fDataRxBad++;
#ifdef DEBUG
            XYLog("%s: llw->inputPacket failed\n", __FUNCTION__);
#endif
        }
#else
        mbuf_freem(m);
#endif
        return 1;
    }
    const size_t llc = 8, awdlHdr = 8;
    if (len < hdr + llc + awdlHdr || memcmp(p + hdr, kSnap, sizeof(kSnap)) ||
        p[hdr + 6] != 0x08 || p[hdr + 7] != 0x00) {
        fDataRxBad++;
        mbuf_freem(m);
        return 1;
    }
    const uint8_t *ad = p + hdr + llc;
    if (ad[0] != 0x03 || (ad[1] != 0x00 && ad[1] != 0x04) || ad[4] != 0x00 || ad[5] != 0x00) {
        fDataRxBad++;
        mbuf_freem(m);
        return 1;
    }
    uint8_t ethType[2] = { ad[6], ad[7] };
    uint8_t dst[6], src[6];
    memcpy(dst, wh->i_addr1, 6);
    memcpy(src, wh->i_addr2, 6);

    // Keep 14 bytes of the stripped headers for the Ethernet header.
    size_t strip = hdr + llc + awdlHdr - 14;
    mbuf_adj(m, (int)strip);
    uint8_t *eh = (uint8_t *)mbuf_data(m);
    memcpy(eh, dst, 6);
    memcpy(eh + 6, src, 6);
    eh[12] = ethType[0];
    eh[13] = ethType[1];
    if (awdlIf)
        mbuf_pkthdr_setrcvif(m, awdlIf);
    // Hardware splits clear the QoS A-MSDU bit. Index 1 identifies one aggregate.
    if (rxi && rxi->rxi_subframe == 1)
        ++fDataRxAmsdu;
    fDataRx++;
    fDataRxLastLen = (uint32_t)mbuf_pkthdr_len(m);
    fDataRxLastType = (uint16_t)((ethType[0] << 8) | ethType[1]);
    seedNeighbor(m);
    recordRxIp(m);
    deliver(m, eh);
    if (fDataRx <= 4)
        publishDataState();
    return 1;
}

// Stage 2c is opt-in while it is being brought up: a test machine boot-looped
// with it always on. Without -itlawdlaw awdl0 only receives action frames.
// Stage 2b, also opt-in: visit the social channel when the station is not on it.
static bool awListenAllowed()
{
    static int allowed = -1;
    if (allowed < 0)
        allowed = itlAWDLBootFlag("-itlawdllisten") ? 1 : 0;
    return allowed == 1;
}

// Diagnostic: itlawdllistench=<n> sends every listen dwell to channel n
// instead of the AW slot channel, e.g. the channel the phone sits on.
static unsigned awListenChannelOverride()
{
    static int chan = -1;
    if (chan < 0) {
        int v = 0;
        chan = PE_parse_boot_argn("itlawdllistench", &v, sizeof(v)) && v > 0 && v <= 196 ? v : 0;
    }
    return (unsigned)chan;
}

// -itlawdlhunt (diagnostic): while no peer has been heard, spend most of the time on the
// social channels in turn instead of the sparse slots of our own sequence.
static bool awHuntAllowed()
{
    static int allowed = -1;
    if (allowed < 0)
        allowed = itlAWDLBootFlag("-itlawdlhunt") ? 1 : 0;
    return allowed == 1;
}

// -itlawdlnopeerlisten turns off listening on the tracked peer's channel in
// slots where our own sequence stays home.
static bool awPeerListenAllowed()
{
    static int allowed = -1;
    if (allowed < 0) {
        int v = 0;
        allowed = PE_parse_boot_argn("-itlawdlnopeerlisten", &v, sizeof(v)) ? 0 : 1;
    }
    return allowed == 1;
}

// Stage 4: AWDL data frames to and from awdl0's Skywalk queues.
static bool awDataAllowed()
{
    static int allowed = -1;
    if (allowed < 0)
        allowed = itlAWDLBootFlag("-itlawdldata") ? 1 : 0;
    return allowed == 1;
}

// Stage 3: transmit AWDL frames during the listen dwells.
static bool awTxAllowed()
{
    static int allowed = -1;
    if (allowed < 0)
        allowed = itlAWDLBootFlag("-itlawdltx") ? 1 : 0;
    return allowed == 1;
}

// Report the transmit status of a unicast action frame (see the member comment). Part of -itlawdl; the single flag
// -itlawdlumiack still works on its own.
static bool awUmiAckAllowed()
{
    static int allowed = -1;
    if (allowed < 0)
        allowed = itlAWDLBootFlag("-itlawdlumiack") ? 1 : 0;
    return allowed == 1;
}

static bool awTimelineAllowed()
{
    static int allowed = -1;
    if (allowed < 0)
        allowed = itlAWDLBootFlag("-itlawdlaw") ? 1 : 0;
    return allowed == 1;
}

#pragma mark - receive path, mirrors AppleBCMWLANProximityInterface::handleActionFrame_rx

#if __IO80211_TARGET == __MAC_15_2
// Sequoia: IO80211Buffer has no virtual methods (plain exports), the pool is the controller's, and
// bpfTapInput takes over the buffer.
typedef IO80211BufferPool AWDLBufferPoolABI;
typedef IO80211Buffer AWDLBufferABI;
static inline AWDLBufferPoolABI *awdlMgmtPool(IO80211VirtualInterface *, IO80211Controller *c) { return itlGetMgmtFramePool(c); }
static inline AWDLBufferABI *awdlBufGet(AWDLBufferPoolABI *pool) { return pool->getBuffer(); }
static inline size_t awdlBufCapacity(AWDLBufferABI *b) { return b->getCapacity(); }
static inline uint8_t *awdlBufBytes(AWDLBufferABI *b) { return (uint8_t *)b->getBytesNoCopy(); }
static inline void awdlBufSetLength(AWDLBufferABI *b, size_t n) { b->setLength(n); }
static inline void awdlBufReturn(AWDLBufferABI *b) { b->returnBuffer(); }
static inline void awdlBufSubmit(IO80211VirtualInterface *i, AWDLBufferABI *b, void *meta, size_t n)
{
    itlSubmitMgmtFrame(i, b, 12, meta, n);
}
#elif __IO80211_TARGET == __MAC_14_4 || __IO80211_TARGET == __MAC_14_0
// Sonoma: IO80211Buffer has no virtual methods, and the management frame pool lives
// on the virtual interface (IO80211VirtualInterface::getMgmtFramePool).
typedef IO80211BufferPool AWDLBufferPoolABI;
typedef IO80211Buffer AWDLBufferABI;
static inline AWDLBufferPoolABI *awdlMgmtPool(IO80211VirtualInterface *i, IO80211Controller *) { return itlGetMgmtFramePool(i); }
static inline AWDLBufferABI *awdlBufGet(AWDLBufferPoolABI *pool) { return pool->getBuffer(); }
static inline size_t awdlBufCapacity(AWDLBufferABI *b) { return b->getCapacity(); }
static inline uint8_t *awdlBufBytes(AWDLBufferABI *b) { return (uint8_t *)b->getBytesNoCopy(); }
static inline void awdlBufSetLength(AWDLBufferABI *b, size_t n) { b->setLength(n); }
static inline void awdlBufReturn(AWDLBufferABI *b) { b->returnBuffer(); }
static inline void awdlBufSubmit(IO80211VirtualInterface *i, AWDLBufferABI *b, void *meta, size_t n)
{
    itlSubmitMgmtFrame(i, b, 12, meta, n);
}
#else
// IO80211BufferPool / IO80211Buffer vtable slots (Tahoe KC, address point relative).
enum : size_t {
    kPoolGetBuffer   = 0x118,
    kBufReturn       = 0x118,
    kBufSetLength    = 0x138,
    kBufGetCapacity  = 0x140,
    kBufGetBytes     = 0x158,
};
template <typename R, typename... A>
static inline R vcall(const void *obj, size_t slot, A... args)
{
    auto fn = *reinterpret_cast<R (* const *)(const void *, A...)>(*reinterpret_cast<const uint8_t * const *>(obj) + slot);
    return fn(obj, args...);
}
static inline AWDLBufferPoolABI *awdlMgmtPool(IO80211VirtualInterface *i, IO80211Controller *)
{
    return IO80211VirtualInterface_getMgmtFramePool(i);
}
static inline AWDLBufferABI *awdlBufGet(AWDLBufferPoolABI *pool) { return vcall<AWDLBufferABI *>(pool, kPoolGetBuffer); }
static inline size_t awdlBufCapacity(AWDLBufferABI *b) { return vcall<size_t>(b, kBufGetCapacity); }
static inline uint8_t *awdlBufBytes(AWDLBufferABI *b) { return vcall<uint8_t *>(b, kBufGetBytes); }
static inline void awdlBufSetLength(AWDLBufferABI *b, size_t n) { vcall<void>(b, kBufSetLength, n); }
static inline void awdlBufReturn(AWDLBufferABI *b) { vcall<void>(b, kBufReturn); }
static inline void awdlBufSubmit(IO80211VirtualInterface *i, AWDLBufferABI *b, void *meta, size_t n)
{
    IO80211VirtualInterface_bpfTapInput(i, b, 12, meta, n);
}
#endif

// Metadata AppleBCMWLANProximityInterface passes to bpfTapInput (0x48 bytes).
struct AWDLRxMeta {
    uint8_t  addr[6];          // 0x00 transmitter
    uint8_t  pad0[6];
    apple80211_channel chan;   // 0x0c
    uint8_t  pad1[0x28 - 0x18];
    uint32_t rate;             // 0x28
    int32_t  rssi;             // 0x2c, peer manager drops new peers below a threshold
    uint32_t tsf;              // 0x30 receive timestamp (us)
    uint8_t  pad2[0x48 - 0x34];
};
static_assert(sizeof(AWDLRxMeta) == 0x48, "AWDL rx meta size");
static_assert(offsetof(AWDLRxMeta, chan) == 0x0c, "AWDL rx meta chan");
static_assert(offsetof(AWDLRxMeta, rssi) == 0x2c, "AWDL rx meta rssi");

// Category 127, OUI 00:17:f2, type 8 (AWDL), version 0: checked by
// IO80211AWDLPeerManager::actionFrameHasCorrectOUI over the first 16 bytes.
static const uint8_t kAWDLFixedHeaderLen = 16;

static size_t awdlType2TLVHex(const uint8_t *bytes, size_t length, char *hex, size_t hexLength,
    size_t &type2Length)
{
    size_t offset = 0, written = 0;
    type2Length = 0;
    hex[0] = 0;
    while (offset + 3 <= length) {
        const size_t tlvLength = bytes[offset + 1] | (bytes[offset + 2] << 8);
        const size_t totalLength = 3 + tlvLength;
        if (totalLength > length - offset)
            break;
        if (bytes[offset] == 2) {
            type2Length += totalLength;
            for (size_t i = 0; i < totalLength && written + 2 < hexLength; i++)
                written += snprintf(hex + written, hexLength - written, "%02x", bytes[offset + i]);
        }
        offset += totalLength;
    }
    return offset;
}

void AirportItlwmAWDLInterface::
recordRxMIServiceTLVs(const uint8_t *af, size_t len, const uint8_t *src, uint8_t channel, uint64_t rxUs)
{
    if (len < kAWDLFixedHeaderLen || af[6] != 3)
        return;
    char hex[1025], value[1400], address[24];
    size_t type2Length = 0;
    const size_t parsed = awdlType2TLVHex(af + kAWDLFixedHeaderLen,
        len - kAWDLFixedHeaderLen, hex, sizeof(hex), type2Length);
    snprintf(address, sizeof(address), "%s", ether_sprintf(src));
    const size_t hexBytes = strlen(hex) / 2;
    snprintf(value, sizeof(value),
        "seq=%llu uptime_us=%llu peer=%s channel=%u payload_len=%zu type2_len=%zu stored=%zu%s hex=%s",
        (unsigned long long)++fRxMIServiceFrames, (unsigned long long)rxUs, address,
        channel, len - kAWDLFixedHeaderLen, type2Length, hexBytes,
        parsed == len - kAWDLFixedHeaderLen ? "" : " malformed_or_truncated", hex);
    setProperty("AWDLRxMIServiceLast", value);
    setProperty("AWDLRxMIServiceFrames", fRxMIServiceFrames, 64);
}

void AirportItlwmAWDLInterface::
noteRxGap(const uint8_t *src, uint64_t nowUs, int dbm, uint8_t channel)
{
    RxGap *e = nullptr, *oldest = &fRxGap[0];
    for (unsigned i = 0; i < kRxGapSlots; i++) {
        if (!memcmp(fRxGap[i].mac, src, 6) && fRxGap[i].lastUs) {
            e = &fRxGap[i];
            break;
        }
        if (fRxGap[i].lastUs < oldest->lastUs)
            oldest = &fRxGap[i];
    }
    if (e) {
        uint64_t gap = nowUs - e->lastUs;
        if (gap > e->maxGapUs)
            e->maxGapUs = gap;
        if (gap > 6000000)
            e->over6s++;
    } else {
        e = oldest;
        memset(e, 0, sizeof(*e));
        memcpy(e->mac, src, 6);
    }
    e->lastUs = nowUs;
    e->dbm = dbm < 0 && dbm >= -100 ? int8_t(dbm) : 0;
    e->channel = channel;
    e->count++;
}

int8_t AirportItlwmAWDLInterface::
publishRangingSignal(const uint8_t *address, uint8_t channel)
{
    // The signal is a proximity estimate only. It has no time-of-flight sample.
    const uint64_t now = hostUs();
    for (const auto &e : fRxGap) {
        if (!e.dbm || !e.channel || (channel && channel != e.channel) ||
            memcmp(address, e.mac, 6) || now - e.lastUs > 5000000)
            continue;
        char sample[112];
        snprintf(sample, sizeof(sample), "RSSI %s dbm=%d channel=%u ageMs=%u observedUs=%llu",
                 e.dbm >= -60 ? "near" : "weak", e.dbm, e.channel,
                 unsigned((now - e.lastUs) / 1000), e.lastUs);
        setProperty("AWDLRangingSignal", sample);
        return e.dbm;
    }
    setProperty("AWDLRangingSignal", "unavailable");
    return 0;
}

bool AirportItlwmAWDLInterface::
lookupRangingRssi(const uint8_t *address, int8_t &dbm, uint8_t &channel,
                  uint32_t &ageMs, uint64_t maxAgeUs) const
{
    const uint64_t now = hostUs();
    for (const auto &e : fRxGap) {
        if (!e.dbm || !e.lastUs || memcmp(address, e.mac, 6) ||
            now < e.lastUs || now - e.lastUs > maxAgeUs)
            continue;
        dbm = e.dbm;
        channel = e.channel;
        ageMs = uint32_t((now - e.lastUs) / 1000);
        return true;
    }
    return false;
}

void AirportItlwmAWDLInterface::
publishRangingSimSignal(const char *status, int8_t dbm, uint8_t channel,
                        uint32_t ageMs, int8_t thresholdDbm, uint32_t distanceMm)
{
    char sample[128];
    if (dbm) {
        snprintf(sample, sizeof(sample),
                 "RSSI-sim %s dbm=%d thresh=%d channel=%u ageMs=%u distMm=%u",
                 status, int(dbm), int(thresholdDbm), channel, ageMs, distanceMm);
    } else {
        snprintf(sample, sizeof(sample),
                 "RSSI-sim %s unavailable thresh=%d",
                 status, int(thresholdDbm));
    }
    setProperty("AWDLRangingSignal", sample);
}

enum : uint8_t {
    kTxPendingData = 1 << 0,
    kTxPendingBA = 1 << 1,
};

int AirportItlwmAWDLInterface::
inputActionFrame(const uint8_t *frame, size_t len, const ieee80211_rxinfo *rxi)
{
    auto *ic = fController->fHalService->get80211Controller();
    const uint8_t channel = awdlChannelIndex(ic, rxi->rxi_chan, rxi->rxi_band);
    if (len < sizeof(struct ieee80211_frame))
        return 0;
    const auto *wh = reinterpret_cast<const struct ieee80211_frame *>(frame);
    const size_t hdr = ieee80211_get_hdrlen(wh);
    if (len < hdr)
        return 0;
    const uint8_t *af = frame + hdr;
    if (len >= hdr + 9 && af[0] == IEEE80211_CATEG_BA &&
        af[1] == IEEE80211_ACTION_ADDBA_REQ) {
        setProperty("AWDLBaRequestParams", af[3] | (af[4] << 8), 16);
        // A directed ADDBA can be the first frame we hear from this peer.
        if (channel) {
            notePeerChannel(wh->i_addr2, channel);
            if (ic->ic_awdl_service_ba && fAWRunning && fTxTimer &&
                channel == fTxChan && hostUs() < fTxEndUs) {
                fTxPending |= kTxPendingBA;
                scheduleTxTimer();
            }
        }
        return 0;
    }
    if (len < hdr + kAWDLFixedHeaderLen)
        return 0;
    // The firmware path delivers the frame body, starting at the category byte.
    if (af[0] != 127 || af[1] != 0x00 || af[2] != 0x17 || af[3] != 0xf2 || af[4] != 0x08 ||
        af[5] != 0x10 || (af[6] != 0 && af[6] != 3) || af[7] != 0)
        return 0;

    const size_t payload = len - hdr;
    const bool timeline = awTimelineAllowed();
    const uint64_t rxUs = timeline ? hostRxUs(rxi) : 0;
    syncFromFrame(af, payload, wh->i_addr2, rxUs);
    recordRxMIServiceTLVs(af, payload, wh->i_addr2, rxi->rxi_chan, rxUs);
    const bool receivedOn6GHz = rxi->rxi_band == IEEE80211_CHAN_6GHZ;
    const unsigned listenChannel = receivedOn6GHz ? 0 : rxi->rxi_chan;
    trackPeer(af, payload, wh->i_addr2, rxUs, channel);
    if (fAWRunning && af[6] == 3 && IEEE80211_ADDR_EQ(wh->i_addr1, &fMac))
        noteAirDropRegistration(wh->i_addr2, af + kAWDLFixedHeaderLen,
                                payload - kAWDLFixedHeaderLen, kAirDropRemote);

    fRxAF++;
    if (!IEEE80211_IS_MULTICAST(wh->i_addr1) && IEEE80211_ADDR_EQ(wh->i_addr1, &fMac) &&
        fNativePeerCache)
        notePeerCacheData(wh->i_addr2, hostUs());
    const int dbm = rxi->rxi_rssi - 100;
    noteRxGap(wh->i_addr2, hostUs(), dbm, listenChannel);
    uint64_t *chanCount = listenChannel == 6 ? &fRxAFChan6 :
        listenChannel == 44 ? &fRxAFChan44 :
        listenChannel == 149 ? &fRxAFChan149 : &fRxAFChanOther;
    if (listenChannel == 161)
        fRxAFChan161++;
    bool firstOnChan = (*chanCount)++ == 0;
    // A frame on a social channel is rare and is the result 2b is looking for.
    bool socialChan = chanCount != &fRxAFChanOther;
    const bool groupSync = IEEE80211_IS_MULTICAST(wh->i_addr1) && (af[6] == 0 || af[6] == 3);
    AWDLBufferPoolABI *pool = awdlMgmtPool(this, fController);
    AWDLBufferABI *buf = pool ? awdlBufGet(pool) : nullptr;
    if (buf && payload > awdlBufCapacity(buf)) {
        awdlBufReturn(buf);
        buf = nullptr;
    }
    if (!buf)
        fRxAFDropped++;
    else if (groupSync)
        fRxGroupSync++;

    const auto publishRx = [&] {
        if (firstOnChan || socialChan || groupSync || fRxAF <= 8 || (fRxAF & 0xf) == 0) {
            publishListenState();
            setProperty("AWDLRxFrames", fRxAF, 64);
            setProperty("AWDLRxDropped", fRxAFDropped, 64);
            setProperty("AWDLRxLastChannel", rxi->rxi_chan, 32);
        }
    };
    if (!buf) {
        publishRx();
        return 1;
    }
    auto *bytes = awdlBufBytes(buf);
    if (!bytes) {
        awdlBufReturn(buf);
        ++fRxAFDropped;
        publishRx();
        return 1;
    }
    size_t nativeLength = 0;
    if (af[6] == 3) {
        const uint64_t prevFrames = fServiceMerge.frames;
        const uint64_t prevResets = fServiceMerge.resets;
        const uint64_t prevOverflow = fServiceMerge.overflow;
        nativeLength = fServiceMerge.merge(wh->i_addr2, af, payload,
            hdr, bytes, awdlBufCapacity(buf));
        if (fServiceMerge.frames != prevFrames ||
            fServiceMerge.resets != prevResets ||
            fServiceMerge.overflow != prevOverflow) {
            setProperty("AWDLServiceMergeFrames", fServiceMerge.frames, 64);
            setProperty("AWDLServiceMergeAdded", fServiceMerge.added, 64);
            setProperty("AWDLServiceMergeResets", fServiceMerge.resets, 64);
            setProperty("AWDLServiceMergeOverflow", fServiceMerge.overflow, 64);
        }
    }
    if (!nativeLength) {
        memcpy(bytes, af, payload);
        nativeLength = payload;
    }
    awdlBufSetLength(buf, nativeLength);

    AWDLRxMeta meta = {};
    memcpy(meta.addr, wh->i_addr2, sizeof(meta.addr));
    meta.chan.version = APPLE80211_VERSION;
    meta.chan.channel = rxi->rxi_chan;
    const bool receivedOn2GHz = rxi->rxi_band ?
        rxi->rxi_band == IEEE80211_CHAN_2GHZ : rxi->rxi_chan <= 14;
    const uint32_t bandFlag = receivedOn6GHz ? APPLE80211_C_FLAG_6GHZ :
        receivedOn2GHz ? APPLE80211_C_FLAG_2GHZ : APPLE80211_C_FLAG_5GHZ;
    meta.chan.flags = APPLE80211_C_FLAG_20MHZ | bandFlag;
    // rxi_rssi is normalized to 0..67 (dBm - IWX_MIN_DBM); the peer manager
    // compares dBm against its threshold.
    meta.rssi = dbm;
    // Same clock as the AW start times we report: the peer manager subtracts
    // one from the other (IO80211AWDLPeer::calculatePeerTimeDiff).
    meta.tsf = (uint32_t)(timeline ? rxUs : hostUs());

    if (fRxAF <= 8 || (fRxAF & 0xff) == 0) {
        // Fixed header bytes 5..7 (version, subtype, reserved) of real frames.
        char hv[8];
        snprintf(hv, sizeof(hv), "%02x%02x%02x", af[5], af[6], af[7]);
        setProperty("AWDLRxHdrVer", hv);
    }
    // Consumes buf (peer manager input + bpf, then returnBuffer).
    awdlBufSubmit(this, buf, &meta, sizeof(meta));
    publishRx();
    return 1;
}

#pragma mark - availability window timeline (host side of the firmware AW engine)

// Layout as read by AppleBCMWLANProximityInterface::buildAWDLChanSequence and
// IO80211AWDLPeerManager::setAwdlChannelSequence (the header's struct is stale):
// +5 entry count, +6 encoding, +7 step count (presence mode - 1),
// +12 entries of apple80211_channel (12 bytes each). 400 bytes in total.
enum : size_t {
    kChanSeqCount = 5,
    kChanSeqStep = 7,
    kChanSeqEntries = 12,
    kChanSeqMax = 32,
};

// Payloads of the AW messages, as built by AppleBCMWLANProximityInterface::
// handleAvailabilityWindowStart/End and read by IO80211AWDLPeerManager::
// reportDataPathEvents / monitorTimeline / logAWStart / logAWEnd. Times are
// big-endian microseconds; the peer manager subtracts the AW start time from
// the rx timestamp in the action frame meta, so both use hostUs().
// Posted through IO80211VirtualInterface::postMessage, which hands them to
// reportDataPathEvents -> IO80211AWDLPeerManager::reportDataPathEvents.
enum : unsigned int {
    kAWDLMsgAWStart = 41,
    kAWDLMsgAWExtension = 42,
    kAWDLMsgAWEnd = 43,
};

struct AWDLAWStartEvent {
    uint32_t seq;              // 0x00 AW sequence number (AWSeqNum)
    uint32_t role;             // 0x04 1 master, 2 slave, 3 non-election master
    uint8_t  master[6];        // 0x08 master we are synced to
    uint8_t  topMaster[6];     // 0x0e root of the sync tree
    uint32_t startUsBE;        // 0x14 AW start time
    apple80211_channel chan;   // 0x18 channel of this slot
} __attribute__((packed));
static_assert(sizeof(AWDLAWStartEvent) == 0x24, "AW start event size");

struct AWDLAWEndEvent {
    uint32_t extCount;         // 0x00
    uint32_t endUsBE;          // 0x04 AW end time
    uint8_t  pad[0x28 - 8];    // 0x08 extension and CCA statistics
} __attribute__((packed));
static_assert(sizeof(AWDLAWEndEvent) == 0x28, "AW end event size");

static const uint8_t kAWDLSyncParamsTLV = 4;
static const uint8_t kAWDLChanSeqTLV = 18;
static const int64_t kTimerEarlyUs = 2000;     // timer may fire this much early
// Recover a listen timer this long after its scheduled work-loop callback.
static const uint64_t kListenAlignedGraceUs = 24 * 1000;
// IO80211AWDLPeerManager::sanityCheckAWStart times the wall clock between two
// AW start messages and wants pm * period * 1.024 +/- 11 ms between them.
static const int64_t kAWStartGapToleranceUs = 11000;

static uint64_t hostUs()
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000;
}

uint64_t AirportItlwmAWDLInterface::
hostRxUs(const ieee80211_rxinfo *rxi)
{
    uint64_t now = hostUs();
    if (!rxi->rxi_tstamp &&
        (!fTsfValid || (uint32_t)((int32_t)((uint32_t)now - fTsfOffset) + 1000000) > 2000000U))
        return now;
    // The NIC TSF and the host clock drift slowly and the TSF can jump when it
    // follows the AP. Track the smallest host-minus-TSF offset (least rx
    // latency), let it creep up slowly for drift and reset on large jumps.
    uint32_t off = (uint32_t)now - rxi->rxi_tstamp;
    int32_t diff = (int32_t)(off - fTsfOffset);
    if (!fTsfValid || diff < 0 || diff > 20000) {
        fTsfOffset = off;
        fTsfValid = true;
    } else {
        fTsfOffset += diff < 20 ? diff : 20;
    }
    uint32_t latency = off - fTsfOffset;
    return latency < 1000000 ? now - latency : now;
}

uint16_t AirportItlwmAWDLInterface::
presenceMode() const
{
    if (!isSyncMaster() && fMasterPresenceMode)
        return fMasterPresenceMode;
    // The peer manager steps AWSeqNum by its presence mode per channel slot and
    // tells us that through the channel sequence step count.
    if (fChanSeqValid && fChanSeq[kChanSeqStep] < 16)
        return fChanSeq[kChanSeqStep] + 1;
    if (fPresenceMode >= 1 && fPresenceMode <= 16)
        return fPresenceMode;
    return 4;
}

uint64_t AirportItlwmAWDLInterface::
slotUs() const
{
    if (!isSyncMaster() && fMasterSlotUs)
        return fMasterSlotUs;
    uint32_t period = fSyncParams.availability_window_period;
    if (period < 4 || period > 64)
        period = 16;
    return (uint64_t)period * presenceMode() * 1024;
}

bool AirportItlwmAWDLInterface::
isSyncMaster() const
{
    static const ether_addr zero = {};
    return !memcmp(&fSyncMaster, &zero, sizeof(zero)) || !memcmp(&fSyncMaster, &fMac, sizeof(fMac));
}

bool AirportItlwmAWDLInterface::
recentTimingPeer(uint8_t (&peer)[6]) const
{
    if (!fAWRunning || isSyncMaster() || (fSyncMaster.octet[0] & 1))
        return false;
    const uint64_t now = hostUs();
    for (const auto &e : fRxGap) {
        if (e.dbm && e.channel && now - e.lastUs <= 5000000 &&
            !memcmp(e.mac, fSyncMaster.octet, 6)) {
            memcpy(peer, e.mac, 6);
            return true;
        }
    }
    return false;
}

void AirportItlwmAWDLInterface::
startAWTimeline()
{
    if (fAWRunning || !fAWTimer || !awTimelineAllowed())
        return;
    uint64_t now = hostUs();
    uint16_t pm = presenceMode();
    // Free run until a master is programmed; any non-zero start works, the
    // peer manager only flags a sequence number stuck at 0.
    fRefUs = now;
    fRefSeq = (uint16_t)(((now / 1000) & 0x3fff) / pm * pm + pm);
    fMasterPresenceMode = 0;
    fMasterSlotUs = 0;
    fLastValid = false;
    fInAW = false;
    fLastStartUs = 0;
    fLastStartWallUs = 0;
    fLastPsfUs = 0;
    fAWRunning = true;
    auto *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    if (ic && ic->ic_awdl_iwx)
        updatePeerChannels(ic, now);
    setTxReclaimHook(true);
    fMasterResyncPending = false;
    fHuntStartUs = fHuntNextUs = fListenNextTxStartUs = fListenNextEndUs = fListenNextHuntGapUs = 0;
    fListenNextResumeUs = 0;
    fInfraNextRocUs = 0;
    publishAWDLAddress();
    AWDL_LOG("seq %u slot %llu us", fRefSeq, slotUs());
    scheduleNextAW(now);
    if (awDataAllowed() && awListenAllowed())
        scheduleAlignedListen(now);
    publishSyncState();
}

void AirportItlwmAWDLInterface::
stopForPowerOff()
{
    fResumeSyncAfterPowerOff = fSyncEnabled;
    fResumeTimelineAfterPowerOff = fAWRunning || fSyncEnabled;
    fSyncEnabled = false;
    setProperty("AWDLSyncEnabled", false);
    stopAWTimeline();
}

void AirportItlwmAWDLInterface::
resumeAfterPowerOff()
{
    const bool resumeTimeline = fResumeTimelineAfterPowerOff;
    const bool resumeSync = fResumeSyncAfterPowerOff;
    fResumeTimelineAfterPowerOff = false;
    fResumeSyncAfterPowerOff = false;
    if (!resumeTimeline || !awTimelineAllowed())
        return;
    fSyncEnabled = resumeSync;
    setProperty("AWDLSyncEnabled", resumeSync);
    startAWTimeline();
}

void AirportItlwmAWDLInterface::
clearNativePlan()
{
    auto *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    if (!ic || !ic->ic_awdl_iwx)
        return;
    ic->ic_awdl_native_5g = 0;
    memset(ic->ic_awdl_native_plan, 0, sizeof(ic->ic_awdl_native_plan));
    memset(ic->ic_awdl_peer_plan, 0, sizeof(ic->ic_awdl_peer_plan));
    ic->ic_awdl_realtime = false;
    fRealTimePeers = {};
    removeProperty("AWDLNativePlan");
    if (fAwdlTrafficMask & (kAwdlTrafficSidecar | kAwdlTrafficRTG)) {
        setAwdlTrafficReason(kAwdlTrafficSidecar | kAwdlTrafficRTG, false);
        setProperty("AWDLSidecarActive", false);
        setProperty("AWDLRtgActive", false);
        setProperty("AWDLRealtimeSessions", 0ULL, 32);
    }
}

void AirportItlwmAWDLInterface::
stopAWTimeline()
{
    if (!fAWRunning) {
        clearNativePlan();
        return;
    }
    setTxReclaimHook(false);
    fAWRunning = false;
    syncTransferPriority(0);
    clearNativePlan();
    clearRangingKeys();
    for (auto &entry : fRxGap)
        entry.dbm = 0;
    removeProperty("AWDLRangingSignal");
    removeProperty("AWDLRxHardwareClock");
    fLastSyncRole = 0;
    fMasterResyncPending = false;
    if (fAWTimer)
        fAWTimer->cancelTimeout();
    fListenAlignedActive = false;
    fListenAlignedAtUs = 0;
    fAwaitingMasterSync = false;
    fMasterPresenceMode = 0;
    fMasterSlotUs = 0;
    memset(&fSyncParent, 0, sizeof(fSyncParent));
    memset(&fSyncMaster, 0, sizeof(fSyncMaster));
    memset(fPeers, 0, sizeof(fPeers));
    if (fDataPlane) {
        fDataPlane->resetRxHistory();
        fDataPlane->sampleStationTraffic(0, 0);
    }
    fListenPeer = 0;
    fTxPeerUs = 0;
    memset(fPendingUnicastMI, 0, sizeof(fPendingUnicastMI));
    fTxUnicastMIUs = fPeerPauseUs = 0;
    fUmiAckCount = 0;
    if (fUmiAckTimer)
        fUmiAckTimer->cancelTimeout();
    if (fController) {
        if (ieee80211com *ic = fController->fHalService->get80211Controller()) {
            ic->ic_awdl_want_data = 0;
            ic->ic_awdl_tx_pending = 0;
            ic->ic_awdl_transfer_busy = false;
            __atomic_store_n(&ic->ic_awdl_last_data_us, 0, __ATOMIC_RELAXED);
            ic->ic_awdl_airdrop_active = false;
            ic->ic_awdl_bulk_rx_ms = 0;
            ic->ic_awdl_local_cycle_tu = ic->ic_awdl_peer_cycle_tu = 0;
            ic->ic_awdl_peer_social_map = 0;
            ic->ic_awdl_peer_5g_visits = 0;
            memset(ic->ic_awdl_peer_channel_slots, 0, sizeof(ic->ic_awdl_peer_channel_slots));
            ic->ic_awdl_pick_5g = ic->ic_awdl_live_5g = 0;
            if (ic->ic_awdl_stop)
                ic->ic_awdl_stop(ic);
        }
    }
    if (fListenTimer)
        fListenTimer->cancelTimeout();
    fTxPending = 0;
    fTxEndUs = fPeerPauseUs = fNextPsfUs = fPsfRetryUs = fTxMIRetryUs = 0;
    fTxPeriodicSync = false;
    fNextMiSlotK = 0;
    if (fTxTimer)
        fTxTimer->cancelTimeout();
    // Nothing can leave without the timeline; do not send stale frames later.
    clearLowLatencyData();
    closeAW();
    AWDL_LOG("starts %llu syncs %llu", fAWStarts, fSyncUpdates);
    publishSyncState();
    if (fController) {
        fController->fHalService->clearAwdlRxClock();
        fController->fHalService->observeTiming(nullptr);
    }
}

void AirportItlwmAWDLInterface::
teardownAW()
{
    const bool wasRunning = fAWRunning;
    if (wasRunning)
        setTxReclaimHook(false);
    fAWRunning = false;
    syncTransferPriority(0);
    clearNativePlan();
    clearRangingKeys();
    for (auto &entry : fRxGap)
        entry.dbm = 0;
    removeProperty("AWDLRangingSignal");
    removeProperty("AWDLRxHardwareClock");
    fLastSyncRole = 0;
    fMasterResyncPending = false;
    fListenAlignedActive = false;
    fListenAlignedAtUs = 0;
    if (wasRunning && fController) {
        fController->fHalService->clearAwdlRxClock();
        fController->fHalService->observeTiming(nullptr);
        ieee80211com *ic = fController->fHalService->get80211Controller();
        ic->ic_awdl_airdrop_active = false;
        ic->ic_awdl_bulk_rx_ms = 0;
        if (ic->ic_awdl_stop)
            ic->ic_awdl_stop(ic);
    }
    auto removeTimer = [](IOTimerEventSource *&timer) {
        if (!timer)
            return;
        timer->cancelTimeout();
        if (auto *loop = timer->getWorkLoop())
            loop->removeEventSource(timer);
        OSSafeReleaseNULL(timer);
    };
    removeTimer(fListenTimer);
    fTxPending = 0;
    memset(fPendingUnicastMI, 0, sizeof(fPendingUnicastMI));
    fTxUnicastMIUs = fPeerPauseUs = 0;
    clearLowLatencyData();
    removeTimer(fTxTimer);
    removeTimer(fPeerCacheTimer);
    fPeerCacheDoneCount = 0;
    removeTimer(fUmiAckTimer);
    fUmiAckCount = 0;
    removeTimer(fAWTimer);
}

void AirportItlwmAWDLInterface::
scheduleNextAW(uint64_t nowUs)
{
    if (!fAWRunning || !fAWTimer)
        return;
    int64_t slot = (int64_t)slotUs();
    int64_t since = (int64_t)nowUs - fRefUs + kTimerEarlyUs;
    int64_t k = since >= 0 ? since / slot + 1 : -((-since) / slot);
    int64_t when = fRefUs + k * slot;
    uint64_t abs;
    nanoseconds_to_absolutetime((uint64_t)when * 1000, &abs);
    fAWTimer->cancelTimeout();
    fAWTimer->wakeAtTime(abs);
}

void AirportItlwmAWDLInterface::
awTimerFired(OSObject *owner, IOTimerEventSource *)
{
    AirportItlwmAWDLInterface *that = OSDynamicCast(AirportItlwmAWDLInterface, owner);
    if (!that || !that->fAWRunning)
        return;
    // Never issue a sleeping radio command from the RX or TX data path.
    that->syncTransferPriority(hostUs());
    if (!that->fAWRunning)
        return;
    if (that->fMasterResyncPending) {
        that->fMasterResyncPending = false;
        that->resyncMasterClock(hostUs());
    } else {
        that->postAWEvents();
    }
    const uint64_t now = hostUs();
    if (that->fAWRunning && that->fMasterResyncPending)
        that->fAWTimer->setTimeoutUS(1);
    else
        that->scheduleNextAW(now);
    if (that->fNativePeerCache)
        that->requestNativePeerCache(now);
    if (that->fRangingKeys) {
        for (auto &key : that->fRangingKeys->entries) {
            if (!key.deadline || now < key.deadline)
                continue;
            if (key.pending()) {
                that->finishRangingKey(key, false);
            } else {
                uint8_t address[6];
                memcpy(address, key.peer, 6);
                removeRangingKey(that->fController->fHalService, key);
                memcpy(key.peer, address, 6);
                key.state = ItlRangingExchange::State::Failed;
            }
        }
    }
}

// IO80211SkywalkInterface::getPeerManager is exported and non-virtual; the peer manager is the object whose vtable is
// IO80211AWDLPeerManager's (address point = symbol + two words). Anything else is not touched.
extern "C" void *itlSkywalkGetPeerManager(void *interface) __asm__("__ZN23IO80211SkywalkInterface14getPeerManagerEv");
extern "C" const uint8_t itlMonitorAWDLDataMode[] __asm__("__ZN22IO80211AWDLPeerManager19monitorAWDLDataModeEv");
extern const uintptr_t itlAWDLPeerManagerVtable[] __asm__("__ZTV22IO80211AWDLPeerManager");
#if __IO80211_TARGET == __MAC_26_0 && !defined(ITL_MACOS27)
extern "C" void *itlPeerManagerFindPeer(void *peerManager, const uint8_t *address)
    __asm__("__ZN18IO80211PeerManager8findPeerEPh");
extern "C" void itlPeerSetLastRxUnicast(void *peer, unsigned long long when)
    __asm__("__ZN11IO80211Peer28setLastRxUnicastLinkActivityEy");
extern "C" void itlPeerSetLastQueuePacket(void *peer, unsigned long long when)
    __asm__("__ZN11IO80211Peer18setLastQueuePacketEy");
extern "C" void itlPeerManagerSetLastUnicastRx(void *peerManager, unsigned long long when)
    __asm__("__ZN18IO80211PeerManager28setLastUnicastRxLinkActivityEy");
extern "C" void itlPeerManagerSetLastUnicastTx(void *peerManager, unsigned long long when)
    __asm__("__ZN18IO80211PeerManager28setLastUnicastTxLinkActivityEy");
#endif
#ifdef ITL_MACOS27
extern "C" const uint8_t itlUnicastInputCount[] __asm__("__ZN18IO80211PeerManager27getUnicastPacketsInputCountEv");
extern "C" const uint8_t itlUnicastOutputCount[] __asm__("__ZN18IO80211PeerManager28getUnicastPacketsOutputCountEv");
#endif

/*
 * Add unicast AWDL data delivered to awdl0 and successfully completed by
 * firmware to the two counters macOS's peer manager keeps. Its
 * monitorAWDLDataMode reads them every availability window. Group traffic and
 * queued frames do not represent the peer data path.
 * The counters' offsets are taken from the code of the running macOS, once; if they cannot be found, or the peer
 * manager is not the one expected, nothing is written and AWDLPeerCounts says why.
 */
void AirportItlwmAWDLInterface::
syncPeerManagerCounts()
{
    const ieee80211com *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    if (!ic)
        return;
    /*
     * IO80211's monitor counts unicast data that crossed the AWDL data
     * plane. Local group traffic and packets merely waiting in awdl0's
     * Skywalk ring are not evidence of a peer data path.
     */
    const uint64_t rx = ic->ic_awdl_rx_uc_data;
    const uint64_t tx = ic->ic_awdl_tx_uc_data;
    fDataRxUnicast = rx;
    fDataTxUnicast = tx;
    if (fPmState == 2)
        return;
    if (rx == fPmRxSent && tx == fPmTxSent)
        return;
    auto off = [this](const char *why) {
        fPmState = 2;
        setProperty("AWDLPeerCounts", why);
    };
    if (!fPmState) {
        uint32_t rxOff = 0, txOff = 0;
        bool ok = ItlAWDL::peerCountOffsets(itlMonitorAWDLDataMode, 0x200, &rxOff, &txOff);
#ifdef ITL_MACOS27
        if (!ok) {
            // 27 asks IO80211PeerManager::getUnicastPackets{Input,Output}Count: "mov eax, [rcx+disp32]" at the end.
            ok = ItlAWDL::getterCountOffset(itlUnicastInputCount, 0x60, &rxOff) &&
                ItlAWDL::getterCountOffset(itlUnicastOutputCount, 0x60, &txOff);
        }
#endif
        if (!ok)
            return off("off: counter offsets not found in this macOS build");
        fPmRxOff = rxOff;
        fPmTxOff = txOff;
        fPmState = 1;
    }
    auto *pm = static_cast<uint8_t *>(itlSkywalkGetPeerManager(static_cast<IO80211SkywalkInterface *>(this)));
    if (!pm || reinterpret_cast<uintptr_t>(pm) < 0xffffff8000000000ULL)
        return;                         // not there yet; try again at the next window
    if (*reinterpret_cast<const uintptr_t *>(pm) != reinterpret_cast<uintptr_t>(itlAWDLPeerManagerVtable + 2))
        return off("off: getPeerManager() is not an IO80211AWDLPeerManager");
    uint8_t *state = *reinterpret_cast<uint8_t **>(pm + 0x18);
    if (reinterpret_cast<uintptr_t>(state) < 0xffffff8000000000ULL)
        return;
    const uint32_t rxDelta = static_cast<uint32_t>(rx) - static_cast<uint32_t>(fPmRxSent);
    const uint32_t txDelta = static_cast<uint32_t>(tx) - static_cast<uint32_t>(fPmTxSent);
    if (rxDelta)
        __atomic_fetch_add(reinterpret_cast<uint32_t *>(state + fPmRxOff), rxDelta, __ATOMIC_RELAXED);
    if (txDelta)
        __atomic_fetch_add(reinterpret_cast<uint32_t *>(state + fPmTxOff), txDelta, __ATOMIC_RELAXED);
#if __IO80211_TARGET == __MAC_26_0 && !defined(ITL_MACOS27)
    if (rxDelta || txDelta) {
        uint64_t nowAbs = 0;
        nanoseconds_to_absolutetime(hostUs() * 1000, &nowAbs);
        if (rxDelta)
            itlPeerManagerSetLastUnicastRx(pm, nowAbs);
        if (txDelta)
            itlPeerManagerSetLastUnicastTx(pm, nowAbs);
    }
#endif
    fPmRxSent = rx;
    fPmTxSent = tx;
    fPmRxAdded += rxDelta;
    fPmTxAdded += txDelta;
    if (!(fPmFlushes++ & 31)) {
        char text[96];
        snprintf(text, sizeof(text), "on-unicast rx@0x%x tx@0x%x added rx=%llu tx=%llu",
            fPmRxOff, fPmTxOff,
            (unsigned long long)fPmRxAdded, (unsigned long long)fPmTxAdded);
        setProperty("AWDLPeerCounts", text);
    }
}

/*
 * IO80211AWDLPeerManager::sanityCheckAWEnd subtracts the AW start time it logged
 * last (ivars+0xa6ac, from the startUsBE we posted) from the endUsBE of this
 * event (ivars+0xa6b0) and rejects the pair unless the difference is
 * pm * period +/- 11 TU. An AW we give up on before its slot runs out - a
 * master re-sync, a teardown, a slot we cannot report - therefore still has to
 * be closed at the end of the slot it was scheduled for. Closing it at "now"
 * makes the pair arbitrarily short (the 2026-12-12 23:40:48 package logged
 * 0 TU and 1 TU), and leaving it open makes the next end event however many
 * slots long (192 TU in the same package, after a stretch with no master).
 */
void AirportItlwmAWDLInterface::
closeAW()
{
    if (!fInAW)
        return;
    AWDLAWEndEvent end = {};
    const int64_t endUs = fLastStartUs ? fLastStartUs + (int64_t)slotUs() : (int64_t)hostUs();
    end.endUsBE = OSSwapHostToBigInt32((uint32_t)endUs);
    postMessage(kAWDLMsgAWEnd, &end, sizeof(end), true);
    fInAW = false;
}

#ifdef DEBUG
// Like ForbiddenItlwm's awdlRxSeconds, retain the last 30 active seconds.
// Store totals so a gap in sampling never looks like a second with no traffic.
void AirportItlwmAWDLInterface::
sampleTxProgress(ieee80211com *ic, uint64_t now)
{
    const uint64_t second = now / 1000000;
    auto &last = fTxProgress;
    if (second == last.second || !dataPlaneActive())
        return;
    last.second = second;
    const unsigned pending = fDataPlane->txCount();
    const bool staRun = ic->ic_state == IEEE80211_S_RUN;
    if (!pending && last.staRun == staRun && last.suspended == ic->ic_awdl_sta_link_suspended &&
        last.sent == fDataTx && last.acked == ic->ic_awdl_tx_uc_data &&
        last.received == ic->ic_awdl_rx_uc_data && last.failed == ic->ic_awdl_tx_fail)
        return;
    last.staRun = staRun;
    last.suspended = ic->ic_awdl_sta_link_suspended;
    last.sent = fDataTx;
    last.acked = ic->ic_awdl_tx_uc_data;
    last.received = ic->ic_awdl_rx_uc_data;
    last.failed = ic->ic_awdl_tx_fail;
    constexpr unsigned history = 30;
    char name[32], sample[384];
    snprintf(name, sizeof(name), "AWDLTxSample%02u", last.next++ % history);
    // peer149/peer44 exclude infrastructure slots. Retain raw counts too:
    // a 15-slot 149 plan can legitimately have zero social preference.
    const auto *peer = preferredPeerSchedule(now);
    unsigned raw149 = 0, raw44 = 0;
    if (peer) {
        for (uint8_t ch : peer->channels) {
            raw149 += ch == 149;
            raw44 += ch == 44;
        }
    }
    snprintf(sample, sizeof(sample),
        "us=%llu ch=%u staRun=%u suspended=%u peer44=%u pending=%u queued=%llu sent=%llu ack=%u rx=%u fail=%u busy=%u held=%llu "
        "peer6=%u peer149=%u social=%u target5=%u dataMap=%u amsdu=%llu jumps=%llu raw149=%u raw44=%u calibrated=%u",
        now, ic->ic_awdl_listener_chan, unsigned(last.staRun),
        unsigned(last.suspended), ic->ic_awdl_peer_channel_slots[1], pending,
        fDataPlane->txQueued(), last.sent, last.acked, last.received, last.failed,
        ic->ic_awdl_tx_busy, fCoexGateHolds, ic->ic_awdl_peer_channel_slots[2],
        ic->ic_awdl_peer_channel_slots[0], ic->ic_awdl_peer_social_map, ic->ic_awdl_target_5g_chan,
        unsigned(ic->ic_awdl_data_social_map), fDataTxAmsdu, fPeerPhaseJumps, raw149, raw44,
        unsigned(peer && peer->calib.calibrated));
    setProperty(name, sample);
    publishDataState();
    publishQueues(ic);
}
#endif

void AirportItlwmAWDLInterface::
postAWEvents()
{
    syncPeerManagerCounts();
    uint64_t now = hostUs();
    if (fListenAlignedActive &&
        (!fListenAlignedAtUs || now > fListenAlignedAtUs + kListenAlignedGraceUs)) {
        const uint64_t lateUs = fListenAlignedAtUs && now > fListenAlignedAtUs ?
            now - fListenAlignedAtUs : 0;
        fListenAlignedActive = false;
        fListenAlignedAtUs = 0;
        if (fListenTimer)
            fListenTimer->cancelTimeout();
        fListenRecovered++;
        publishListenState();
        AWDL_LOG("listen timer recovered %llu us late", lateUs);
    }
    uint16_t pm = presenceMode();
    const ItlAWDL::TimelineClock clock{ fRefUs, fRefSeq, pm, (uint32_t)slotUs() };
    int64_t start;
    uint16_t seq;
    if (fAwaitingMasterSync || !ItlAWDL::timelineNow(clock, now + kTimerEarlyUs, &start, &seq)) {
        // No slot to report this round. The AW the peer manager still has open
        // has to be closed here, or its next start is compared against it.
        closeAW();
        return;
    }
    // A re-sync can map this boundary to the slot we already reported.
    if (fLastValid && seq == fLastSeq)
        return;
    /*
     * A re-anchored timeline can put a boundary a few milliseconds after the one
     * we reported last. Posting a second start there is what produced
     * "Time between AW starts (5 ms)" and an end/start pair at the same instant
     * in the 2026-12-12 23:40:48 package. Hold the boundary and let the next one
     * of the new timeline be the one we report; the timer is rescheduled for it
     * either way, so this cannot stall.
     */
    if (fLastStartWallUs && (int64_t)(now - fLastStartWallUs) <
        (int64_t)slotUs() - kAWStartGapToleranceUs)
        return;

    // The peer manager expects end then start (it clears its "in AW" and
    // back-to-back flags on the end event).
    closeAW();

    // Channel 0 in the sequence is an idle slot. The firmware sends no AW start
    // there: sanityCheckAWStart counts the skipped slots and only complains
    // about skipped slots that have a channel.
    ieee80211com *ic = fController->fHalService->get80211Controller();
    if (fDataPlane) {
        uint64_t packets = 0;
        for (unsigned ac = 0; ac < 4; ++ac)
            packets += ic->ic_wcl_tx_packets[ac] + ic->ic_wcl_rx_packets[ac];
        fDataPlane->sampleStationTraffic(ic->ic_state == IEEE80211_S_RUN ? now : 0, packets);
    }
#ifdef DEBUG
    sampleTxProgress(ic, now);
#endif
    if (ic->ic_awdl_home_chan && ic->ic_awdl_listener_chan != ic->ic_awdl_home_chan) {
        if (!fListenAlignedActive && awListenAllowed())
            scheduleAlignedListen(now);
        return;
    }
    if (!fChanSeqValid) {
        maybeListen(6, seq);
        return;
    }
    const auto *channels = reinterpret_cast<const apple80211_channel *>(fChanSeq + kChanSeqEntries);
    const auto &slotChannel = channels[channelSequenceIndex(seq)];
    if (!slotChannel.channel) {
        fLastValid = true;
        fLastSeq = seq;
        return;
    }

    AWDLAWStartEvent ev = {};
    ev.seq = seq;
    ev.role = isSyncMaster() ? 1 : 2;
    static const ether_addr zero = {};
    const ether_addr &master = isSyncMaster() ? fMac :
        (!IEEE80211_ADDR_EQ(&fSyncParent, &zero) ? fSyncParent : fSyncMaster);
    const ether_addr &topMaster = isSyncMaster() ? fMac : fSyncMaster;
    memcpy(ev.master, &master, sizeof(ev.master));
    memcpy(ev.topMaster, &topMaster, sizeof(ev.topMaster));
    ev.startUsBE = OSSwapHostToBigInt32((uint32_t)start);
    // sanityCheckAWStart compares this event with the programmed schedule.
    // The firmware listener's channel is selected separately for radio work.
    ev.chan = slotChannel;
    postMessage(kAWDLMsgAWStart, &ev, sizeof(ev), true);
    // sanityCheckAWStart measures this against the next start's arrival.
    fLastStartWallUs = hostUs();
    if (fLastSyncRole != ev.role) {
        fLastSyncRole = ev.role;
        uint8_t rolePayload[16] = {};
        const uint32_t role = ev.role;
        memcpy(rolePayload, &role, sizeof(role));
        postMessage(46, rolePayload, sizeof(rolePayload), false);
    }
    maybeListen(ownChannelAt(seq, now), seq);

    fInAW = true;
    fLastValid = true;
    fLastSeq = seq;
    fLastStartUs = start;
    fAWStarts++;
    if (fAWStarts <= 4 || (fAWStarts & 0x3f) == 0)
        publishSyncState();
}

// Follow the master's timeline from its Synchronization Parameters TLV, as
// OWL does (seemoo-lab/owl src/sync.c, rx.c): the next extended AW (presence
// mode AWs) starts tx_down_counter TU after the frame, and its sequence number
// is next_aw_seq rounded down to the presence mode, plus one presence mode
// (same arithmetic as IO80211AWDLPeer::calculatePeerTimeDiff).
void AirportItlwmAWDLInterface::
syncFromFrame(const uint8_t *af, size_t len, const uint8_t *src, uint64_t rxUs)
{
    static const ether_addr zero = {};
    const ether_addr &syncAddress = !IEEE80211_ADDR_EQ(&fSyncParent, &zero) ?
        fSyncParent : fSyncMaster;
    if (!fAWRunning || fMasterResyncPending || isSyncMaster() ||
        memcmp(src, &syncAddress, sizeof(syncAddress)))
        return;
    size_t off = kAWDLFixedHeaderLen;
    while (off + 3 <= len) {
        uint8_t type = af[off];
        uint16_t tlen = af[off + 1] | (af[off + 2] << 8);
        const uint8_t *v = af + off + 3;
        if (off + 3 + tlen > len)
            return;
        if (type == kAWDLSyncParamsTLV) {
            if (tlen < 31)
                return;
            uint16_t down = v[1] | (v[2] << 8);
            uint16_t period = v[5] | (v[6] << 8);
            uint16_t tlvPm = v[27];
            uint16_t nextSeq = v[29] | (v[30] << 8);
            const uint16_t configuredPm = presenceMode();
            uint16_t pm = tlvPm && tlvPm <= 16 ? tlvPm : configuredPm;
            if (period < 4 || period > 64)
                period = fSyncParams.availability_window_period;
            if (period < 4 || period > 64)
                period = 16;
            if (tlvPm && tlvPm != configuredPm &&
                (!fMasterPresenceMode || fMasterPresenceMode != tlvPm))
                setProperty("AWDLMasterPresenceMode", tlvPm, 32);
            // Fixed header bytes 8..11 / 12..15 are phy_tx / target_tx (us,
            // little-endian). Their difference may be the delay between building
            // the frame (tx_down_counter) and sending it [inferred]; recorded
            // for now, not applied.
            uint32_t phyTx = af[8] | (af[9] << 8) | (af[10] << 16) | ((uint32_t)af[11] << 24);
            uint32_t targetTx = af[12] | (af[13] << 8) | (af[14] << 16) | ((uint32_t)af[15] << 24);
            int64_t txDelay = (int32_t)(phyTx - targetTx);
            if (txDelay < 0 || txDelay > 100000)
                txDelay = 0;
            int64_t boundary = (int64_t)rxUs + (int64_t)down * 1024;
            uint16_t seq = (uint16_t)(nextSeq / pm * pm + pm);

            // Error of our timeline at that boundary.
            const uint32_t slot = uint32_t(period) * pm * 1024;
            int64_t d = boundary - fRefUs;
            int64_t k = d >= 0 ? (d + slot / 2) / slot : -((-d + slot / 2) / slot);
            int64_t err = d - k * slot;
            int16_t seqErr = (int16_t)(seq - (uint16_t)(fRefSeq + k * pm));
            fLastSyncErrUs = err;
            setProperty("AWDLSyncTxDelayUs", (uint64_t)txDelay, 32);

            // The peer manager tolerates +/-10 ms between AW starts. Ignore a
            // single large outlier (rx latency spike); re-anchor only when the
            // error persists, the sequence differs or we are not locked yet.
            const int64_t kOutlierUs = 6000;
            bool large = err > kOutlierUs || err < -kOutlierUs;
            if (fSyncUpdates && !fAwaitingMasterSync && !seqErr && large && ++fSyncOutliers < 3) {
                setProperty("AWDLSyncOutliers", fSyncOutliersTotal + 1, 64);
                fSyncOutliersTotal++;
                return;
            }
            fSyncOutliers = 0;

            // The MI cursor is relative to fRefUs. A normal sync can move the
            // anchor several slots without changing the next physical MI.
            const bool live = rxUs < fTxEndUs;
            if (live) {
                if (slot == slotUs() && pm == configuredPm && !seqErr)
                    fNextMiSlotK -= k;
                else
                    fNextMiSlotK = ItlAWDL::slotFloor(int64_t(fTxPeriodicSync ?
                        MAX(rxUs, fTxSlotUs) : fTxSlotUs) - boundary, slot);
            }
            fRefUs = boundary;
            fRefSeq = seq;
            fMasterPresenceMode = pm;
            fMasterSlotUs = slot;
            fAwaitingMasterSync = false;
            if (live)
                scheduleTxTimer();
            fSyncUpdates++;
            if (fSyncUpdates <= 4 || (fSyncUpdates & 0x3f) == 0 || seqErr) {
                setProperty("AWDLSyncSeqErr", (uint64_t)(int64_t)seqErr, 32);
                publishSyncState();
            }
            scheduleNextAW(hostUs());
            return;
        }
        off += 3 + tlen;
    }
}

/*
 * programChipWithNewMaster changes the selected parent. Its next AW must use
 * that parent's clock immediately, not after the next synchronization frame:
 * the old clock and the elected one can differ by tens of thousands of AW
 * sequence numbers, which IO80211 treats as a fatal Data-mode resync.
 * Anchor from the newest TLV 4 already received from the parent, or from the
 * elected root when this is a direct one-hop election.
 */
void AirportItlwmAWDLInterface::
resyncMasterClock(uint64_t nowUs)
{
    static const ether_addr zero = {};
    const auto resetWindow = [this]() {
        fSyncOutliers = 0;
        fTxPending = 0;
        fTxSlotUs = fTxEndUs = fTxDataUs = fTxPollUs = fPeerPauseUs = fTxBackoffUntilUs = 0;
        fNextPsfUs = fPsfRetryUs = fTxMIRetryUs = fTxUnicastMIUs = 0;
        fTxPeriodicSync = false;
        fNextMiSlotK = 0;
        if (fTxTimer)
            fTxTimer->cancelTimeout();
    };
    if (isSyncMaster()) {
        fMasterPresenceMode = 0;
        fMasterSlotUs = 0;
        fAwaitingMasterSync = false;
        const uint16_t pm = presenceMode();
        closeAW();
        fRefUs = nowUs;
        fRefSeq = (uint16_t)(((nowUs / 1000) & 0x3fff) / pm * pm + pm);
        fLastValid = false;
        resetWindow();
        postAWEvents();
        scheduleNextAW(nowUs);
        scheduleAlignedListen(nowUs);
        return;
    }

    const PeerSchedule *clockPeer = nullptr;
    const auto findClock = [&](const ether_addr &address) -> const PeerSchedule * {
        if (IEEE80211_ADDR_EQ(&address, &zero))
            return nullptr;
        for (const auto &peer : fPeers) {
            if (!IEEE80211_ADDR_EQ(&peer.mac, &address) || !peer.seenUs ||
                peer.seenUs > nowUs || nowUs - peer.seenUs > kPeerStaleUs ||
                !peer.pm || !peer.slotUs)
                continue;
            return &peer;
        }
        return nullptr;
    };
    if (!IEEE80211_ADDR_EQ(&fSyncParent, &fSyncMaster))
        clockPeer = findClock(fSyncParent);
    if (!clockPeer)
        clockPeer = findClock(fSyncMaster);

    if (!clockPeer) {
        resetWindow();
        closeAW();
        fAwaitingMasterSync = true;
        setProperty("AWDLMasterClock", "waiting for the elected parent");
        return;
    }

    const ItlAWDL::TimelineClock peerClock{
        clockPeer->refUs, clockPeer->refSeq, clockPeer->pm, clockPeer->slotUs
    };
    int64_t refUs;
    uint16_t refSeq;
    if (!ItlAWDL::timelineNow(peerClock, nowUs, &refUs, &refSeq))
        return;

    closeAW();
    fRefUs = refUs;
    fRefSeq = refSeq;
    fMasterPresenceMode = clockPeer->pm;  // the AW step per extended AW; a peer is only kept at presence 4
    fMasterSlotUs = clockPeer->slotUs;
    fAwaitingMasterSync = false;
    fLastValid = false;
    ++fSyncUpdates;
    resetWindow();
    char state[144];
    snprintf(state, sizeof(state), "peer=%s seq=%u slot_us=%u parent_seq=%u",
        ether_sprintf(clockPeer->mac.octet), refSeq, clockPeer->slotUs, clockPeer->refSeq);
    setProperty("AWDLMasterClock", state);
    /*
     * Publish the current master slot now. Waiting for the next boundary
     * would skip one sequence value during the master switch, which IO80211's
     * sanityCheckAWStart reports as a Data-mode resync.
     */
    postAWEvents();
    scheduleNextAW(nowUs);
    scheduleAlignedListen(nowUs);
}

// 2b: the station stays on the AP channel. When that is not the channel of
// this AW slot, ask the firmware for a short off-channel visit (iwx listen
// scan) so AWDL frames sent in the AW can be heard. Only every
// kListenEveryNthSlot-th such slot, to keep the station link usable.
// Defaults; both can be changed at run time (setProperties). A new listen is
// refused while one is pending or running, which bounds the duty cycle.
enum : unsigned {
    kListenDwellTU = 160,
    kListenEveryNthSlot = 1,
    kListenDwellMinTU = 16,
    kListenDwellMaxTU = 1000,
};
IOReturn AirportItlwmAWDLInterface::
setProperties(OSObject *properties)
{
    OSDictionary *d = OSDynamicCast(OSDictionary, properties);
    // Only while the experimental listen is on, so a stock -itlawdl boot
    // exposes no new writable state.
    if (!d || !awListenAllowed())
        return IO80211AWDLProtocol::setProperties(properties);
    bool handled = false;
    if (OSNumber *n = OSDynamicCast(OSNumber, d->getObject("AWDLListenDwellTU"))) {
        uint32_t v = n->unsigned32BitValue();
        if (v < kListenDwellMinTU || v > kListenDwellMaxTU)
            return kIOReturnBadArgument;
        fListenDwellTU = v;
        handled = true;
    }
    if (OSNumber *n = OSDynamicCast(OSNumber, d->getObject("AWDLListenEveryNth"))) {
        uint32_t v = n->unsigned32BitValue();
        if (v < 1 || v > 64)
            return kIOReturnBadArgument;
        fListenEveryNth = v;
        handled = true;
    }
    if (OSNumber *n = OSDynamicCast(OSNumber, d->getObject("AWDLListenAlign"))) {
        // Called on a user thread; the timers and peer state belong to the work loop.
        uintptr_t align = n->unsigned32BitValue() != 0;
        handled = true;
        if (_fCommandGate)
            _fCommandGate->runAction([](OSObject *, void *self, void *value, void *, void *) -> IOReturn {
                auto that = static_cast<AirportItlwmAWDLInterface *>(self);
                that->fListenAlign = (uint32_t)(uintptr_t)value;
                if (!that->fListenAlign) {
                    that->fListenAlignedActive = false;
                    that->fListenAlignedAtUs = 0;
                    if (that->fListenTimer)
                        that->fListenTimer->cancelTimeout();
                } else if (!that->fListenAlignedActive) {
                    that->scheduleAlignedListen(hostUs());
                }
                return kIOReturnSuccess;
            }, this, (void *)align);
    }
    if (!handled)
        return IO80211AWDLProtocol::setProperties(properties);
    setProperty("AWDLListenDwellTU", fListenDwellTU, 32);
    setProperty("AWDLListenEveryNth", fListenEveryNth, 32);
    setProperty("AWDLListenAlign", fListenAlign, 32);
    // Counters are published in batches; this gives callers an exact snapshot.
    publishListenState();
    AWDL_LOG("listen dwell %u TU every %u align %u", fListenDwellTU, fListenEveryNth, fListenAlign);
    return kIOReturnSuccess;
}

void AirportItlwmAWDLInterface::
publishListenState()
{
    {
        // "mac frames maxGapMs over6s ageMs" for each transmitter heard recently.
        char g[512];
        size_t o = 0;
        uint64_t now = hostUs();
        for (unsigned i = 0; i < kRxGapSlots && o < sizeof(g) - 64; i++) {
            const RxGap &e = fRxGap[i];
            if (!e.lastUs || now - e.lastUs > 120000000)
                continue;
            o += snprintf(g + o, sizeof(g) - o, "%02x%02x %u %llu %u %llu; ", e.mac[4], e.mac[5], e.count,
                          e.maxGapUs / 1000, e.over6s, (now - e.lastUs) / 1000);
        }
        g[o] = 0;
        setProperty("AWDLRxGap", g);
    }

    setProperty("AWDLRxChan6", fRxAFChan6, 64);
    setProperty("AWDLRxChan44", fRxAFChan44, 64);
    setProperty("AWDLRxChan149", fRxAFChan149, 64);
    setProperty("AWDLRxChanOther", fRxAFChanOther, 64);
    setProperty("AWDLListenStarted", fListenStarted, 64);
    setProperty("AWDLListenBusy", fListenBusy, 64);
    setProperty("AWDLListenAligned", fListenAligned, 64);
    setProperty("AWDLListenNoSlot", fListenNoSlot, 64);
    setProperty("AWDLListenHandover", fListenHandover, 64);
    setProperty("AWDLListenHunt", fListenHunt, 64);
    setProperty("AWDLListenAlignedActive", fListenAlignedActive);
    setProperty("AWDLListenRecovered", fListenRecovered, 64);
    setProperty("AWDLPeerUpdates", fPeerUpdates, 64);
    setProperty("AWDLPeerPredHit", fPeerPredHit, 64);
    setProperty("AWDLPeerPredMiss", fPeerPredMiss, 64);
    setProperty("AWDLPeerErrUs", (uint64_t)(fPeerLastErrUs < 0 ? -fPeerLastErrUs : fPeerLastErrUs), 32);
    const auto *selected = preferredPeerSchedule(hostUs());
    setProperty("AWDLPeerSocialMap", selected ? selected->socialMap : 0, 32);
    if (selected) {
        char seq[16 * 4 + 1] = {};
        uint8_t slot44 = 0;
        for (unsigned i = 0, n = 0; i < 16; i++) {
            n += snprintf(seq + n, sizeof(seq) - n, " %u", selected->channels[i]);
            if (selected->channels[i] == 44)
                slot44++;
        }
        setProperty("AWDLPeerChanSeq", seq);
        // A zero first sample matters when 44 is our only common 5 GHz channel.
        const bool changed = !fPeerSeq44Seen || slot44 != fPeerSeq44Last;
        if (!fPeerSeq44Seen || slot44 < fPeerSeq44Min)
            fPeerSeq44Min = slot44;
        if (slot44 > fPeerSeq44Max)
            fPeerSeq44Max = slot44;
        fPeerSeq44Seen = true;
        if (changed) {
            /*
             * When the peer's plan loses or regains its 44 slots. The value alone cannot be
             * matched to the stalls in a transfer capture; the timestamp can, and it uses the
             * same since-boot clock as AWDLActivationState's uptime_us.
             */
            const uint64_t at = hostUs();
            XYLog("AWDL peer 44 slots %u -> %u at %llu us (plan lost/regained the shared window)\n",
                fPeerSeq44Last, slot44, (unsigned long long)at);
            fPeerSeq44Last = slot44;
            setProperty("AWDLPeerSeq44", (uint64_t)slot44, 32);
            setProperty("AWDLPeerSeq44Min", (uint64_t)fPeerSeq44Min, 32);
            setProperty("AWDLPeerSeq44Max", (uint64_t)fPeerSeq44Max, 32);
            setProperty("AWDLPeerSeq44At", at, 64);
        }
        const auto &calib = selected->calib;
        char state[192];
        snprintf(state, sizeof(state),
            "offset=%u calibrated=%d frames=%u away=%u/%u cal=%u refute=%u decal=%u jumps=%llu rej=%u",
            calib.entryOffset(), calib.calibrated ? 1 : 0, calib.binFrames, calib.awayFrames,
            calib.checkedFrames, calib.calibrations, calib.refutations, calib.decalibrations,
            (unsigned long long)fPeerPhaseJumps, calib.anchorRejects);
        setProperty("AWDLPeerCalib", state);
    } else {
        removeProperty("AWDLPeerChanSeq");
        removeProperty("AWDLPeerCalib");
    }
    if (fChanSeqValid) {
        // What our TLVs actually carry, which is not macOS's raw plan (AWDLChanSeq).
        const uint64_t now = hostUs();
        const unsigned step = fChanSeq[kChanSeqStep] + 1;
        char adv[16 * 4 + 1] = {};
        for (unsigned i = 0, n = 0; i < 16; i++)
            n += snprintf(adv + n, sizeof(adv) - n, " %u",
                advertisedChannelAt((uint16_t)(i * step), now));
        setProperty("AWDLAdvertisedChanSeq", adv);
        setProperty("AWDLChanSeqGets", fChanSeqGets, 64);
    }
    const uint64_t gets = __atomic_load_n(&fChannelGets, __ATOMIC_ACQUIRE);
    if (gets) {
        const uint64_t reported = __atomic_load_n(&fReportedChannel, __ATOMIC_RELAXED);
        setProperty("AWDLChannelGets", gets, 64);
        setProperty("AWDLReportedChan", uint32_t(reported), 32);
        setProperty("AWDLReportedFlags", reported >> 32, 32);
    }
    {
        char mix[160];
        const auto counts = fPeerMix.counts(hostUs(), kPeerStaleUs);
        snprintf(mix, sizeof(mix), "plans=%u withSecond=%u home=%u second=%u secondMask=0x%04x "
            "peer44=%u peer149=%u peerOther=%u mixed=%d mixedSeen=%u",
            fPlanMix.plans, fPlanMix.withSecond, fPlanMix.now.home, fPlanMix.now.second,
            fPlanMix.now.secondMask, counts.on44, counts.on149, counts.other,
            fPeerMix.mixed ? 1 : 0, fPeerMix.mixedSeen);
        setProperty("AWDLChannelMix", mix);
    }
    ieee80211com *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    if (!ic)
        return;
    const auto stamp = fController->fHalService->awdlRxClock();
    if (fAWRunning && stamp.channel && stamp.addressGeneration == ic->ic_awdl_addr_gen) {
        char value[80];
        snprintf(value, sizeof(value), "channel=%u %s=%llu", stamp.channel,
                 ItlRxTiming::name(stamp.source), stamp.us);
        setProperty("AWDLRxHardwareClock", value);
    } else {
        removeProperty("AWDLRxHardwareClock");
    }
    setProperty("AWDLListenDone", ic->ic_awdl_listen_done, 32);
    setProperty("AWDLPeerPauses", ic->ic_awdl_peer_pauses, 32);
    setProperty("AWDLListenRxAll", ic->ic_awdl_listen_rx_all, 32);
    setProperty("AWDLListenRxBeacon", ic->ic_awdl_listen_rx_beacon, 32);
    setProperty("AWDLListenRxAction", ic->ic_awdl_listen_rx_action, 32);
    {
        // Frame control byte (type/subtype) : count, for every kind of frame heard on the listen channel.
        char fc[64 * 12 + 1];
        size_t o = 0;
        for (unsigned i = 0; i < 64 && o + 12 < sizeof(fc); i++)
            if (ic->ic_awdl_rx_fc[i])
                o += snprintf(fc + o, sizeof(fc) - o, "%02x:%u ", ((i >> 4) << 2) | ((i & 15) << 4), ic->ic_awdl_rx_fc[i]);
        fc[o] = 0;
        setProperty("AWDLRxFc", fc);
        static const char *const names[3] = { "AWDLRxLastAction", "AWDLRxLastProbeReq", "AWDLRxLastOther" };
        for (unsigned k = 0; k < 3; k++) {
            char hex[32 * 2 + 1];
            for (unsigned i = 0; i < ic->ic_awdl_rx_last_len[k]; i++)
                snprintf(hex + i * 2, 3, "%02x", ic->ic_awdl_rx_last_hdr[k][i]);
            hex[ic->ic_awdl_rx_last_len[k] * 2] = 0;
            setProperty(names[k], hex);
        }
    }
    setProperty("AWDLRocSent", ic->ic_awdl_roc_sent, 32);
    setProperty("AWDLRocRespErr", ic->ic_awdl_roc_resp_err, 32);
    setProperty("AWDLRocStarted", ic->ic_awdl_roc_started, 32);
    setProperty("AWDLRocEnded", ic->ic_awdl_roc_ended, 32);
    setProperty("AWDLRocNotScheduled", ic->ic_awdl_roc_not_sched, 32);
    setProperty("AWDLRocStartFail", ic->ic_awdl_roc_start_fail, 32);
    setProperty("AWDLRocEndFail", ic->ic_awdl_roc_end_fail, 32);
    setProperty("AWDLRocEndFailShort", ic->ic_awdl_roc_end_fail_short, 32);
    setProperty("AWDLRocEndFailLastUs", ic->ic_awdl_roc_end_fail_last_us, 32);
    setProperty("AWDLRocChanChanges", ic->ic_awdl_roc_chan_changes, 32);
    setProperty("AWDLRocBandChanges", ic->ic_awdl_roc_band_changes, 32);
    char per[96];
    snprintf(per, sizeof(per), "6:%llu/%llu 44:%llu/%llu 149:%llu/%llu 161:%llu/%llu",
             fListenOnChan[0], fRxAFChan6, fListenOnChan[1], fRxAFChan44,
             fListenOnChan[2], fRxAFChan149, fListenOnChan[3], fRxAFChan161);
    setProperty("AWDLListenByChan", per);
    if (awTxAllowed())
        publishTxState();
    if (awDataAllowed())
        publishDataState();
    setProperty("AWDLRocStaErr", ic->ic_awdl_roc_sta_err, 32);
    setProperty("AWDLRocStaStage", ic->ic_awdl_roc_sta_stage, 32);
    setProperty("AWDLRocStaCode", ic->ic_awdl_roc_sta_code, 32);
    setProperty("AWDLRocQueue", ic->ic_awdl_roc_qid, 32);
    setProperty("AWDLRocLastUs", ic->ic_awdl_roc_last_us, 32);
    setProperty("AWDLRocMinUs", ic->ic_awdl_roc_min_us, 32);
    setProperty("AWDLRocMaxUs", ic->ic_awdl_roc_max_us, 32);
    setProperty("AWDLRocDelayUs", ic->ic_awdl_roc_delay_us, 32);
    setProperty("AWDLRocRxTarget", ic->ic_awdl_roc_rx_target, 32);
    setProperty("AWDLRocRxHome", ic->ic_awdl_roc_rx_home, 32);
    setProperty("AWDLRocRxOther", ic->ic_awdl_roc_rx_other, 32);
    setProperty("AWDLRocRxLastChannel", ic->ic_awdl_roc_rx_last_chan, 32);
    setProperty("AWDLFwGroupSyncROC", ic->ic_awdl_fw_group_sync[1], 32);
    setProperty("AWDLFwGroupDataROC", ic->ic_awdl_fw_group_data[1], 32);
    setProperty("AWDLFwGroupSyncOutsideROC", ic->ic_awdl_fw_group_sync[0], 32);
    setProperty("AWDLFwGroupDataOutsideROC", ic->ic_awdl_fw_group_data[0], 32);
    setProperty("AWDLRxGroupSync", fRxGroupSync, 32);
}

static bool
awCanListenOnHome(const ieee80211com *ic, unsigned home)
{
    return ic->ic_awdl_listen_home || (home &&
        (ic->ic_awdl_listener_chan == home || ic->ic_awdl_listener_rx_chan == home));
}

void AirportItlwmAWDLInterface::
maybeListen(uint32_t slotChannel, uint16_t seq)
{
    if (!awListenAllowed() || !fController || !slotChannel)
        return;
    ieee80211com *ic = fController->fHalService->get80211Controller();
    if (!ic || !ic->ic_awdl_listen)
        return;
    const bool associated = ic->ic_state == IEEE80211_S_RUN && ic->ic_bss &&
        ic->ic_bss->ni_chan && ic->ic_bss->ni_chan != IEEE80211_CHAN_ANYC;
    if (!associated && !ic->ic_awdl_standalone_roc)
        return;
    // As in listenTimerFired, IWX arbitrates a queued offline scan in the HAL.
    if (!ic->ic_awdl_listener_chan &&
        ((ic->ic_wcl_scan_requested && (associated || !ic->ic_awdl_iwx)) ||
         (ic->ic_flags & IEEE80211_F_BGSCAN)))
        return;
    unsigned home = associated ? ieee80211_chan2ieee(ic, ic->ic_bss->ni_chan) : 0;
    if (unsigned forced = awListenChannelOverride())
        slotChannel = forced;
    if (associated && ic->ic_awdl_home_chan) {
        if (home != ic->ic_awdl_home_chan)
            return;
        slotChannel = home;
    } else if (home == slotChannel && !awCanListenOnHome(ic, home)) {
        fListenSkippedHome++;
        return;
    }
    // The peer's timeline is known: the listen timer picks the moments instead.
    if (fListenAlignedActive)
        return;
    if (awDataAllowed() && scheduleOwnListen(hostUs()))
        return;
    if (++fListenSlot % fListenEveryNth)
        return;
    startListen(slotChannel, fListenDwellTU, home, false);
}

int AirportItlwmAWDLInterface::
startListen(unsigned chan, uint32_t dwellTU, unsigned home, bool aligned)
{
    ieee80211com *ic = fController->fHalService->get80211Controller();
    if (!ic || !ic->ic_awdl_listen)
        return ENOTSUP;
    if (!ic->ic_awdl_listener_chan && ic->ic_state == IEEE80211_S_SCAN &&
        ic->ic_awdl_scan_end_us && hostUs() - ic->ic_awdl_scan_end_us < IEEE80211_AWDL_SCAN_SETTLE_US)
        return EBUSY;
    ic->ic_awdl_directed_chan = 0;
    const uint64_t now = hostUs();
    for (const auto &request : fPendingUnicastMI) {
        if (request.expiresUs <= now)
            continue;
        const auto observed = observedPeerChannel(now, request.peer);
        if ((observed ? observed : request.channel) == chan) {
            ic->ic_awdl_directed_chan = (uint8_t)chan;
            break;
        }
    }
    ic->ic_awdl_tx_pending = ((fDataPlane && fDataPlane->txCount() > 0) ||
                              fLowLatencyDataQCount > 0 || fHighDutyChanSeq) ? 1 : 0;
    int err = ic->ic_awdl_listen(ic, (uint8_t)chan, (uint16_t)dwellTU);
    if (err) {
        fListenBusy++;
    } else {
        fListenStarted++;
        if (aligned)
            fListenAligned++;
        int idx = chan == 6 ? 0 : chan == 44 ? 1 : chan == 149 ? 2 : chan == 161 ? 3 : -1;
        if (idx >= 0)
            fListenOnChan[idx]++;
    }
    if (((fListenStarted + fListenBusy) & 0x1f) == 1) {
        publishListenState();
        setProperty("AWDLListenHomeChannel", home, 32);
        setProperty("AWDLListenChannel", chan, 32);
        setProperty("AWDLListenLastErr", err, 32);
    }
    return err;
}

// A listen goes out this long before the slot: the firmware took about 4.4 ms
// from the command to its START notification.
static const int64_t kListenLeadUs = 6000;
// BE200 ROC/SP starts after ~4.7 ms. ForbiddenItlwm sets the AX plan lead to 12 ms at runtime.
static const int64_t kProtectedListenLeadUs = 7000;
static const int64_t kLegacySessionLeadUs = 12000;
// Hunt: each social channel for this long, dwell and pause between listens. The pause keeps
// the station link alive (a beacon every 100 TU still gets through). The first kHuntWindowUs of
// each AWDL session (counted from its first listen) hunt at full pace, then at kHuntLateGapUs.
static const uint64_t kHuntWindowUs = 600000000;
static const uint64_t kHuntStepUs = 3000000;
static const uint32_t kHuntDwellTU = 100;
static const int64_t kHuntGapUs = 60000;
static const uint64_t kCoexHuntGapUs = 1000000;
// After the window, a slower hunt goes on (about 6 % of the airtime) while no peer has been heard: with the window
// over and the schedule unknown, the Mac used to stop listening altogether and an iPhone could not find it again
// until Wi-Fi was restarted (tester report, 2026-11-20).
static const int64_t kHuntLateGapUs = 1500000;
static const uint64_t kPeerReplaceUs = 10000000;
// RTLAirLink's OWLY_LINK_RECENT_ACTION_US is 4 TU. A confirmed data slot
// can use a full AW of RX history, with separate margins for bulk and control.
static const uint64_t kPeerHeardUs = 4 * 1024;
static const uint64_t kPeerDataHeardUs = 16 * 1024;
static const uint64_t kDataMarginUs = 6 * 1024;
static const uint64_t kPeerLeadUs = 2 * 1024;
static const uint64_t kShortDataMarginUs = 3 * 1024;

bool AirportItlwmAWDLInterface::
peerBulkTxActive(const uint8_t *destination, uint64_t now) const
{
    if (!destination || IEEE80211_IS_MULTICAST(destination) ||
        !ItlAWDL::isBulkTxActive(fLastBulkTxUs, now))
        return false;
    if (IEEE80211_ADDR_EQ(&fTxPeer, destination))
        return true;
    for (const auto &peer : fPeers) {
        if ((peer.seenUs || peer.observedUs) && IEEE80211_ADDR_EQ(&peer.mac, destination))
            return ItlAWDL::isBulkTxActive(peer.lastBulkTxUs, now);
    }
    return false;
}

uint64_t AirportItlwmAWDLInterface::
dataFrameGateMarginUs(const uint8_t *destination, size_t length, bool lowLatency,
                      unsigned queueCount, uint64_t now) const
{
    const bool bulk = peerBulkTxActive(destination, now);
    bool stalled = false;
    if (bulk && queueCount <= 2 && length < ItlAWDL::kBulkShortProbeMaxLen) {
        for (const auto &peer : fPeers) {
            if ((peer.seenUs || peer.observedUs) && IEEE80211_ADDR_EQ(&peer.mac, destination)) {
                stalled = peer.lastDataTxUs && now >= peer.lastDataTxUs &&
                    now - peer.lastDataTxUs > ItlAWDL::kBulkTxStallProbeUs;
                break;
            }
        }
    }
    return ItlAWDL::dataFrameGateMarginUs(lowLatency, IEEE80211_IS_MULTICAST(destination),
        length, queueCount, bulk, stalled, kDataMarginUs, kShortDataMarginUs);
}

static int64_t floorDiv(int64_t a, int64_t b)
{
    return ItlAWDL::slotFloor(a, b);
}

// Channel sequence as in a TLV 18 value (seemoo-lab/owl rx.c): count - 1,
// encoding, duplicate count, step count, fill channel (2), then the entries.
bool AirportItlwmAWDLInterface::
parsePeerChanSeq(PeerSchedule &peer, const uint8_t *v, size_t len, ieee80211com *ic,
    uint8_t observedPrimary)
{
    /*
     * The sequence TLV's header, exactly as ForbiddenItlwm's peerSyncFromAction checks it: the
     * duplicate count is 15 (16 entries), the layout is one of the two two-byte forms, the step
     * count is 3 and the fill bytes are 0xff. A sequence that fails any of these is refused rather
     * than read as a schedule - the single-byte layout (v[1] == 0) this used to accept is one
     * upstream never reads, and the TLV 4 payload carries the same header at offset 33.
     */
    if (len < 6 + 2 * 16 || v[0] != 15 || (v[1] != 1 && v[1] != 3) ||
        v[2] != 0 || v[3] != 3 || v[4] != 0xff || v[5] != 0xff)
        return false;
    const size_t size = 2;
    const size_t at = v[1] == 1 ? 1 : 0;
    const bool observedSix = ic && observedPrimary &&
        IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[observedPrimary]);
    const unsigned primary = observedSix ?
        ieee80211_chan2number(ic, &ic->ic_channels[observedPrimary]) : 0;
    for (unsigned i = 0; i < 16; i++) {
        const uint8_t *entry = v + 6 + i * size;
        // An unused entry is two 0xff bytes, which names no channel (upstream leaves it 0 too).
        if (entry[0] == 0xff && entry[1] == 0xff) {
            peer.channels[i] = 0;
            continue;
        }
        uint8_t chan = entry[at];
        if (v[1] == 1 && (entry[0] & 0x1f) == 0x1d) {
            if (chan == 46) chan = 44;
            else if (chan == 151) chan = 149;
        }
        const uint8_t opClass = v[1] == 3 ? entry[1] : 0;
        /*
         * Entry-level validity, with the reference's rules extended to the 6 GHz classes this tree
         * reads: a channel number above 177 names nothing, and when the layout carries an operating
         * class it has to belong to the band the channel is in (81-84 for 2.4 GHz, 115-130 for
         * 5 GHz, 131-137 for 6 GHz). An entry that fails names no channel instead of voiding the
         * whole sequence: the reference returns false there, but it reads no 6 GHz class at all,
         * and one unusable entry would otherwise cost the pause, the gate and the calibration of
         * every other entry too.
         */
        const bool classMatchesBand = v[1] != 3 ||
            (opClass >= 131 && opClass <= 137) ||
            (chan <= 14 ? opClass >= 81 && opClass <= 84 : opClass >= 115 && opClass <= 130);
        if (!chan || chan > 177 || !classMatchesBand) {
            peer.channels[i] = 0;
            continue;
        }
        if (opClass == 131) {
            peer.channels[i] = awdlChannelIndex(ic, chan, IEEE80211_CHAN_6GHZ);
        } else if (opClass >= 132 && opClass <= 134) {
            // Wide classes carry the block center; ROC still uses the observed primary at 20 MHz.
            const unsigned span = 4U << (opClass - 131);
            const unsigned firstCenter = span / 2 - 1;
            const bool validCenter = chan >= firstCenter && chan + firstCenter - 1 <= 233 &&
                (chan - firstCenter) % span == 0;
            peer.channels[i] = validCenter && primary &&
                chan == ((primary - 1) / span) * span + firstCenter ?
                awdlChannelIndex(ic, primary, IEEE80211_CHAN_6GHZ) : 0;
        } else {
            peer.channels[i] = opClass >= 135 && opClass <= 137 ? 0 : awdlChannelIndex(ic, chan, 0);
        }
    }
    peer.hasChannels = true;
    return true;
}

bool AirportItlwmAWDLInterface::
peerScheduleFresh(const PeerSchedule &peer, uint64_t us)
{
    return peer.seenUs && peer.hasChannels && us >= peer.seenUs && us - peer.seenUs <= kPeerStaleUs;
}

unsigned AirportItlwmAWDLInterface::
peerChannelAt(const PeerSchedule &peer, uint64_t us)
{
    return ItlAWDL::peerChannelAt(toScheduleView(peer), us);
}

AirportItlwmAWDLInterface::PeerSchedule &AirportItlwmAWDLInterface::
peerRecord(const uint8_t *address)
{
    auto *oldest = &fPeers[0];
    for (auto &peer : fPeers) {
        const uint64_t seen = MAX(peer.seenUs, peer.observedUs);
        if (seen && IEEE80211_ADDR_EQ(&peer.mac, address))
            return peer;
        if (seen < MAX(oldest->seenUs, oldest->observedUs))
            oldest = &peer;
    }
    return *oldest;
}

bool AirportItlwmAWDLInterface::
airDropDataActive(const PeerSchedule &peer, uint64_t now)
{
    const uint64_t last = MAX(peer.lastDataRxUs, peer.lastDataTxUs);
    return (peer.airDropRoles & kAirDropData) && now >= last && now - last < kCoexResumeGapUs;
}

void AirportItlwmAWDLInterface::
noteAirDropRegistration(const uint8_t *address, const uint8_t *tlvs, size_t length, uint8_t role)
{
    // IO80211AWDLPeerManager::buildAirDropTlv sends a directed version-1
    // registration. The service list and low-latency requests also cover Continuity.
    while (length >= 3) {
        const size_t size = tlvs[1] | (tlvs[2] << 8);
        if (size > length - 3)
            return;
        if (tlvs[0] == 35 && size == 2 && tlvs[3] == 1 && tlvs[4] <= 1) {
            auto &peer = peerRecord(address);
            if (!IEEE80211_ADDR_EQ(&peer.mac, address))
                return;
            const uint64_t now = hostUs();
            peer.bulkRx = {};
            if (tlvs[4]) {
                if (!airDropDataActive(peer, now))
                    peer.airDropRoles &= kAirDropLocal | kAirDropRemote;
                peer.airDropRoles |= role;
            } else {
                peer.airDropRoles &= ~role;
                if (!(peer.airDropRoles & (kAirDropLocal | kAirDropRemote))) {
                    peer.airDropRoles = 0;
                    peer.transfer = {};
                }
            }
            updatePeerChannels(fController->fHalService->get80211Controller(), now);
            return;
        }
        tlvs += 3 + size;
        length -= 3 + size;
    }
}

void AirportItlwmAWDLInterface::
notePeerChannel(const uint8_t *address, uint8_t channel)
{
    if (!fAWRunning || IEEE80211_IS_MULTICAST(address))
        return;
    auto &peer = peerRecord(address);
    if (!IEEE80211_ADDR_EQ(&peer.mac, address)) {
        peer = {};
        IEEE80211_ADDR_COPY(&peer.mac, address);
    }
    peer.observedChannel = channel;
    peer.observedUs = hostUs();
    if ((fDataPlane && fDataPlane->txCount()) || fLowLatencyDataQCount) {
        fDataTxHeard++;
        kickDataTx(peer.observedUs, address);
    }
}

uint8_t AirportItlwmAWDLInterface::
observedPeerChannel(uint64_t now, const uint8_t *address) const
{
    const PeerSchedule *latest = nullptr;
    for (const auto &peer : fPeers) {
        if (!peer.observedUs || peer.observedUs > now || now - peer.observedUs > kPeerStaleUs)
            continue;
        if (address) {
            if (IEEE80211_ADDR_EQ(&peer.mac, address))
                return peer.observedChannel;
        } else if (!latest || peer.observedUs > latest->observedUs) {
            latest = &peer;
        }
    }
    return latest ? latest->observedChannel : 0;
}

const AirportItlwmAWDLInterface::PeerSchedule *AirportItlwmAWDLInterface::
findPeerSchedule(const uint8_t *address, uint64_t us) const
{
    for (const auto &peer : fPeers)
        if (peerScheduleFresh(peer, us) && IEEE80211_ADDR_EQ(&peer.mac, address))
            return &peer;
    return nullptr;
}

ItlAWDL::PeerScheduleView AirportItlwmAWDLInterface::
toScheduleView(const PeerSchedule &peer)
{
    ItlAWDL::PeerScheduleView view{};
    view.refUs = peer.refUs;
    view.refSeq = peer.refSeq;
    view.pm = peer.pm;
    view.slotUs = peer.slotUs;
    memcpy(view.channels, peer.channels, sizeof(view.channels));
    view.hasChannels = peer.hasChannels;
    view.lastDataRxChan = peer.lastDataRxChan;
    view.lastDataRxUs = peer.lastDataRxUs;
    view.offset = peer.calib.entryOffset();
    return view;
}

static bool awdlOffHomeSta(const ieee80211com *ic, uint8_t chan)
{
    const auto *home = ic && ic->ic_bss ? ic->ic_bss->ni_chan : nullptr;
    return ic && ic->ic_state == IEEE80211_S_RUN && !ic->ic_awdl_sta_link_suspended &&
        home && home != IEEE80211_CHAN_ANYC && chan && home->ic_freq != ic->ic_channels[chan].ic_freq;
}

static bool awdlMldVstaOffHome(const ieee80211com *ic, uint8_t chan)
{
    return ic && chan == ic->ic_awdl_listener_chan &&
        ItlAWDL::isMldVstaOffHome(ic->ic_awdl_iwx, ic->ic_awdl_mld_profile,
            ic->ic_awdl_shared_phy, ic->ic_awdl_listener_chan, ic->ic_awdl_tx_qos,
            awdlOffHomeSta(ic, chan));
}

static uint64_t awdlBulkTailDrainUs(const ieee80211com *ic, uint8_t chan,
    bool bulk, bool unicastShort)
{
    return ItlAWDL::bulkTailDrainUs(ic && ic->ic_awdl_peer_pause != nullptr,
        bulk, unicastShort, awdlOffHomeSta(ic, chan), awdlMldVstaOffHome(ic, chan));
}

uint64_t AirportItlwmAWDLInterface::
dataTxTime(const uint8_t *address, uint8_t chan, uint64_t now, uint64_t end, bool shortFrame,
    ItlAWDL::SendGateReason *reasonOut, uint64_t marginOverrideUs) const
{
    if (reasonOut)
        *reasonOut = ItlAWDL::SendGateReason::Open;
    const uint64_t guardUs = 2 * 1024;
    const bool group = IEEE80211_IS_MULTICAST(address);
    const uint64_t marginUs = group || shortFrame ? guardUs :
        (marginOverrideUs ? marginOverrideUs : kDataMarginUs);
    if (now >= end || end - now < marginUs) {
        if (reasonOut)
            *reasonOut = ItlAWDL::SendGateReason::Away;
        return end;
    }
    const auto *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    const bool iwx = ic && ic->ic_awdl_iwx;
    const auto *peer = group ? nullptr : findPeerSchedule(address, now);
    const bool isUnicastBulk = !group && !shortFrame && marginUs > kShortDataMarginUs;
    const bool isUnicastShort = !group && !shortFrame && marginUs <= kShortDataMarginUs;
    const uint64_t tailDrainUs = awdlBulkTailDrainUs(ic, chan, isUnicastBulk, isUnicastShort);
    const uint64_t lookaheadUs = MAX(marginUs, tailDrainUs);
    if (peer && !ItlAWDL::canGatePeer(iwx, peer->calib, peer->seenUs, now)) {
        // The old rotation cannot veto a reply to this peer. Require an actual
        // reception on the current channel before sending without its clock.
        const bool data = peer->lastDataRxChan && peer->lastDataRxUs >= peer->observedUs;
        const uint8_t heard = data ? peer->lastDataRxChan : peer->observedChannel;
        const uint64_t when = data ? peer->lastDataRxUs : peer->observedUs;
        if (heard == chan && when && when <= now && now - when <= kPeerStaleUs)
            return now;
        if (reasonOut)
            *reasonOut = ItlAWDL::SendGateReason::Away;
        return end;
    }
    if (!group) {
        const bool clocked = peer && peer->slotUs && peer->pm;
        const unsigned current = clocked ? peerChannelAt(*peer, now) : 0;
        const unsigned next = clocked ? peerChannelAt(*peer, now + lookaheadUs) : 0;
        if (clocked && !current && peer->lastDataRxChan == chan &&
            peer->lastDataRxUs && peer->lastDataRxUs <= now) {
            // RTLAirLink shared_slot_open: a tail ACK from the preceding slot cannot
            // open an unspecified slot. Require fresh unicast inside this slot.
            const int64_t delta = int64_t(now) - peer->refUs;
            const uint64_t elapsed = delta - floorDiv(delta, peer->slotUs) * peer->slotUs;
            const uint64_t age = now - peer->lastDataRxUs;
            if (age <= kPeerHeardUs && elapsed >= age + kPeerHeardUs &&
                (elapsed + lookaheadUs < peer->slotUs || next == chan))
                return now;
        }
        if (!clocked || (current == chan && next == chan)) {
            const uint64_t dataHeardLimitUs = clocked ? kPeerHeardUs : kPeerDataHeardUs;
            for (const auto &record : fPeers) {
                if (!IEEE80211_ADDR_EQ(&record.mac, address))
                    continue;
                const uint8_t dataChan = record.lastDataRxChan ? record.lastDataRxChan : record.observedChannel;
                if (dataChan == chan && record.lastDataRxUs && record.lastDataRxUs <= now &&
                    now - record.lastDataRxUs <= dataHeardLimitUs)
                    return now;
                if (record.observedChannel == chan && record.observedUs &&
                    record.observedUs <= now && now - record.observedUs <= kPeerHeardUs)
                    return now;
            }
        }
    }

    if (group) {
        for (const auto &record : fPeers)
            if (record.observedChannel == chan && record.observedUs &&
                record.observedUs <= now && now - record.observedUs <= kPeerHeardUs)
                return now;
        uint64_t common = end;
        bool haveSchedule = false;
        for (const auto &record : fPeers) {
            if (!peerScheduleFresh(record, now) ||
                !ItlAWDL::canGatePeer(iwx, record.calib, record.seenUs, now))
                continue;
            haveSchedule = true;
            if (!record.slotUs || !record.pm)
                continue;
            for (uint64_t at = now; at <= end - guardUs;) {
                const int64_t slot = floorDiv(static_cast<int64_t>(at) - record.refUs, record.slotUs);
                const uint64_t start = static_cast<uint64_t>(record.refUs + slot * record.slotUs);
                const uint64_t candidate = MAX(at, start + kPeerLeadUs);
                if (candidate <= end - guardUs && peerChannelAt(record, candidate) == chan &&
                    peerChannelAt(record, candidate + guardUs) == chan) {
                    common = MIN(common, candidate);
                    break;
                }
                at = start + record.slotUs;
            }
        }
        // Our advertised window alone does not put a known receiver on this channel.
        if (haveSchedule)
            return common;
        if (!fChanSeqValid)
            return end;
        const int64_t ownSlot = static_cast<int64_t>(slotUs());
        const uint16_t pm = presenceMode();
        for (uint64_t at = now; at <= end - guardUs;) {
            const int64_t slot = floorDiv(static_cast<int64_t>(at) - fRefUs, ownSlot);
            const uint16_t seq = static_cast<uint16_t>(fRefSeq + slot * pm);
            const int64_t lastSlot = floorDiv(static_cast<int64_t>(at + guardUs) - fRefUs, ownSlot);
            if (ownChannelAt(seq, now) == chan &&
                ownChannelAt(static_cast<uint16_t>(fRefSeq + lastSlot * pm), now) == chan)
                return at;
            at = static_cast<uint64_t>(fRefUs + (slot + 1) * ownSlot);
        }
        return end;
    }

    if (!peer) {
        if (shortFrame) {
            if (reasonOut)
                *reasonOut = ItlAWDL::SendGateReason::Away;
            return end;
        }
        // A Bonjour response can precede the first usable synchronization frame.
        const uint8_t observed = observedPeerChannel(now, address);
        if (!observed || observed == chan)
            return now;
        if (reasonOut)
            *reasonOut = ItlAWDL::SendGateReason::Away;
        return end;
    }

    const bool bypassDoze = fRealTimePeers.contains(peer->mac.octet) || ItlAWDL::shortFrameBypassesDoze(
        shortFrame, marginOverrideUs, kShortDataMarginUs);
    const ItlAWDL::SendGateResult gate = ItlAWDL::evaluateSendGate(
        toScheduleView(*peer), chan, now, end, marginUs, bypassDoze, tailDrainUs);
    if (reasonOut)
        *reasonOut = gate.reason;
    return gate.nextOpenUs;
}

bool AirportItlwmAWDLInterface::
baTxReady(const uint8_t *peer, uint8_t channel) const
{
    const uint64_t now = hostUs();
    if (!fAWRunning || channel != fTxChan || now < fTxSlotUs ||
        now >= fTxEndUs || fTxEndUs - now < 2 * 1024)
        return false;
    // A peer can initiate BA before its first channel sequence after a rebind.
    // Only bootstrap control traffic. A known schedule still owns its away slots.
    if (!findPeerSchedule(peer, now)) {
        const auto observed = observedPeerChannel(now, peer);
        if (observed)
            return observed == channel;
        return fTxPeerUs && now >= fTxPeerUs && now - fTxPeerUs <= kPeerReplaceUs &&
            IEEE80211_ADDR_EQ(&fTxPeer, peer);
    }
    return dataTxTime(peer, channel, now, fTxEndUs, true) == now;
}

const AirportItlwmAWDLInterface::PeerSchedule *AirportItlwmAWDLInterface::
preferredPeerSchedule(uint64_t now) const
{
    // An incoming transfer can start while an older directed TX peer is still cached.
    const PeerSchedule *active = nullptr;
    const PeerSchedule *batch = nullptr;
    uint64_t latest = 0;
    for (const auto &peer : fPeers) {
        if (peer.transfer.active(now) && peerScheduleFresh(peer, now) &&
            (!batch || peer.transfer.untilUs > batch->transfer.untilUs))
            batch = &peer;
        const uint64_t last = MAX(peer.lastDataRxUs, peer.lastDataTxUs);
        if (last > latest && last <= now && now - last <= kPeerCacheActiveUs &&
            peerScheduleFresh(peer, now)) {
            active = &peer;
            latest = last;
        }
    }
    if (batch)
        return batch;
    // A pending service announcement must not move the data listener
    // away from a peer whose file transfer is still making progress.
    if (active && (airDropDataActive(*active, now) ||
        ItlAWDL::BulkRx::active(active->bulkRx.confirmedMs, uint32_t(now / 1000))))
        return active;
    for (const auto &request : fPendingUnicastMI) {
        if (request.expiresUs > now) {
            if (const auto *peer = findPeerSchedule(request.peer, now))
                return peer;
            if (observedPeerChannel(now, request.peer))
                return nullptr;
        }
    }
    if (active)
        return active;
    if (fRangingKeys) {
        for (const auto &key : fRangingKeys->entries)
            if (now < key.deadline)
                if (const auto *ranging = findPeerSchedule(key.peer, now))
                    return ranging;
    }
    if (fTxPeerUs && now - fTxPeerUs <= kPeerReplaceUs) {
        const auto *address = reinterpret_cast<const uint8_t *>(&fTxPeer);
        if (const auto *peer = findPeerSchedule(address, now))
            return peer;
        if (observedPeerChannel(now, address))
            return nullptr;
    }
    for (const auto &peer : fPeers)
        if (peerScheduleFresh(peer, now) && fRealTimePeers.contains(peer.mac.octet))
            return &peer;
    // Until there is a directed request, follow the same peer as the AW clock.
    if (!isSyncMaster()) {
        if (const auto *parent = findPeerSchedule(fSyncParent.octet, now))
            return parent;
        if (const auto *master = findPeerSchedule(fSyncMaster.octet, now))
            return master;
    }
    const auto &peer = fPeers[fListenPeer];
    return peerScheduleFresh(peer, now) ? &peer : nullptr;
}

void AirportItlwmAWDLInterface::
syncTransferPriority(uint64_t now)
{
    if (!fTrackBulkRx || !fController)
        return;
    auto *ic = fController->fHalService->get80211Controller();
    if (!ic)
        return;
    const bool previous = ieee80211_awdl_priority(ic);
    const bool reset = !previous && (fAwdlTrafficMask & kAwdlTrafficTransfer);
    // A firmware stop clears the shared flag before the next timer tick.
    // Data progress can outlive a channel sequence, but never a reset.
    bool active = false;
    for (auto &peer : fPeers) {
        if (reset) {
            peer.transfer = {};
            peer.bulkRx = {};
        } else if (fAWRunning && peer.transfer.active(now)) {
            active = true;
            break;
        }
    }
    if (!reset && previous == active)
        return;
    __atomic_store_n(&ic->ic_awdl_priority, active, __ATOMIC_RELEASE);
    setProperty("AWDLTransferPriority", active);
    XYLog("AWDL transfer priority active=%d reset=%d\n", active, reset);
#ifdef __PRIVATE_SPI__
    if (!active && !ic->ic_awdl_sta_link_suspended &&
        ic->ic_if.iface && (ic->ic_if.if_flags & IFF_RUNNING))
        ic->ic_if.iface->signalOutputThread();
#endif
#ifdef AIRPORT_WCL
    if (active && fController->fNetIf)
        static_cast<AirportItlwmSkywalkInterface *>(fController->fNetIf)->yieldWCLScanToAWDL();
#endif
    if (setAwdlTrafficReason(kAwdlTrafficTransfer, active) != kIOReturnSuccess)
        XYLogE("AWDL: transfer low-latency update failed (active=%d)\n", active);
}

static bool awdlBonjourGroup(const uint8_t *dst)
{
    static const uint8_t group[] = {0x33, 0x33, 0, 0, 0, 0xfb};
    return IEEE80211_ADDR_EQ(dst, group);
}

void AirportItlwmAWDLInterface::
updatePeerChannels(ieee80211com *ic, uint64_t now) const
{
    const auto *peer = preferredPeerSchedule(now);
    const bool active = peer && airDropDataActive(*peer, now);
    if (ic->ic_awdl_airdrop_active != active) {
        ic->ic_awdl_airdrop_active = active;
        IwmAwdlAgg::activityChanged(ic);
    }
    ic->ic_awdl_bulk_rx_ms = peer ? peer->bulkRx.confirmedMs : 0;
    ic->ic_awdl_peer_social_map = peer ? peer->socialMap : 0;
    unsigned secondary = fSecondaryMasterChannel;
    if (ic->ic_awdl_iwx) {
        const auto *channels = reinterpret_cast<const apple80211_channel *>(fChanSeq + kChanSeqEntries);
        const bool full = fChanSeqValid && fChanSeq[kChanSeqCount] == ItlAWDL::kPeerSeqEntries;
        bool secondarySix = false, secondaryFive = false;
        for (unsigned i = 0; i < ItlAWDL::kPeerSeqEntries; ++i) {
            const auto ch = peer ? peer->channels[i] : 0;
            ic->ic_awdl_peer_plan[i] = ch && !IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[ch]) ? ch : 0;
            const bool six = full && (channels[i].flags & APPLE80211_C_FLAG_6GHZ);
            ic->ic_awdl_native_plan[i] = full && !six && channels[i].channel <= 177 ? channels[i].channel : 0;
            if (full && channels[i].channel == secondary) {
                secondarySix |= six;
                secondaryFive |= !six;
            }
        }
        // The secondary-master ioctl carries a number without a band.
        if (secondarySix && !secondaryFive)
            secondary = 0;
        ic->ic_awdl_native_5g = ItlAWDL::nativeFiveGHz(ic->ic_awdl_native_plan, secondary);
    }
    // AUX can carry discovery but not EAPOL data. Request a data-capable
    // listener only on a channel this peer actually visits.
    bool ranging = false;
    if (peer && !ic->ic_awdl_airdrop_active && fRangingKeys) {
        const auto *key = fRangingKeys->find(peer->mac.octet);
        if (key && now < key->deadline) {
            const auto channel = key->channel;
            const auto bit = ItlAWDL::socialBit(channel);
            if (bit && memchr(peer->channels, channel, sizeof(peer->channels)) &&
                ItlAWDL::commonSocialMap(bit, peer->socialMap)) {
                ic->ic_awdl_peer_social_map = bit;
                if (ic->ic_awdl_iwx) {
                    ranging = true;
                    ic->ic_awdl_native_5g = 0;
                }
            }
        }
    }
    if (ic->ic_awdl_iwx)
        ic->ic_awdl_realtime = !ranging && (peer ? fRealTimePeers.contains(peer->mac.octet) :
            (fRealTimePeers.count(false) || fRealTimePeers.count(true)));
    ic->ic_awdl_peer_cycle_tu = peer ?
        (peer->slotUs / IEEE80211_DUR_TU) * nitems(peer->channels) : 0;
    ic->ic_awdl_local_cycle_tu = fChanSeqValid ?
        (slotUs() / IEEE80211_DUR_TU) * fChanSeq[kChanSeqCount] : 0;
    auto &slots = ic->ic_awdl_peer_channel_slots;
    memset(slots, 0, sizeof(slots));
    const auto count = [](auto &slots, uint8_t channel) {
        if (channel == 149)
            slots[0]++;
        else if (channel == 44)
            slots[1]++;
        else if (channel == 6)
            slots[2]++;
    };
    ic->ic_awdl_peer_5g_visits = 0;
    ic->ic_awdl_live_5g = 0;
    if (peer) {
        ic->ic_awdl_peer_5g_visits = ItlAWDL::peerSocialSlots(peer->channels, slots);
        const bool received = peer->lastDataRxUs && peer->lastDataRxUs <= now &&
            now - peer->lastDataRxUs <= kPeerCacheActiveUs;
        const bool nativeLive = ic->ic_awdl_iwx && !ranging && ItlAWDL::nonSocialFiveGHz(peer->lastDataRxChan) &&
            IEEE80211_IS_CHAN_5GHZ(&ic->ic_channels[peer->lastDataRxChan]);
        if (received && (peer->lastDataRxChan == 149 || peer->lastDataRxChan == 44 || nativeLive))
            ic->ic_awdl_live_5g = peer->lastDataRxChan;
    } else {
        count(slots, observedPeerChannel(now));
    }

    // ForbiddenItlwm awdlSchedMacChan: the secondary master comes first.
    // A router channel in the station pairs is not a native AWDL vote.
    if (secondary == 149 || secondary == 44) {
        ic->ic_awdl_pick_5g = (uint8_t)secondary;
        return;
    }
    ic->ic_awdl_pick_5g = 0;
    if (!fChanSeqValid)
        return;
    const auto *channels = reinterpret_cast<const apple80211_channel *>(fChanSeq + kChanSeqEntries);
    uint8_t local[3] = {};
    for (unsigned i = 0; i < fChanSeq[kChanSeqCount]; i++) {
        if (fChanSeq[kChanSeqCount] == ItlAWDL::kPeerSeqEntries && i % 8 >= 6)
            continue;
        if (!(channels[i].flags & APPLE80211_C_FLAG_6GHZ))
            count(local, channels[i].channel);
    }
    if (local[0] != local[1])
        ic->ic_awdl_pick_5g = local[0] > local[1] ? 149 : 44;
}

void AirportItlwmAWDLInterface::
trackPeer(const uint8_t *af, size_t len, const uint8_t *src, uint64_t rxUs, unsigned rxChan)
{
    if (!fAWRunning || !awListenAllowed())
        return;

    auto &old = peerRecord(src);
    const unsigned index = (unsigned)(&old - fPeers);
    const bool samePeer = IEEE80211_ADDR_EQ(&old.mac, src);
    const bool known = samePeer && old.seenUs;
    auto *ic = fController->fHalService->get80211Controller();
    PeerSchedule peer = samePeer ? old : PeerSchedule{};
    // ADDBA or data can allocate the peer before its first sync.
    if (!known)
        peer.calib.assumeZero = true;
    const uint64_t now = hostUs();
    const bool fresh = peerScheduleFresh(peer, now);
    bool reanchored = !fresh;
    if (!fresh) {
        peer.calib.invalidate();
        // Keep the pause ceiling across live plan changes. Stale records start over.
        peer.pauseState = {};
        peer.gateHoldState = {};
        peer.socialMap = 0;
        peer.airDropRoles = 0;
        peer.bulkRx = {};
        peer.transfer = {};
    }
    const bool onSix = ic && rxChan && IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[rxChan]);
    if (onSix) {
        peer.observedChannel = (uint8_t)rxChan;
        peer.observedUs = now;
    }
    const uint8_t observedPrimary = peer.observedUs && now - peer.observedUs <= kPeerStaleUs ?
        peer.observedChannel : 0;
    size_t off = kAWDLFixedHeaderLen;
    bool sync = false;
    uint32_t syncEaw = 0;
    uint64_t syncInto = 0, syncSlot = 0;
    bool haveSyncTiming = false;
    while (off + 3 <= len) {
        const uint8_t type = af[off];
        const uint16_t tlen = af[off + 1] | (af[off + 2] << 8);
        const uint8_t *v = af + off + 3;
        if (off + 3 + tlen > len)
            break;
        if (type == kAWDLSyncParamsTLV && tlen >= 31) {
            const uint16_t down = v[1] | (v[2] << 8);
            const uint16_t period = v[5] | (v[6] << 8);
            const uint16_t presence = v[27];
            const uint16_t nextSeq = v[29] | (v[30] << 8);
            /*
             * TLV 4 byte 27 is the presence mode, not how many AWs an extended AW holds: that is
             * the wire format's four (ForbiddenItlwm's AWDLPeerSchedule.hpp accepts a peer only
             * when the byte reads 4, and derives the extended AW as awPeriod * 4 * 1024). Reading
             * the byte as the multiplier made the slot length, the sequence step and the entry
             * index all scale with it, so a peer reporting anything else would have been timed
             * against a window that was that many times too long or too short.
             */
            if (period >= 8 && period <= 64 && presence == 4 && down <= period * ItlAWDL::kPeerAwPerEaw) {
                const int64_t boundary = (int64_t)rxUs + (int64_t)down * 1024;
                const uint32_t slot = (uint32_t)period * ItlAWDL::kPeerAwPerEaw * 1024;
                // The entry that is current is eaw % 16 plus an offset found from the peer's own
                // frames; this is the extended AW the frame arrived in and how far into it.
                syncEaw = (uint32_t)(nextSeq / ItlAWDL::kPeerAwPerEaw);
                syncInto = (uint64_t)slot - (uint64_t)down * 1024;
                syncSlot = slot;
                haveSyncTiming = true;
                const uint16_t newRefSeq = (uint16_t)(nextSeq / ItlAWDL::kPeerAwPerEaw * ItlAWDL::kPeerAwPerEaw +
                    ItlAWDL::kPeerAwPerEaw);
                const auto anchor = peer.calib.evaluateAnchor(fresh, old.refUs, old.refSeq, old.pm,
                    old.slotUs, old.hasChannels, boundary, newRefSeq, slot);
                if (anchor.accept) {
                    if (index == fListenPeer && fresh && old.slotUs == slot && old.pm)
                        fPeerLastErrUs = anchor.errUs;
                    if (fresh && anchor.phaseJump) {
                        reanchored = true;
                        peer.calib.invalidate();
                        ++fPeerPhaseJumps;
                    }
                    peer.refUs = anchor.acceptedBoundary;
                    peer.refSeq = newRefSeq;
                    peer.pm = ItlAWDL::kPeerAwPerEaw;
                    peer.slotUs = slot;
                }
                sync = true;
                /*
                 * The reference boundary comes from one frame's down counter, and
                 * AWDLPeerErrUs read 20645 us against a 65536 us slot on 2026-12-11. Keep the
                 * inputs that produced it: the next capture then says whether the counter
                 * itself jitters (down wanders between frames) or the unit is wrong (down
                 * never near period*pm), instead of guessing at a filter.
                 */
                char syncState[144];
                snprintf(syncState, sizeof(syncState),
                    "rx_chan=%u down=%u period=%u presence=%u seq=%u slot_us=%u boundary_us=%lld",
                    rxChan, down, period, presence, nextSeq, slot, (long long)boundary);
                setProperty("AWDLPeerSync", syncState);
            }
            if (tlen > 33)
                parsePeerChanSeq(peer, v + 33, tlen - 33, ic, observedPrimary);
        } else if (type == kAWDLChanSeqTLV) {
            parsePeerChanSeq(peer, v, tlen, ic, observedPrimary);
        } else if (type == ItlAWDL::kDataPathTLV) {
            peer.socialMap = ItlAWDL::peerSocialMap(v, tlen);
        }
        off += 3 + tlen;
    }
    if (!sync)
        return;
    /*
     * Feed the peer's own frames into the sequence calibration: a frame heard on our channel can
     * only fall in an entry where the peer is on it, which is what tells rotations apart.
     */
    const bool changed = peer.hasChannels &&
        (!known || memcmp(old.channels, peer.channels, sizeof(peer.channels)));
    if (known && changed)
        peer.calib.noteSequenceChange(rxUs);
    if (haveSyncTiming && peer.hasChannels)
        peer.calib.noteSync(rxUs, syncSlot);
    if (haveSyncTiming && peer.hasChannels && rxChan)
        peer.calib.noteFrame(rxUs, syncEaw, syncInto, syncSlot, peer.channels, (uint8_t)rxChan);
    if (rxChan && known && peerScheduleFresh(old, rxUs)) {
        if (unsigned predicted = peerChannelAt(old, rxUs)) {
            if (predicted == rxChan)
                fPeerPredHit++;
            else
                fPeerPredMiss++;
        }
    }
    const bool retime = changed || reanchored;
    const bool hadPreferred = preferredPeerSchedule(now) != nullptr;
    const bool hadReference = peerScheduleFresh(fPeers[fListenPeer], now);
    IEEE80211_ADDR_COPY(&peer.mac, src);
    peer.seenUs = rxUs;
    fPeers[index] = peer;
    uint8_t slots[3];
    ItlAWDL::peerSocialSlots(peer.channels, slots);
    fPeerMix.note(src, slots[1] ? 44 : slots[0] ? 149 : 0, now, kPeerStaleUs);
    if (!hadReference && peerScheduleFresh(peer, now))
        fListenPeer = index;
    if (ic && peerScheduleFresh(peer, now)) {
        ic->ic_awdl_want_data = 1;
        updatePeerChannels(ic, now);
        if (!fresh)
            refreshNeighbor(src);
    }
    fPeerUpdates++;
    // The new plan can open a slot before a pending directed MI's old retry.
    // An empty data queue must not leave that MI waiting for the next dwell.
    if (retime && now < fTxEndUs) {
        bool rearm = ic && ic->ic_awdl_peer_pause;
        if (rearm)
            fPeerPauseUs = now;
        for (const auto &request : fPendingUnicastMI) {
            if (request.expiresUs <= now || !IEEE80211_ADDR_EQ(request.peer, src))
                continue;
            const uint64_t next = dataTxTime(src, fTxChan, MAX(now, fTxSlotUs), fTxEndUs);
            if (next < fTxEndUs && next < request.expiresUs &&
                (!fTxUnicastMIUs || next < fTxUnicastMIUs)) {
                fTxUnicastMIUs = next;
                rearm = true;
            }
            break;
        }
        if (rearm)
            scheduleTxTimer();
    }
    if ((fDataPlane && fDataPlane->txCount()) || fLowLatencyDataQCount)
        kickDataTx(now, src);
    // Finish the current TX window, then replace any pending channel hunt.
    if (!fListenAlignedActive ||
        (fListenNextHuntGapUs && !hadPreferred && preferredPeerSchedule(now)))
        scheduleAlignedListen(MAX(now, fTxEndUs));
}

unsigned AirportItlwmAWDLInterface::
channelSequenceIndex(uint16_t seq) const
{
    // reportDataPathEvents uses (seq % (count * step)) / step.
    const unsigned step = static_cast<unsigned>(fChanSeq[kChanSeqStep]) + 1;
    return (seq / step) % fChanSeq[kChanSeqCount];
}

const AirportItlwmAWDLInterface::PeerSchedule *AirportItlwmAWDLInterface::
listenerTransfer(const ieee80211com *ic, uint64_t now) const
{
    const auto listener = ic->ic_awdl_listener_chan;
    if (!ic->ic_awdl_shared_phy && listener != 44 && listener != 149 &&
        !(ic->ic_awdl_iwx && ItlAWDL::nonSocialFiveGHz(listener)))
        return nullptr;

    const auto *peer = preferredPeerSchedule(now);
    if (!peer || !memchr(peer->channels, listener, sizeof(peer->channels)))
        return nullptr;

    // Keep a confirmed batch across file gaps, but never pin a shared IWM
    // listener to home when the data was actually exchanged on an AUX visit.
    const bool auxiliary = ic->ic_awdl_aux_map ||
        (ic->ic_awdl_listener_rx_chan && ic->ic_awdl_listener_rx_chan != listener);
    // IWX cannot carry data on its channel 6 discovery ROC. A sender
    // need not wait for a return data frame to protect the standing link.
    const bool discoveryOnly = ic->ic_awdl_iwx && ic->ic_awdl_listener_rx_chan == 6 &&
        !ic->ic_awdl_aux_map;
    if (auxiliary && peer->lastDataRxChan != listener &&
        !(discoveryOnly && peer->transfer.active(now) && peer->lastDataTxUs))
        return nullptr;
    if (peer->transfer.active(now))
        return peer;
    const uint64_t last = auxiliary ? peer->lastDataRxUs : MAX(peer->lastDataRxUs, peer->lastDataTxUs);
    return last && last <= now && now - last <= kPeerCacheActiveUs ? peer : nullptr;
}

static bool awdlNeedsStationBreak(const ieee80211com *ic, bool bulkTxActive = false)
{
    const auto *home = ic->ic_bss ? ic->ic_bss->ni_chan : nullptr;
    const uint8_t chan = ic->ic_awdl_listener_chan;
    const bool onListener = ic->ic_state == IEEE80211_S_RUN && home &&
        home != IEEE80211_CHAN_ANYC && chan && home->ic_freq == ic->ic_channels[chan].ic_freq;
    return ItlAWDL::needsStationBreak(ic->ic_awdl_sta_link_suspended,
        ic->ic_state == IEEE80211_S_INIT || ic->ic_state == IEEE80211_S_SCAN,
        onListener, awdlMldVstaOffHome(ic, chan), bulkTxActive);
}

uint8_t AirportItlwmAWDLInterface::
ownChannelAt(uint16_t seq, uint64_t nowUs) const
{
    const bool bulkTxActive = ItlAWDL::isBulkTxActive(fLastBulkTxUs, nowUs);
    if (!fChanSeqValid)
        return 0;
    const unsigned idx = channelSequenceIndex(seq);
    const auto *channels = reinterpret_cast<const apple80211_channel *>(fChanSeq + kChanSeqEntries);
    const auto *c = &channels[idx];
    auto *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    constexpr unsigned half = ItlAWDL::kPeerSeqEntries / 2;
    const unsigned first = idx / half * half + half - 2;
    const bool stationPair = idx < ItlAWDL::kPeerSeqEntries && idx >= first;
    if (ic && ieee80211_awdl_priority(ic) && ic->ic_awdl_listener_chan &&
        fChanSeq[kChanSeqCount] == ItlAWDL::kPeerSeqEntries) {
        const auto *batch = listenerTransfer(ic, nowUs);
        if (batch && batch->transfer.active(nowUs)) {
            const auto listener = ic->ic_awdl_listener_chan;
            // Only offer a return to infrastructure in a known peer gap.
            // In particular, never reserve a whole pair because BSD has a backlog.
            if (stationPair && awdlNeedsStationBreak(ic, bulkTxActive) && batch->calib.known() &&
                batch->slotUs == slotUs() && batch->pm == presenceMode() &&
                batch->pm == fChanSeq[kChanSeqStep] + 1) {
                const int64_t start = fRefUs +
                    (int64_t(idx) - channelSequenceIndex(fRefSeq)) * int64_t(batch->slotUs);
                const auto view = toScheduleView(*batch);
                if (ItlAWDL::peerChannelAt(view, start) != listener &&
                    ItlAWDL::peerChannelAt(view, start + batch->slotUs - 1) != listener)
                    return 0;
            }
            return listener;
        }
    }
    if (ic && ic->ic_awdl_iwx && ic->ic_awdl_shared_phy && ic->ic_awdl_listener_chan &&
        ic->ic_state == IEEE80211_S_RUN && !ic->ic_awdl_sta_link_suspended && !awdlNeedsStationBreak(ic, bulkTxActive)) {
        // A borrowed PHY remains tuned during the infrastructure slots and
        // gaps in the OS plan. A real discovery visit still takes the radio.
        if (c->channel == 6 && !(c->flags & APPLE80211_C_FLAG_6GHZ) &&
            ic->ic_awdl_listener_rx_chan == 6 && !listenerTransfer(ic, nowUs))
            return 6;
        return ic->ic_awdl_listener_chan;
    }
    if (ic && ic->ic_awdl_shared_phy && !ic->ic_awdl_iwx) {
        // The listener stays on the AP except for scheduled AUX visits. Keep
        // the native discovery slot and space visits by at least a beacon.
        const uint8_t home = ic->ic_awdl_listener_chan;
        if (!ic->ic_awdl_aux_map || !ic->ic_bss || listenerTransfer(ic, nowUs))
            return home;
        if ((c->flags & APPLE80211_C_FLAG_6GHZ) ||
            !(ic->ic_awdl_aux_map & ItlAWDL::socialBit(c->channel)))
            return home;
        const uint32_t returnUs = (32U + ic->ic_bss->ni_intval) * IEEE80211_DUR_TU;
        const unsigned spacing = static_cast<unsigned>((returnUs + slotUs() - 1) / slotUs());
        // The two halves start at native slots 0 and 8. Anchor the visits
        // there so a dense 5 GHz run cannot suppress channel 6 at slot 8.
        const unsigned offset = idx % half;
        if (offset % spacing || (offset && half - offset < spacing))
            return home;
        return (uint8_t)c->channel;
    }
    // Keep the station's pairs and any usable discovery slot. A different
    // native channel leaves room for a timed peer overlap in scheduleOwnListen.
    const bool native = ic && ic->ic_awdl_iwx && ItlAWDL::nonSocialFiveGHz(ic->ic_awdl_listener_chan);
    if (native) {
        const bool sixGHz = c->flags & APPLE80211_C_FLAG_6GHZ;
        if (!sixGHz && c->channel == 6 && ic->ic_awdl_listener_rx_chan == 6)
            return 6;
        // IO80211 needs a nonzero entry zero. Dwell on the same listener
        // we announce, even when only Secondary Master selected it.
        if (!idx && !IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[ic->ic_awdl_listener_chan]))
            return ic->ic_awdl_listener_chan;
        if (sixGHz || c->channel != ic->ic_awdl_listener_chan)
            return 0;
    }
    const auto *peer = ic && fChanSeq[kChanSeqCount] == ItlAWDL::kPeerSeqEntries &&
        (stationPair || c->channel == 6 || (c->flags & APPLE80211_C_FLAG_6GHZ)) ?
        listenerTransfer(ic, nowUs) : nullptr;
    if (peer) {
        if (!stationPair || !awdlNeedsStationBreak(ic, bulkTxActive))
            return ic->ic_awdl_listener_chan;
        // Yield the second slot too under station load, but never take away
        // a sparse peer's only possible rendezvous in the four return slots.
        if (fDataPlane && fDataPlane->stationBusy() &&
            ItlAWDL::countChannelEntries(toScheduleView(*peer), ic->ic_awdl_listener_chan) > 4)
            return 0;
        const int64_t slot = slotUs();
        const int64_t firstUs = fRefUs + (int64_t(first) - channelSequenceIndex(fRefSeq)) * slot;
        const bool earlier = peer->calib.known() && peer->slotUs == slot &&
            peer->pm == presenceMode() && peer->pm == fChanSeq[kChanSeqStep] + 1 &&
            ItlAWDL::earlierStationBreak(toScheduleView(*peer), firstUs, ic->ic_awdl_listener_chan);
        return idx == (earlier ? first : first + 1) ? 0 : ic->ic_awdl_listener_chan;
    }
    if (native)
        return ic->ic_awdl_listener_chan;
    if (c->flags & APPLE80211_C_FLAG_6GHZ) {
        const uint32_t wide = APPLE80211_C_FLAG_40MHZ | APPLE80211_C_FLAG_80MHZ |
            APPLE80211_C_FLAG_160MHZ | APPLE80211_C_FLAG_320MHZ;
        if (!ic || ic->ic_awdl_listener_chan || ic->ic_awdl_home_chan || (c->flags & wide))
            return 0;
        return awdlChannelIndex(ic, c->channel, IEEE80211_CHAN_6GHZ);
    }
    // On a station already on 6, infrastructure entries are not P2P visits.
    // Keep the native discovery entry; the station filter cannot receive awdl0 traffic.
    const bool homeSix = ic && ic->ic_awdl_listener_station == 6 && ic->ic_awdl_listener_rx_chan == 6;
    if (ic && c->channel && c->channel == ic->ic_awdl_listener_rx_chan) {
        if (homeSix && stationPair && fChanSeq[kChanSeqCount] == ItlAWDL::kPeerSeqEntries)
            return 0;
        return ic->ic_awdl_listener_rx_chan;
    }
    if (ic && (ic->ic_awdl_listener_chan == 44 || ic->ic_awdl_listener_chan == 149 ||
        (ic->ic_awdl_listener_chan == 6 && ic->ic_awdl_target_5g_chan))) {
        // Returning to the station costs no AWDL window on the same channel.
        if (stationPair && awdlNeedsStationBreak(ic, bulkTxActive))
            return 0;
        // Only follow a real two-channel plan; an infrastructure entry is not a second AWDL channel.
        if (ic->ic_awdl_dual_plan && ic->ic_awdl_second_chan && c->channel == ic->ic_awdl_second_chan &&
            !ic->ic_awdl_airdrop_active && !ic->ic_awdl_sta_link_suspended && !ic->ic_awdl_live_5g)
            return (uint8_t)c->channel;
        // A recent peer may use 6 in a slot that neither the listener nor the station owns.
        if (!homeSix && idx && ic->ic_awdl_listener_rx_chan == 6 && c->channel != ic->ic_awdl_listener_chan &&
            !ic->ic_awdl_airdrop_active && !ic->ic_awdl_sta_link_suspended && awPeerListenAllowed() &&
            fChanSeq[kChanSeqCount] == ItlAWDL::kPeerSeqEntries) {
            const auto *idle = preferredPeerSchedule(nowUs);
            if (idle && nowUs - idle->seenUs < 3000000 && idle->calib.known() &&
                idle->slotUs == slotUs() && idle->pm == presenceMode() && idle->pm == fChanSeq[kChanSeqStep] + 1) {
                const int64_t start = fRefUs + int64_t(int16_t(seq - fRefSeq)) * idle->slotUs / idle->pm;
                if (start >= 0 && peerChannelAt(*idle, start + idle->slotUs / 2) == 6)
                    return 6;
            }
        }
        // Two peers can number the same physical window differently before
        // election settles. Map the discovery entries on the peer's clock.
        const auto passive = ic->ic_awdl_passive_chan;
        if (idx && passive && awPeerListenAllowed() && ic->ic_awdl_peer_cycle_tu &&
            ic->ic_awdl_peer_channel_slots[0] && !ic->ic_awdl_peer_channel_slots[1] &&
            !ic->ic_awdl_sta_link_suspended && !ic->ic_awdl_airdrop_active) {
            const auto *idle = preferredPeerSchedule(nowUs);
            // Infrastructure entries can still carry data even when excluded
            // from the social preference counts.
            if (idle && memchr(idle->channels, ic->ic_awdl_listener_chan, sizeof(idle->channels)))
                return ic->ic_awdl_listener_chan;
            if (idle && idle->calib.known() && idle->slotUs == slotUs() &&
                idle->pm == presenceMode() && idle->pm == fChanSeq[kChanSeqStep] + 1 &&
                fChanSeq[kChanSeqCount] == ItlAWDL::kPeerSeqEntries) {
                const int64_t slot = idle->slotUs;
                const int64_t start = fRefUs + (int64_t(idx) - channelSequenceIndex(fRefSeq)) * slot;
                const int64_t k = floorDiv(start + slot / 2 - idle->refUs, slot);
                const unsigned entry = (idle->refSeq / idle->pm + k + idle->calib.entryOffset()) &
                    (ItlAWDL::kPeerSeqEntries - 1);
                const auto target = idle->channels[entry];
                // Retain the native discovery budget even for a dense peer plan.
                if (target == passive && channels[entry].channel == passive)
                    return passive;
                if (!homeSix && target == 6 && ic->ic_awdl_listener_rx_chan == 6)
                    return 6;
            } else if (c->channel == passive) {
                return passive;
            }
        }
        return ic->ic_awdl_listener_chan;
    }
    // A standing link cannot follow the rest of the system's hopping sequence. Keep idle slots.
    if (c->channel && ic && ic->ic_awdl_listener_chan)
        return ic->ic_awdl_listener_chan;
    if (c->channel && ic && ic->ic_awdl_home_chan)
        return ic->ic_awdl_home_chan;
    return (uint8_t)c->channel;
}

uint8_t AirportItlwmAWDLInterface::
advertisedChannelAt(uint16_t seq, uint64_t nowUs) const
{
    if (!fChanSeqValid)
        return 0;
    const unsigned idx = channelSequenceIndex(seq);
    const auto *channels = reinterpret_cast<const apple80211_channel *>(fChanSeq + kChanSeqEntries);
    const auto *c = &channels[idx];
    auto *ic = fController ? fController->fHalService->get80211Controller() : nullptr;

    uint8_t ch = ownChannelAt(seq, nowUs);
    // Like ForbiddenItlwm's schedch6quiet, keep the actual management
    // visit but never offer it to the peer as a unicast data window.
    if (ic && (ch == ic->ic_awdl_passive_chan ||
        ieee80211_awdl_management_only(ic, ch)))
        ch = 0;
    // IWM can retune its only listener for discovery. Advertise its actual
    // data target, leaving the discovery and infrastructure entries free.
    if (ic && ic->ic_awdl_listener_chan == 6 && !ic->ic_awdl_shared_phy && ic->ic_awdl_standalone_roc)
        ch = idx == 8 || idx % 8 >= 6 ? 0 : ic->ic_awdl_target_5g_chan;
    // An entry the peer cannot encode (a DFS channel, say) makes it drop the whole action frame.
    if (ch && ic &&
        !IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[ch]) && !ItlAWDL::fixedScheduleChannel(ch))
        ch = 0;

    // Apple IO80211 updateAwdlChanSeq drops the entire action frame if entry 0 is 0.
    // Prefer the standing channel we actually listen on over an unusable macOS channel.
    if (idx == 0 && !ch) {
        if (ic && ic->ic_awdl_announce_home_chan)
            ch = ic->ic_awdl_announce_home_chan;
        else if (ic && ic->ic_awdl_listener_chan)
            ch = ic->ic_awdl_listener_chan;
        else if (c->channel && !(c->flags & APPLE80211_C_FLAG_6GHZ))
            ch = (uint8_t)c->channel;
        if (!ch)
            ch = ItlAWDL::advertisedEntryZero(0, (uint8_t)c->channel,
                ic ? ic->ic_awdl_listener_chan : 0);
    }
    return ch;
}

// Next available slot on our timeline. Channel 0 stays on infrastructure and
// posts no AW start. Dwell for the run of equal-channel slots.
bool AirportItlwmAWDLInterface::
scheduleOwnListen(uint64_t afterUs, uint64_t requestAfterUs)
{
    if (!fListenTimer || !fAWRunning || !fChanSeqValid || !fController)
        return false;
    ieee80211com *ic = fController->fHalService->get80211Controller();
    if (!ic)
        return false;
    const bool associated = ic->ic_state == IEEE80211_S_RUN && ic->ic_bss &&
        ic->ic_bss->ni_chan && ic->ic_bss->ni_chan != IEEE80211_CHAN_ANYC;
    if (!associated && !ic->ic_awdl_standalone_roc)
        return false;
    unsigned home = associated ? ieee80211_chan2ieee(ic, ic->ic_bss->ni_chan) : 0;
    const bool homeOnly = associated && ic->ic_awdl_home_chan != 0;
    const bool allowHome = !associated || homeOnly || awCanListenOnHome(ic, home);
    const uint8_t listener = ic->ic_awdl_listener_chan;
    const bool mldRoc = ic->ic_awdl_standalone_roc && !listener;
    const uint8_t rxChannel = ic->ic_awdl_listener_rx_chan;
    const uint8_t passive = ic->ic_awdl_passive_chan;
    const auto usesRoc = [&](uint8_t channel) {
        return !listener || (ic->ic_awdl_aux_map & ItlAWDL::socialBit(channel)) ||
            (ic->ic_awdl_second_roc && channel == ic->ic_awdl_second_chan) ||
            (channel == rxChannel && !ic->ic_awdl_legacy_protection) || channel == passive;
    };
    const uint32_t standingLimit = listener ? ic->ic_awdl_listener_dwell_limit_tu : 0;
    const bool protectOwnSlots = associated && ic->ic_awdl_listen_home && !homeOnly &&
        (!listener || standingLimit || rxChannel || ic->ic_awdl_aux_map);
    const uint32_t homeTU = protectOwnSlots ? ic->ic_bss->ni_intval : 0;
    const bool protectedListen = standingLimit || mldRoc || rxChannel || ic->ic_awdl_aux_map;
    const int64_t lead = protectedListen ?
        (ic->ic_awdl_legacy_protection || ic->ic_awdl_aux_map ? kLegacySessionLeadUs : kProtectedListenLeadUs) : kListenLeadUs;
    if (homeOnly && home != ic->ic_awdl_home_chan)
        return false;
    uint64_t now = hostUs();
    const bool bulkTxActive = ItlAWDL::isBulkTxActive(fLastBulkTxUs, now);
    const auto *peer = preferredPeerSchedule(now);
    const bool usePeer = awPeerListenAllowed() && peer;
    // A standing listener is already tuned. Advancing by the ROC lead plus
    // one slot can skip the entire peer overlap just after our dwell ends.
    const bool resumeSlot = protectedListen || protectOwnSlots || (listener && usePeer);
    ic->ic_awdl_want_data = peer || peerScheduleFresh(fPeers[fListenPeer], now);
    updatePeerChannels(ic, now);
    const uint64_t from = MAX(afterUs, now);
    const auto armListen = [&](uint8_t chan, uint32_t dwell, uint64_t start,
                               uint64_t txStart, uint64_t huntGapUs, uint64_t resumeUs = 0) {
        if (huntGapUs) {
            if (protectOwnSlots && usesRoc(chan) && chan != home)
                start = MAX(start, fInfraNextRocUs);
            if (standingLimit)
                dwell = MIN(dwell, standingLimit);
        }
        fListenNextChan = chan;
        fListenNextDwellTU = dwell;
        fListenNextTxStartUs = txStart;
        fListenNextEndUs = resumeSlot ? start + (uint64_t)dwell * 1024 : 0;
        fListenNextResumeUs = resumeUs;
        fListenNextHuntGapUs = huntGapUs;
        uint64_t abs;
        nanoseconds_to_absolutetime(start * 1000, &abs);
        fListenTimer->cancelTimeout();
        fListenTimer->wakeAtTime(abs);
        fListenAlignedActive = true;
        fListenAlignedAtUs = start;
        if (huntGapUs)
            fListenHunt++;
        return true;
    };
    uint8_t observedTrafficChannel = 0;
    if (protectOwnSlots && !peer) {
        for (const auto &request : fPendingUnicastMI) {
            if (request.expiresUs > now &&
                (observedTrafficChannel = observedPeerChannel(now, request.peer)))
                break;
        }
        if (!observedTrafficChannel && fTxPeerUs && now - fTxPeerUs <= kPeerReplaceUs)
            observedTrafficChannel = observedPeerChannel(now, reinterpret_cast<const uint8_t *>(&fTxPeer));
    }
    uint8_t huntChan = 0;
    uint64_t huntStart = 0;
    uint64_t huntGap = 0;
    const bool huntAllowed = mldRoc || protectOwnSlots || awHuntAllowed();
    if (huntAllowed && !fHuntStartUs) {
        fHuntStartUs = now;
        fHuntNextUs = now + kHuntGapUs;
    }
    if (huntAllowed && !peer) {
        uint8_t observed = 0;
        for (const auto &request : fPendingUnicastMI) {
            if (request.expiresUs > now && (observed = observedPeerChannel(now, request.peer)))
                break;
        }
        if (!observed && fTxPeerUs && now - fTxPeerUs <= kPeerReplaceUs)
            observed = observedPeerChannel(now, reinterpret_cast<const uint8_t *>(&fTxPeer));
        if (!observed)
            observed = observedPeerChannel(now);
        const bool late = !observed && now - fHuntStartUs >= kHuntWindowUs;
        // A 5 GHz infrastructure channel can also be an advertised AWDL channel.
        uint8_t advertisedHome = 0;
        if (associated && ic->ic_awdl_listen_home && home != 44 && home != 149 &&
            IEEE80211_IS_CHAN_5GHZ(ic->ic_bss->ni_chan) &&
            !(ic->ic_bss->ni_chan->ic_flags & (IEEE80211_CHAN_DFS | IEEE80211_CHAN_NOADHOC))) {
            const auto *channels = reinterpret_cast<const apple80211_channel *>(fChanSeq + kChanSeqEntries);
            for (unsigned i = 0; i < fChanSeq[kChanSeqCount]; i++) {
                if (channels[i].channel == home && !(channels[i].flags & APPLE80211_C_FLAG_6GHZ)) {
                    advertisedHome = (uint8_t)home;
                    break;
                }
            }
        }
        const uint8_t huntChannels[] = { 6, 149, 6, 44, advertisedHome };
        uint8_t list[nitems(huntChannels)];
        unsigned n = 0;
        for (uint8_t ch : huntChannels) {
            if (ch && (allowHome || ch != home) &&
                (!ic->ic_awdl_listen_home || isset(ic->ic_chan_active, ch)))
                list[n++] = ch;
        }
        if (homeOnly || listener) {
            huntChan = homeOnly ? home : listener;
        } else if (observed && isset(ic->ic_chan_active, observed)) {
            huntChan = observed;
        } else if (n) {
            huntChan = list[((now - fHuntStartUs) / kHuntStepUs) % n];
        }
        huntGap = late ? kHuntLateGapUs : kHuntGapUs;
        huntStart = resumeSlot ? MAX(from, fHuntNextUs) : from + huntGap;
        if (mldRoc && huntChan != home)
            huntStart = MAX(huntStart, fInfraNextRocUs);
        // Keep the P2P receive filter open while looking for the first sync frame.
        ic->ic_awdl_want_data = 1;
        if (huntChan && !mldRoc && !protectOwnSlots)
            return armListen(huntChan, kHuntDwellTU, huntStart, 0, huntGap);
        if (protectOwnSlots)
            huntGap = MAX(huntGap, kCoexHuntGapUs);
    }
    const int64_t slot = (int64_t)slotUs();
    const uint16_t pm = presenceMode();
    const bool transferring = fChanSeq[kChanSeqCount] == ItlAWDL::kPeerSeqEntries &&
        listenerTransfer(ic, now);
    const bool nativeListener = ic->ic_awdl_iwx && ItlAWDL::nonSocialFiveGHz(listener);
    const uint32_t halfCycleTU = uint32_t(slot / IEEE80211_DUR_TU) * (ItlAWDL::kPeerSeqEntries / 2);
    struct ListenWindow {
        uint64_t requestUs, endUs, txStartUs;
        uint32_t dwell;
        uint8_t channel;
        bool peer;
    };
    const auto *native = reinterpret_cast<const apple80211_channel *>(fChanSeq + kChanSeqEntries);
    const auto findListen = [&](uint64_t searchFrom, uint64_t notBefore) -> ListenWindow {
        int64_t k = resumeSlot ? floorDiv((int64_t)searchFrom - fRefUs, slot) :
            floorDiv((int64_t)searchFrom + lead - fRefUs, slot) + 1;
        for (int i = 0; i < 32; i++, k++) {
            uint16_t seq = (uint16_t)(fRefSeq + k * pm);
            uint8_t chan = ownChannelAt(seq, now);
            // A planned STA break must survive peer-window and observed-channel recovery.
            if (!chan && transferring && (!nativeListener ||
                (channelSequenceIndex(seq) % 8 >= 6 && awdlNeedsStationBreak(ic, bulkTxActive))))
                continue;
            const int64_t slotStart = fRefUs + k * slot;
            int64_t listenStart = slotStart, listenEnd = slotStart + slot;
            const bool passiveSlot = passive && chan == passive;
            if (passiveSlot && (!usePeer || transferring))
                continue;
            const bool peerDiscovery = passive && rxChannel && chan == rxChannel &&
                native[channelSequenceIndex(seq)].channel != chan;
            // Keep receiving peer sync during local gaps so IO80211 retains the peer.
            const bool peerWindow = usePeer && (passiveSlot || peerDiscovery || homeOnly ||
                !chan || (chan == home && !allowHome));
            const bool observedWindow = !chan && observedTrafficChannel;
            if (observedWindow) {
                // ADDBA can reveal the peer's channel before we have its AW sequence.
                chan = observedTrafficChannel;
            } else if (peerWindow) {
                // A peer slot can begin anywhere in our slot. Use the overlap with
                // its actual channel rather than listening on the midpoint's channel early.
                const auto overlap = ItlAWDL::peerWindow(MAX(slotStart, (int64_t)searchFrom),
                    slotStart + slot, peer->refUs, peer->slotUs,
                    [&](int64_t t) { return peerChannelAt(*peer, (uint64_t)t); },
                    [&](unsigned pc) {
                        return (allowHome || pc != home) && (!homeOnly || pc == home) &&
                            (passiveSlot || peerDiscovery ? pc == chan :
                                (!listener || pc == listener ||
                                 (!transferring && pc == rxChannel && pc != home)));
                    });
                chan = overlap.channel;
                if (chan) {
                    listenStart = overlap.startUs;
                    listenEnd = overlap.endUs;
                }
            }
            if (!chan || (!allowHome && chan == home) ||
                (listener && chan != listener && chan != rxChannel && chan != ic->ic_awdl_second_chan &&
                 !passiveSlot && !(ic->ic_awdl_aux_map & ItlAWDL::socialBit(chan))) ||
                (transferring && chan == rxChannel && !nativeListener) ||
                (protectOwnSlots && !isset(ic->ic_chan_active, chan)))
                continue;
            if (!peerWindow && !observedWindow) {
                unsigned run = 1;
                while (run < 16 && !(passive && chan == rxChannel) &&
                    ownChannelAt((uint16_t)(seq + run * pm), now) == chan)
                    run++;
                listenEnd = slotStart + run * slot;
            }
            // A late wakeup can still use the remainder of an advertised slot.
            int64_t start = resumeSlot ? MAX((int64_t)notBefore, listenStart - lead) : listenStart - lead;
            if (resumeSlot && (listenEnd <= (int64_t)searchFrom || listenEnd - start < kListenDwellMinTU * 1024))
                continue;
            // Standing listeners without a firmware dwell cap (e.g. BE200 IBSS/GO) do not need
            // artificial 160 TU (163.8 ms) splits that trigger mid-run kDataMarginUs TX stalls.
            // Bound auxiliary visits to 32 TU and leave time for the next standing slot.
            const bool coexAuxRoc = listener && chan != listener && usesRoc(chan);
            uint32_t dwell = (uint32_t)((listenEnd - start) / IEEE80211_DUR_TU);
            if (coexAuxRoc)
                dwell = MIN(dwell, 32U);
            else if (!listener || chan != listener || standingLimit)
                dwell = MIN(dwell, fListenDwellTU);
            else if (!transferring || (!ieee80211_awdl_priority(ic) && awdlNeedsStationBreak(ic, bulkTxActive)))
                dwell = MIN(dwell, MAX(fListenDwellTU, halfCycleTU));
            if (protectOwnSlots && usesRoc(chan) && chan != home && start < (int64_t)fInfraNextRocUs) {
                const int64_t end = start + (int64_t)dwell * 1024;
                start = (int64_t)fInfraNextRocUs;
                if (end - start < kListenDwellMinTU * 1024)
                    continue;
                dwell = (uint32_t)((end - start) / 1024);
            }
            if (standingLimit)
                dwell = MIN(dwell, standingLimit);
            const uint64_t txStart = protectedListen || (listener && peerWindow) ? (uint64_t)listenStart :
                (peerWindow || observedWindow) ? 0 : (uint64_t)slotStart;
            return { (uint64_t)start, (uint64_t)listenEnd, txStart, dwell, chan, peerWindow };
        }
        return {};
    };

    const uint64_t notBefore = standingLimit && requestAfterUs ? MAX(requestAfterUs, now) : from;
    auto window = findListen(from, notBefore);
    if (window.channel) {
        // Fit a social-channel search between advertised windows, including the return home.
        if (mldRoc && huntChan && huntStart < window.requestUs) {
            const uint32_t gapTU = (uint32_t)((window.requestUs - huntStart) / 1024);
            const uint32_t returnHomeTU = huntChan != home ? homeTU : 0;
            if (gapTU >= returnHomeTU + kListenDwellMinTU)
                return armListen(huntChan, MIN(kHuntDwellTU, gapTU - returnHomeTU), huntStart, 0, huntGap);
        }
        uint64_t resumeUs = 0;
        const uint64_t dwellEnd = window.requestUs + uint64_t(window.dwell) * 1024;
        const bool coexAuxWindow = listener && window.channel != listener && usesRoc(window.channel);
        if (coexAuxWindow && dwellEnd < window.endUs) {
            // Leave the tail idle so the next window can start on time.
            resumeUs = window.endUs;
        }
        if ((standingLimit || usesRoc(window.channel)) && fListenEveryNth == 1 &&
            dwellEnd + (uint64_t)lead > window.endUs) {
            const auto next = findListen(window.endUs, window.requestUs);
            if (next.channel && next.txStartUs >= window.endUs && next.requestUs < dwellEnd &&
                next.requestUs - window.requestUs >= kListenDwellMinTU * 1024) {
                window.dwell = (uint32_t)((next.requestUs - window.requestUs) / 1024);
                // Skip the trimmed tail when selecting the following run.
                resumeUs = window.endUs;
            }
        }
        if (window.peer)
            fListenPeerSlots++;
        return armListen(window.channel, window.dwell, window.requestUs, window.txStartUs, 0, resumeUs);
    }
    if (huntChan)
        return armListen(huntChan, kHuntDwellTU, huntStart, 0, huntGap);
    fListenNoSlot++;
    return false;
}

void AirportItlwmAWDLInterface::
scheduleAlignedListen(uint64_t afterUs, uint64_t requestAfterUs)
{
    fListenAlignedActive = false;
    fListenAlignedAtUs = 0;
    fListenNextTxStartUs = fListenNextEndUs = fListenNextResumeUs = fListenNextHuntGapUs = 0;
    if (awDataAllowed()) {
        scheduleOwnListen(afterUs, requestAfterUs);
        return;
    }
    if (!fListenTimer || !fListenAlign || !fAWRunning || !fController)
        return;
    const uint64_t now = hostUs();
    const auto &peer = fPeers[fListenPeer];
    if (!peerScheduleFresh(peer, now))
        return;
    ieee80211com *ic = fController->fHalService->get80211Controller();
    if (!ic || ic->ic_state != IEEE80211_S_RUN || !ic->ic_bss)
        return;
    unsigned home = ieee80211_chan2ieee(ic, ic->ic_bss->ni_chan);
    unsigned forced = awListenChannelOverride();
    const auto view = toScheduleView(peer);
    int64_t slot = peer.slotUs;
    uint64_t from = afterUs > now ? afterUs : now;
    int64_t k = floorDiv((int64_t)from + kListenLeadUs - peer.refUs, slot) + 1;
    for (int i = 0; i < 32; i++, k++) {
        unsigned chan = ItlAWDL::peerChannelForSlot(view, k);
        if (!chan || (chan == home && !awCanListenOnHome(ic, home)) || (forced && chan != forced))
            continue;
        // Stay for the whole run of slots on this channel, up to the dwell limit.
        unsigned run = 1;
        while (run < 16 && ItlAWDL::peerChannelForSlot(view, k + run) == chan)
            run++;
        uint32_t dwell = (uint32_t)((run * slot + kListenLeadUs) / 1024);
        if (dwell > fListenDwellTU)
            dwell = fListenDwellTU;
        fListenNextChan = (uint8_t)chan;
        fListenNextDwellTU = dwell;
        const uint64_t scheduledUs = (uint64_t)(peer.refUs + k * slot - kListenLeadUs);
        uint64_t abs;
        nanoseconds_to_absolutetime(scheduledUs * 1000, &abs);
        fListenTimer->cancelTimeout();
        fListenTimer->wakeAtTime(abs);
        fListenAlignedActive = true;
        fListenAlignedAtUs = scheduledUs;
        return;
    }
    fListenNoSlot++;
}

void AirportItlwmAWDLInterface::
listenTimerFired(OSObject *owner, IOTimerEventSource *timer)
{
    AirportItlwmAWDLInterface *that = OSDynamicCast(AirportItlwmAWDLInterface, owner);
    if (!that)
        return;
    if (!that->fListenAlignedActive || !that->fAWRunning || !that->fController) {
        that->fListenAlignedActive = false;
        that->fListenAlignedAtUs = 0;
        return;
    }
    const uint64_t now = hostUs();
    const uint8_t chan = that->fListenNextChan;
    const uint64_t txStart = that->fListenNextTxStartUs;
    const uint64_t end = that->fListenNextEndUs;
    const uint64_t resumeUs = that->fListenNextResumeUs;
    uint32_t dwell = that->fListenNextDwellTU;
    const uint64_t huntGap = that->fListenNextHuntGapUs;
    if (end) {
        const uint64_t remainingTU = end > now ? (end - now) / 1024 : 0;
        if (remainingTU < kListenDwellMinTU) {
            that->scheduleAlignedListen(resumeUs ? resumeUs : MAX(now, end), resumeUs ? end : 0);
            return;
        }
        dwell = (uint32_t)MIN(dwell, remainingTU);
    }
    uint64_t nextListen = end ? end : now + (uint64_t)dwell * 1024;
    ieee80211com *ic = that->fController->fHalService->get80211Controller();
    const bool associated = ic && ic->ic_state == IEEE80211_S_RUN && ic->ic_bss &&
        ic->ic_bss->ni_chan && ic->ic_bss->ni_chan != IEEE80211_CHAN_ANYC;
    if (ic && ic->ic_awdl_listen && (associated || ic->ic_awdl_standalone_roc)) {
        unsigned home = associated ? ieee80211_chan2ieee(ic, ic->ic_bss->ni_chan) : 0;
        const bool matches = !associated ? true : ic->ic_awdl_home_chan ?
            home == ic->ic_awdl_home_chan && chan == home :
            home != chan || awCanListenOnHome(ic, home);
        if (matches && !(++that->fListenSlot % that->fListenEveryNth)) {
            // RX can run while the firmware command is waiting for its reply.
            // Only a hunt still waiting on its timer may be replaced by RX.
            that->fListenNextHuntGapUs = 0;
            const bool passive = chan == ic->ic_awdl_passive_chan;
            if (passive) {
                // The peer can move to the data channel while this timer is armed.
                const auto *peer = that->preferredPeerSchedule(now);
                if (!peer || peerChannelAt(*peer, MAX(now, txStart)) != chan ||
                    ic->ic_awdl_peer_channel_slots[1] || ic->ic_awdl_airdrop_active ||
                    ic->ic_awdl_sta_link_suspended) {
                    that->scheduleAlignedListen(now);
                    return;
                }
            }
            const auto usesRoc = [&]() {
                return !ic->ic_awdl_listener_chan || passive ||
                    (ic->ic_awdl_aux_map & ItlAWDL::socialBit(chan)) ||
                    (ic->ic_awdl_second_roc && chan == ic->ic_awdl_second_chan) ||
                    (chan == ic->ic_awdl_listener_rx_chan && !ic->ic_awdl_legacy_protection);
            };
            const bool rocChannel = usesRoc();
            const bool offChannel = associated && ic->ic_awdl_listen_home &&
                (rocChannel || ic->ic_awdl_listener_dwell_limit_tu) && !ic->ic_awdl_home_chan && chan != home;
            if (offChannel && rocChannel && now < that->fInfraNextRocUs) {
                --that->fListenSlot;
                that->scheduleAlignedListen(that->fInfraNextRocUs);
                return;
            }
            // A full AW can fit within one beacon interval. Return home for
            // the next full interval before asking for another foreign channel.
            const uint32_t homeTU = associated ? ic->ic_bss->ni_intval : 0;
            if (offChannel && homeTU)
                dwell = MIN(dwell, homeTU);
            const uint64_t dwellEnd = now + (uint64_t)dwell * 1024;
            const uint8_t previousListener = ic->ic_awdl_listener_chan;
            // A queued offline scan may be yielding to this very listener. Let the
            // HAL arbitrate it against the firmware scan state, including during refit.
            const bool scanYield = !previousListener &&
                ((associated && ic->ic_wcl_scan_requested) || (ic->ic_flags & IEEE80211_F_BGSCAN));
#ifdef AIRPORT_WCL
            if (associated && ic->ic_wcl_scan_requested && !ic->ic_wcl_scan_restart &&
                (previousListener ? ic->ic_awdl_iwx :
                    (that->fHighDutyChanSeq || that->fLowLatencyDataQCount ||
                     (that->fDataPlane && that->fDataPlane->txCount())))) {
                auto *infra = static_cast<AirportItlwmSkywalkInterface *>(that->fController->fNetIf);
                if (infra)
                    infra->yieldWCLScanToAWDL();
            }
#endif
            const int err = scanYield ? EBUSY : that->startListen(chan, dwell, home, true);
            if (!that->fAWRunning || !that->fListenAlignedActive ||
                that->fListenNextEndUs != end || that->fListenNextChan != chan ||
                that->fListenNextTxStartUs != txStart || that->fListenNextResumeUs != resumeUs)
                return;
            if (!previousListener && ic->ic_awdl_listener_chan && ic->ic_awdl_listener_chan != chan) {
                that->scheduleAlignedListen(hostUs());
                return;
            }
            if (huntGap)
                that->fHuntNextUs = dwellEnd + huntGap;
            if (!err) {
                if (awDataAllowed())
                    that->fListenOwn++;
                const uint16_t sessionLimit = ic->ic_awdl_listener_dwell_limit_tu;
                const uint64_t txEnd = sessionLimit ?
                    MIN(dwellEnd, now + uint64_t(sessionLimit) * 1024) : dwellEnd;
                // The first window can establish a listener after the timer was armed as ROC.
                if (sessionLimit) {
                    nextListen = MIN(nextListen, txEnd);
                    if (resumeUs)
                        that->fListenHandover++;
                }
                if (!passive && (chan != ic->ic_awdl_listener_rx_chan || chan == ic->ic_awdl_listener_tx_chan))
                    that->scheduleTx(chan, txStart ? txStart : now + kListenLeadUs, txEnd);
                if (offChannel && usesRoc()) {
                    that->fInfraNextRocUs = dwellEnd + (uint64_t)homeTU * 1024;
                    nextListen = dwellEnd;
                }
            } else if (!scanYield && end && !huntGap && (err == EBUSY || err == EAGAIN)) {
                const bool hardScanBusy = err == EBUSY &&
                    (ic->ic_awdl_listener_stage == 8 || ic->ic_awdl_listener_stage == 11 ||
                     ic->ic_awdl_listener_stage == 13 || ic->ic_wcl_scan_requested ||
                     (ic->ic_flags & IEEE80211_F_BGSCAN));
                if (!hardScanBusy) {
                    // A previous ROC can still be waiting for its END notification.
                    const uint64_t retryTU = ic->ic_awdl_listener_dwell_limit_tu ? 1 : 4;
                    const uint64_t retry = hostUs() + retryTU * 1024;
                    if (retry + kListenDwellMinTU * 1024 <= end) {
                        --that->fListenSlot;
                        uint64_t abs;
                        nanoseconds_to_absolutetime(retry * 1000, &abs);
                        timer->wakeAtTime(abs);
                        that->fListenAlignedAtUs = retry;
                        return;
                    }
                }
            }
        }
    }
    that->scheduleAlignedListen(resumeUs ? resumeUs : nextListen, resumeUs ? end : 0);
}

#pragma mark - stage 3 step 1: transmit (host side of the firmware PSF / MI engine)

// The peer manager hands down TLVs only (see updateSyncFrameTemplate). Broadcom firmware
// adds the 802.11 header, the AWDL fixed header, the synchronization
// parameters (TLV 4) and the channel sequence (TLV 18). We do the same and
// send during an aligned listen dwell, on the P2P station's queue, in the
// peer's AW: PSF at 1 ms, data at 4 ms and MI at its requested offset.
static const uint8_t kAWDLBssid[6] = { 0x00, 0x25, 0x00, 0xff, 0x94, 0x73 };
static const uint8_t kAWDLBroadcast[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
static const uint32_t kTxPSFAtUs = 1000;
static const uint32_t kTxDataAtUs = 4000;
enum : uint8_t {
    kAWDLSubtypePSF = 0,
    kAWDLSubtypeMI = 3,
};

void AirportItlwmAWDLInterface::
setTxReclaimHook(bool enabled)
{
    if (!fTxTimer)
        return;
    auto *loop = fTxTimer->getWorkLoop();
    loop->runAction([](OSObject *owner, void *arg, void *, void *, void *) -> IOReturn {
        auto *self = static_cast<AirportItlwmAWDLInterface *>(owner);
        auto *ic = self->fController->fHalService->get80211Controller();
        if (!*static_cast<bool *>(arg))
            IwmAwdlAgg::cancel(ic);
        ic->ic_awdl_tx_reclaim = *static_cast<bool *>(arg) ? +[](ieee80211com *ic) {
            auto *controller = OSDynamicCast(AirportItlwm, IC2IFP(ic)->controller);
            auto *that = controller ? controller->fAWDLIf : nullptr;
            // Completion callbacks run on the controller workloop that owns fTxTimer.
            if (!that || that->fInFlushData || !that->fAWRunning ||
                ieee80211_awdl_management_only(ic, that->fTxChan) ||
                ((!that->fDataPlane || !that->fDataPlane->txCount()) && !that->fLowLatencyDataQCount))
                return;
            const uint64_t now = hostUs();
            if (now < that->fTxSlotUs || now >= that->fTxEndUs)
                return;
            if (!IwmAwdlAgg::wake(ic, that->fTxChan, that->fTxSlotUs, that->fTxBackoffUntilUs != 0))
                return;
            const bool wasBackpressure = that->fTxBackoffUntilUs != 0;
            const bool dataDueNow = (that->fTxPending & kTxPendingData) &&
                now >= that->fTxSlotUs + that->fTxDataUs;
            if (!wasBackpressure && !dataDueNow)
                return;
            that->fTxBackoffUntilUs = 0;
            if (that->drainDataNow(now))
                return;
            that->fTxPending |= kTxPendingData;
            that->fTxDataUs = MAX(now - that->fTxSlotUs, kTxDataAtUs);
            that->fTxPollUs = 0;
            that->scheduleTxTimer();
        } : nullptr;
        return kIOReturnSuccess;
    }, this, &enabled);
}

// ForbiddenItlwm 147b383. Preserve first contact and channel 6. A peer
// can enter the listener channel partway through a local slot.
uint64_t AirportItlwmAWDLInterface::
nextRoutinePsfUs(uint64_t now) const
{
    if (fTxChan == 6 || !fLastPsfUs || !fChanSeqValid)
        return now;
    const auto *peer = preferredPeerSchedule(now);
    if (!peer || !peer->calib.known() || !peer->slotUs || !peer->pm ||
        !memchr(peer->channels, fTxChan, sizeof(peer->channels)) || peerChannelAt(*peer, now) == fTxChan)
        return now;
    for (const auto &other : fPeers) {
        if (&other == peer || !other.hasChannels || !other.seenUs || now - other.seenUs >= 10000000)
            continue;
        if (!other.calib.known() || !other.slotUs || !other.pm || peerChannelAt(other, now) == fTxChan)
            return now;
    }
    const auto *ic = fController->fHalService->get80211Controller();
    if (ic && ic->ic_awdl_iwx) {
        if (!ItlAWDL::canGatePeer(true, peer->calib, peer->seenUs, now))
            return now;
        const auto overlap = dataTxTime(kAWDLBroadcast, fTxChan, now, fTxEndUs);
        if (overlap < fTxEndUs)
            return overlap;
    }
    return now - fLastPsfUs >= 1000000 ? now : fTxEndUs;
}

void AirportItlwmAWDLInterface::
scheduleTx(uint8_t chan, uint64_t slotStartUs, uint64_t windowEndUs)
{
    if (!awTxAllowed() || !fTxTimer || !fAWRunning)
        return;
    // Send the native service MI at the first shared discovery visit even
    // when the template was already broadcast on an unshared 5 GHz channel.
    fTxChan = chan;
    fTxSlotUs = slotStartUs;
    fTxEndUs = windowEndUs;
    fTxDataUs = kTxDataAtUs;
    fPeerPauseUs = 0;
    const auto *ic = fController->fHalService->get80211Controller();
    if (ic->ic_awdl_peer_pause)
        fPeerPauseUs = hostUs();
    fTxPollUs = 0;
    fTxBackoffUntilUs = 0;
    fTxUnicastMIUs = 0;
    fTxMIRetryUs = 0;
    for (const auto &request : fPendingUnicastMI) {
        if (request.expiresUs > slotStartUs) {
            fTxUnicastMIUs = slotStartUs;
            break;
        }
    }
    fTxPending = ieee80211_awdl_management_only(ic, chan) ? 0 : kTxPendingData;
    if (ic->ic_awdl_service_ba)
        fTxPending |= kTxPendingBA;
    fTxPeriodicSync = chan == ic->ic_awdl_listener_chan && !ic->ic_awdl_listener_dwell_limit_tu;
    if (fTxPeriodicSync) {
        const int64_t slot = int64_t(slotUs());
        const int64_t k = floorDiv(int64_t(slotStartUs) - fRefUs, slot);
        const uint64_t slotBoundary = uint64_t(fRefUs + k * slot);
        uint32_t period = fSyncParams.availability_window_period;
        if (period < 4 || period > 64)
            period = 16;
        const uint64_t awMid = slotBoundary + uint64_t(period) * 512;
        uint64_t anchored = slotBoundary + kTxPSFAtUs;
        if (slotStartUs > awMid && windowEndUs > slotBoundary + uint64_t(slot) + kTxPSFAtUs)
            anchored = slotBoundary + uint64_t(slot) + kTxPSFAtUs;
        fNextPsfUs = MAX(slotStartUs + kTxPSFAtUs, anchored);
    } else {
        fNextPsfUs = slotStartUs + kTxPSFAtUs;
    }
    fPsfRetryUs = 0;
    fNextMiSlotK = floorDiv(int64_t(slotStartUs) - fRefUs, int64_t(slotUs()));
    scheduleTxTimer();
}

uint64_t AirportItlwmAWDLInterface::
updatePeerPauses(ieee80211com *ic, uint64_t now)
{
    if (!ic || !ic->ic_awdl_peer_pause || !ic->ic_awdl_listener_chan ||
        (ic->ic_state != IEEE80211_S_RUN && !ic->ic_awdl_standalone_roc))
        return 0;
    const uint8_t channel = ic->ic_awdl_listener_chan;
    uint8_t away[nitems(fPeers)][IEEE80211_ADDR_LEN];
    unsigned count = 0;
    uint64_t next = UINT64_MAX;
    constexpr uint64_t observedUs = 4 * 1024;
    for (auto &peer : fPeers) {
        if (!peerScheduleFresh(peer, now) || !peer.slotUs || !peer.pm ||
            !ItlAWDL::canGatePeer(ic->ic_awdl_iwx, peer.calib, peer.seenUs, now)) {
            if (peer.pauseState.paused)
                peer.pauseState.step(false, now);
            continue;
        }
        const uint64_t expires = peer.seenUs + (ic->ic_awdl_iwx ? ItlAWDL::kIwxPeerGateUs : kPeerStaleUs + 1);
        next = MIN(next, expires);
        const bool heardHere = peer.observedChannel == channel && peer.observedUs &&
            now >= peer.observedUs && now - peer.observedUs < observedUs;
        if (heardHere)
            next = MIN(next, peer.observedUs + observedUs);

        const ItlAWDL::PeerScheduleView view = toScheduleView(peer);
        uint64_t transitionUs = UINT64_MAX;
        const bool wantPause = ItlAWDL::evaluatePeerPause(view, channel, now, heardHere, &transitionUs);
        const uint64_t limitUs = ItlAWDL::peerPauseLimitUs(view, channel, now);
        const uint32_t prevForced = peer.pauseState.forcedResumes;
        peer.pauseState.step(wantPause, now, limitUs);
        if (peer.pauseState.forcedResumes > prevForced)
            fPeerPauseForcedResumes += peer.pauseState.forcedResumes - prevForced;
        if (peer.pauseState.paused) {
            IEEE80211_ADDR_COPY(away[count], &peer.mac);
            count++;
        }
        if (transitionUs != UINT64_MAX && transitionUs > now)
            next = MIN(next, transitionUs);
        const uint64_t stateEventUs = peer.pauseState.nextEventUs(now);
        if (stateEventUs != UINT64_MAX)
            next = MIN(next, stateEventUs > now ? stateEventUs : now + 1024);
    }
    publishCoexGateState();
    const int error = ic->ic_awdl_peer_pause(ic, away, count);
    if (error == ENOTSUP)
        return 0;
    if (error)
        next = MIN(next, now + 1024);
    return next == UINT64_MAX ? 0 : next;
}

uint64_t AirportItlwmAWDLInterface::
nextMiTxUs(uint64_t now)
{
    if (!fMITmplLen || !fChanSeqValid || !fTxMIBitmap || now >= fTxEndUs)
        return fTxEndUs;
    const auto *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    const bool discoveryChan = ic && fTxChan == 6 &&
        (ic->ic_awdl_listener_tx_chan == 6 || ic->ic_awdl_target_5g_chan == 44 ||
         (ic->ic_awdl_iwx && ItlAWDL::nonSocialFiveGHz(ic->ic_awdl_target_5g_chan)));
    uint32_t period = fSyncParams.availability_window_period;
    if (period < 4 || period > 64)
        period = 16;
    const uint64_t awUs = uint64_t(period) * 1024;
    const uint64_t maxAwOffset = awUs > 4096 ? awUs - 4096 : kTxPSFAtUs;
    const uint64_t minAwOffset = kTxPSFAtUs + 2048;
    const uint64_t miOffsetUs = (fMIChangedUs || discoveryChan) ? kTxPSFAtUs :
        (fTxMIOffsetUs ? MIN(MAX(uint64_t(fTxMIOffsetUs), minAwOffset), maxAwOffset) : minAwOffset);
    const int64_t slot = int64_t(slotUs());
    // Keep macOS's MI bitmap and the first announcement on discovery.
    // IWX can share the multicast rendezvous even when it starts after
    // the requested MI offset, or when the Mac is the sync master.
    const bool iwx = ic && ic->ic_awdl_iwx;
    const bool followIdle = iwx ? ItlAWDL::data5GHz(fTxChan) :
        (fTxChan == 44 || fTxChan == 149) && !fMIChangedUs && fAfTxMode == 3 && !isSyncMaster();
    const auto *idle = fTxPeriodicSync && followIdle ?
        preferredPeerSchedule(now) : nullptr;
    if (idle && (fRealTimePeers.contains(idle->mac.octet) || !idle->calib.known() ||
        !ItlAWDL::canGatePeer(iwx, idle->calib, idle->seenUs, now) ||
        !ItlAWDL::isPeerDozing(toScheduleView(*idle), fTxChan, now)))
        idle = nullptr;
    const uint64_t slotTime = fTxPeriodicSync ? MAX(now, fTxSlotUs) : fTxSlotUs;
    const int64_t current = floorDiv(int64_t(slotTime) - fRefUs, slot);
    if (fNextMiSlotK < current) {
        fNextMiSlotK = current;
        fTxMIRetryUs = 0;
    }
    for (int64_t k = fNextMiSlotK; fTxPeriodicSync || k == current; ++k) {
        const int64_t boundary = fRefUs + k * slot;
        const int64_t start = MAX(boundary, int64_t(fTxSlotUs));
        if (start >= int64_t(fTxEndUs))
            break;
        const uint64_t end = fTxPeriodicSync ? MIN(fTxEndUs, uint64_t(boundary + slot)) : fTxEndUs;
        const uint16_t seq = uint16_t(fRefSeq + k * presenceMode());
        if (!(fTxMIBitmap & (1U << channelSequenceIndex(seq))))
            continue;
        const uint64_t retry = k == fNextMiSlotK ? fTxMIRetryUs : 0;
        uint64_t at = uint64_t(start) + miOffsetUs;
        if (iwx && idle) {
            const uint64_t earliest = MAX(MAX(now, retry), uint64_t(start) + kTxPSFAtUs);
            const uint64_t overlap = dataTxTime(kAWDLBroadcast, fTxChan, earliest, end);
            if (overlap < end)
                return overlap;
        } else if (idle) {
            const int64_t aw = idle->slotUs / idle->pm;
            const int64_t first = idle->refUs + floorDiv(start - idle->refUs + aw - 1, aw) * aw;
            for (uint64_t t = first + kTxPSFAtUs; t < at && t < end; t += aw) {
                if (peerChannelAt(*idle, t) == fTxChan) {
                    at = t;
                    break;
                }
            }
        }
        at = MAX(at, retry);
        if (at < end)
            return at;
    }
    return fTxEndUs;
}

void AirportItlwmAWDLInterface::
scheduleTxTimer()
{
    uint64_t next = nextMiTxUs(hostUs());
    if (fNextPsfUs)
        next = MIN(next, MAX(fNextPsfUs, fPsfRetryUs));
    if (fTxPending & kTxPendingBA)
        next = MIN(next, fTxSlotUs);
    if (fTxPending & kTxPendingData)
        next = MIN(next, MAX(fTxSlotUs + fTxDataUs, fTxBackoffUntilUs));
    if (fTxUnicastMIUs)
        next = MIN(next, fTxUnicastMIUs);
    next = MAX(next, fTxPollUs);
    if (next >= fTxEndUs)
        next = UINT64_MAX;
    if (fPeerPauseUs)
        next = MIN(next, fPeerPauseUs);
    extern const uint8_t *iwm_awdl_slot_peer(struct ieee80211com *);
    extern uint64_t iwm_awdl_slot(struct ieee80211com *, uint64_t, unsigned, unsigned, uint64_t);
    auto *ic = fController && fController->fHalService ? fController->fHalService->get80211Controller() : nullptr;
    if (const auto *mac = ic ? iwm_awdl_slot_peer(ic) : nullptr) {
        const uint64_t now = hostUs();
        const auto *peer = preferredPeerSchedule(now);
        uint64_t edge = UINT64_MAX;
        unsigned current = 0, following = 0;
        if (peer && peer->hasChannels && peer->slotUs && IEEE80211_ADDR_EQ(mac, &peer->mac)) {
            const auto k = floorDiv(int64_t(now) - peer->refUs, peer->slotUs);
            edge = uint64_t(peer->refUs + (k + 1) * int64_t(peer->slotUs));
            current = peerChannelAt(*peer, now);
            following = peerChannelAt(*peer, edge);
        }
        const uint64_t deadline = iwm_awdl_slot(ic, now, current, following, edge);
        next = MIN(next, deadline);
    }
    fTxTimer->cancelTimeout();
    if (next == UINT64_MAX)
        return;
    uint64_t abs;
    nanoseconds_to_absolutetime(next * 1000, &abs);
    fTxTimer->wakeAtTime(abs);
}

void AirportItlwmAWDLInterface::
sendRangingKeys(ieee80211com *ic, uint64_t now, uint64_t &retryAt)
{
    if (!ic->ic_awdl_tx)
        return;
    for (auto &key : fRangingKeys->entries) {
        if (!key.wantsTx(now) || (key.channel && key.channel != fTxChan) ||
            memcmp(key.local, fMac.octet, 6))
            continue;
        const auto at = dataTxTime(key.peer, fTxChan, now, fTxEndUs, true);
        if (at != now) {
            retryAt = MIN(retryAt, at);
            continue;
        }
        static const uint8_t snap[] = {0xaa,0xaa,3,0,0,0,0x88,0x8e};
        constexpr size_t prefix = sizeof(ieee80211_frame) + sizeof(snap);
        uint8_t buf[prefix + ItlRangingExchange::Header + 32] = {};
        auto *wh = reinterpret_cast<ieee80211_frame *>(buf);
        wh->i_fc[0] = IEEE80211_FC0_TYPE_DATA;
        memcpy(wh->i_addr1, key.peer, 6);
        memcpy(wh->i_addr2, key.local, 6);
        memcpy(wh->i_addr3, ic->ic_awdl_bssid_valid ? ic->ic_awdl_bssid : kAWDLBssid, 6);
        ItlFtm::write16(wh->i_seq, fTxSeq << 4);
        memcpy(buf + sizeof(*wh), snap, sizeof(snap));
        const size_t length = key.compose(ic, buf + prefix);
        const int error = ic->ic_awdl_tx(ic, fTxChan, buf, prefix + length);
        ItlFtm::erase(buf, sizeof(buf));
        if (error) {
            retryAt = MIN(retryAt, now + 1024);
            continue;
        }
        XYLog("FTM key submitted state=%u channel=%u\n", unsigned(key.state), fTxChan);
        ++fTxSeq;
        key.sent(now);
        if (key.state == ItlRangingExchange::State::SendM4)
            finishRangingKey(key, true);
    }
}

void AirportItlwmAWDLInterface::
txTimerFired(OSObject *owner, IOTimerEventSource *)
{
    AirportItlwmAWDLInterface *that = OSDynamicCast(AirportItlwmAWDLInterface, owner);
    if (!that || !that->fAWRunning)
        return;
    uint64_t now = hostUs();
    ieee80211com *ic = that->fController->fHalService->get80211Controller();
    if (that->fPeerPauseUs && now >= that->fPeerPauseUs)
        that->fPeerPauseUs = that->updatePeerPauses(ic, now);
    if (now >= that->fTxEndUs) {
        that->fTxPending = 0;
        that->fTxUnicastMIUs = that->fNextPsfUs = 0;
        if (that->fPeerPauseUs)
            that->scheduleTxTimer();
        return;
    }
    if (now < that->fTxSlotUs) {
        that->scheduleTxTimer();
        return;
    }
    if (!ic || (ic->ic_awdl_tx_ready && !ic->ic_awdl_tx_ready(ic, that->fTxChan))) {
        that->fTxPollUs = now + 1024;
        that->scheduleTxTimer();
        return;
    }
    that->fTxPollUs = 0;
    const auto previousMgmt = that->fTxPSF + that->fTxMI + that->fTxRefused;
    if (that->fTxPending & kTxPendingBA) {
        if (ic->ic_awdl_service_ba && ic->ic_awdl_service_ba(ic) &&
            now + 1024 < that->fTxEndUs)
            that->fTxPollUs = now + 1024;
        else
            that->fTxPending &= ~kTxPendingBA;
    }
    uint64_t elapsed = now >= that->fTxSlotUs ? now - that->fTxSlotUs : 0;
    // An announcement whose content changed (or any ch 6 discovery window) goes
    // out at the start of the window before PSF; otherwise inside the AW after PSF.
    const bool discoveryChan = ic && that->fTxChan == 6 &&
        (ic->ic_awdl_listener_tx_chan == 6 || ic->ic_awdl_target_5g_chan == 44 ||
         (ic->ic_awdl_iwx && ItlAWDL::nonSocialFiveGHz(ic->ic_awdl_target_5g_chan)));
    const bool miFirst = that->fMIChangedUs || (discoveryChan && that->fMITmplLen > 0);
    bool miSentThisTick = false;
    auto announce = [&]() {
        const uint64_t txUs = hostUs();
        if (txUs < that->nextMiTxUs(txUs) || txUs >= that->fTxEndUs)
            return;
        // A standing-window or discovery-window broadcast advertises to any peer listening in this slot.
        const uint64_t at = (that->fTxPeriodicSync || discoveryChan) ?
            (that->fTxEndUs - txUs >= 2 * 1024 ? txUs : that->fTxEndUs) :
            that->dataTxTime(kAWDLBroadcast, that->fTxChan, txUs, that->fTxEndUs);
        if (at != txUs) {
            that->fTxMIRetryUs = at;
            return;
        }
        const int err = that->sendAWDLFrame(true, that->fTxChan, nullptr, that->fMITmpl, that->fMITmplLen);
        if (err == EAGAIN || err == EBUSY || err == ENOBUFS) {
            that->fTxMIRetryUs = txUs + 4 * 1024;
            return;
        }
        if (!err) {
            miSentThisTick = true;
            if (that->fMIChangedUs) {
                that->fMIChangedUs = 0;
                that->fTxMIFirst++;
            }
        }
        ++that->fNextMiSlotK;
        that->fTxMIRetryUs = 0;
    };
    // Give the peer's directed MI the management queue before periodic announcements.
    if (that->fTxUnicastMIUs && now >= that->fTxUnicastMIUs)
        that->sendPendingUnicastMI(hostUs());
    if (miFirst)
        announce();
    if (discoveryChan && miFirst && miSentThisTick)
        that->fNextPsfUs = that->fPsfRetryUs = 0;
    const uint64_t psfNow = hostUs();
    if (that->fNextPsfUs && psfNow >= MAX(that->fNextPsfUs, that->fPsfRetryUs) &&
        psfNow < that->fTxEndUs) {
        int err = 0;
        const bool skip = that->fAfTxMode == 3 && !that->isSyncMaster();
        const uint64_t psfAt = !skip && that->fSyncTmplLen ? that->nextRoutinePsfUs(psfNow) : that->fTxEndUs;
        if (skip)
            that->fTxSkipMode++;
        else if (psfAt == psfNow) {
            // ForbiddenItlwm sync-first: let earlier descriptors retire before timestamping PSF.
            const uint64_t limit = that->fNextPsfUs + 6000;
            if (psfNow < limit && ic->ic_awdl_sync_busy && ic->ic_awdl_sync_busy(ic, that->fTxChan)) {
                that->fTxPollUs = MIN(limit, psfNow + 1024);
                that->scheduleTxTimer();
                return;
            }
            err = that->sendAWDLFrame(false, that->fTxChan, nullptr, that->fSyncTmpl, that->fSyncTmplLen);
        }
        if (psfAt > psfNow && psfAt < that->fTxEndUs) {
            that->fNextPsfUs = psfAt;
            that->fPsfRetryUs = 0;
        } else if (err == EAGAIN || err == EBUSY || err == ENOBUFS) {
            that->fPsfRetryUs = psfNow + 4 * 1024;
        } else if (that->fTxPeriodicSync) {
            const int64_t slot = int64_t(that->slotUs());
            const int64_t curK = floorDiv(int64_t(psfNow) - that->fRefUs, slot);
            const uint64_t syncPeriodTU = ic->ic_awdl_sync_period_tu ?:
                IEEE80211_AWDL_DEFAULT_SYNC_PERIOD_TU;
            int64_t stepSlots = MAX(int64_t(1), (int64_t(syncPeriodTU * 1024ULL) + slot - 1) / slot);
            if (const auto *peer = that->preferredPeerSchedule(psfNow)) {
                const uint64_t nextSlotBoundary = uint64_t(that->fRefUs + (curK + 1) * slot);
                if (that->peerChannelAt(*peer, nextSlotBoundary + kTxPSFAtUs) == that->fTxChan)
                    stepSlots = 1;
            }
            uint64_t nextPsf = uint64_t(that->fRefUs + (curK + stepSlots) * slot) + kTxPSFAtUs;
            while (nextPsf <= psfNow)
                nextPsf += uint64_t(slot);
            that->fNextPsfUs = nextPsf;
            that->fPsfRetryUs = 0;
        } else {
            that->fNextPsfUs = that->fPsfRetryUs = 0;
        }
    }
    if (!miFirst)
        announce();
    if ((that->fTxPending & kTxPendingData) && elapsed >= that->fTxDataUs &&
        now >= that->fTxBackoffUntilUs && !that->fInFlushData) {
        if (awDataAllowed())
            that->flushDataPass(ic, now);
        else {
            that->fTxBackoffUntilUs = 0;
            that->fTxPending &= ~kTxPendingData;
        }
    }
    that->scheduleTxTimer();
    const auto currentMgmt = that->fTxPSF + that->fTxMI + that->fTxRefused;
    if (currentMgmt != previousMgmt && (currentMgmt & 0x1f) <= 1) {
        that->publishTxState();
        that->publishCoexGateState();
    }
}

// Sync parameters TLV as parsed by IO80211AWDLPeer::parseAwdlSyncParamsTlv
// (same layout as OWL's awdl_sync_params_tlv), times from our AW timeline.
size_t AirportItlwmAWDLInterface::
buildAWDLFrame(uint8_t *buf, size_t cap, bool mi, uint8_t chan, uint64_t nowUs,
    const uint8_t *destination, const uint8_t *payload, size_t payloadLen)
{
    const size_t tmplLen = payloadLen;
    if (tmplLen && !payload)
        return 0;
    // Channel entries are 2 bytes (op class encoding): the receiver's
    // IO80211AWDLPeerManager::isValidChanSeqTlv wants at least 2 * count + 2
    // bytes and drops the whole frame otherwise (iPhone: "bad chan seq tlv",
    // parse error reason 1, with the 1-byte encoding).
    const size_t syncLen = 3 + 33 + 6 + 32 + 2;
    const size_t seqLen = 3 + 6 + 32 + 3;
    bool hasElectionV1 = false;
    bool hasElectionV2 = false;
    bool hasDataPath = false;
    size_t electionV2Off = 0;
    size_t electionV2Len = 0;
    size_t dataPathOff = 0;
    size_t dataPathLen = 0;
    uint8_t topMaster[6] = {};
    uint32_t masterCounter = 0;
    uint32_t height = 0;
    uint32_t masterMetric = 0;
    uint32_t selfMetric = 0;
    uint32_t selfCounter = 0;
    auto get16 = [](const uint8_t *q) -> uint16_t { return (uint16_t)(q[0] | (q[1] << 8)); };
    auto get32 = [](const uint8_t *q) -> uint32_t {
        return (uint32_t)q[0] | ((uint32_t)q[1] << 8) |
               ((uint32_t)q[2] << 16) | ((uint32_t)q[3] << 24);
    };
    for (size_t off = 0; off + 3 <= tmplLen;) {
        const uint8_t t = payload[off];
        const size_t tlen = get16(payload + off + 1);
        if (off + 3 + tlen > tmplLen)
            break;
        if (t == 5)
            hasElectionV1 = true;
        else if (t == ItlAWDL::kDataPathTLV && tlen >= 2) {
            hasDataPath = true;
            dataPathOff = off;
            dataPathLen = tlen;
        } else if (t == 24 && tlen >= 28) {
            hasElectionV2 = true;
            electionV2Off = off;
            electionV2Len = tlen;
            const uint8_t *ev = payload + off + 3;
            memcpy(topMaster, ev, 6);
            masterCounter = get32(ev + 12);
            height = get32(ev + 16);
            masterMetric = get32(ev + 20);
            selfMetric = get32(ev + 24);
            if (tlen >= 40)
                selfCounter = get32(ev + 36);
        }
        off += 3 + tlen;
    }
    const size_t electionV1Len = (!hasElectionV1 && hasElectionV2) ? (3 + 21) : 0;
    size_t need = sizeof(struct ieee80211_frame) + kAWDLFixedHeaderLen + syncLen + electionV1Len + seqLen + tmplLen;
    if (need > cap)
        return 0;
    memset(buf, 0, need);

    struct ieee80211_frame *wh = (struct ieee80211_frame *)buf;
    wh->i_fc[0] = IEEE80211_FC0_VERSION_0 | IEEE80211_FC0_TYPE_MGT | IEEE80211_FC0_SUBTYPE_ACTION;
    if (destination)
        memcpy(wh->i_addr1, destination, 6);
    else
        memset(wh->i_addr1, 0xff, 6);
    memcpy(wh->i_addr2, &fMac, 6);
    auto *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    memcpy(wh->i_addr3, ic && ic->ic_awdl_bssid_valid ? ic->ic_awdl_bssid : kAWDLBssid, 6);
    uint16_t sc = (uint16_t)(fTxSeq++ << 4);
    wh->i_seq[0] = sc & 0xff;
    wh->i_seq[1] = sc >> 8;

    uint8_t *af = buf + sizeof(*wh);
    af[0] = 127;
    af[1] = 0x00; af[2] = 0x17; af[3] = 0xf2;
    af[4] = 8;
    af[5] = 0x10;           // version 1.0; IO80211 rejects 0 (actionFrameHasCorrectOUI)
    af[6] = mi ? kAWDLSubtypeMI : kAWDLSubtypePSF;
    af[7] = 0;
    uint32_t t = (uint32_t)nowUs;
    memcpy(af + 8, &t, 4);  // phy_tx
    memcpy(af + 12, &t, 4); // target_tx

    // Our timeline: the extended AW (slot) we are in and the next boundary.
    uint16_t pm = presenceMode();
    uint32_t period = fSyncParams.availability_window_period;
    if (period < 4 || period > 64)
        period = 16;
    int64_t slot = (int64_t)slotUs();
    int64_t k = floorDiv((int64_t)nowUs - fRefUs, slot);
    int64_t start = fRefUs + k * slot;
    uint16_t seq = (uint16_t)(fRefSeq + k * pm);
    uint16_t curAW = (uint16_t)(seq + ((int64_t)nowUs - start) / ((int64_t)period * 1024));
    uint16_t down = (uint16_t)((start + slot - (int64_t)nowUs + 1023) / 1024);
    unsigned count = fChanSeqValid ? fChanSeq[kChanSeqCount] : 0;
    const uint8_t listenerChan = ic ? ic->ic_awdl_listener_chan : 0;
    auto chanAt = [&](uint16_t s) -> uint8_t {
        if (!count)
            return listenerChan ? listenerChan : 6;
        return advertisedChannelAt(s, nowUs);
    };
    const ether_addr &master = isSyncMaster() ? fMac : fSyncMaster;
    uint8_t masterChan = isSyncMaster() && listenerChan ? listenerChan :
        (fMasterChannel ? (uint8_t)fMasterChannel : 6);

    uint8_t *p = af + kAWDLFixedHeaderLen;
    auto put16 = [](uint8_t *q, uint16_t v) { q[0] = v & 0xff; q[1] = v >> 8; };
    auto put32 = [](uint8_t *q, uint32_t v) {
        q[0] = (uint8_t)(v & 0xff);
        q[1] = (uint8_t)((v >> 8) & 0xff);
        q[2] = (uint8_t)((v >> 16) & 0xff);
        q[3] = (uint8_t)((v >> 24) & 0xff);
    };
    // Global operating class of the actual listener (IEEE 802.11 Annex E).
    auto channelNumber = [ic](uint8_t channel) -> uint8_t {
        if (ic && channel && IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[channel]))
            return ieee80211_chan2number(ic, &ic->ic_channels[channel]);
        return channel;
    };
    auto opClass = [ic](uint8_t c) -> uint8_t {
        if (ic && c && IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[c])) return 131;
        if (!c) return 0;
        if (c <= 13) return 81;
        if (ic && ic->ic_awdl_listener_chan == c &&
            ic->ic_awdl_listener_width == IEEE80211_CHAN_WIDTH_80 &&
            ItlAWDL::data5GHz(c) && c != 165)
            return 128;
        if (ic && ic->ic_awdl_listener_chan == c &&
            ic->ic_awdl_listener_width == IEEE80211_CHAN_WIDTH_40 && ItlAWDL::data5GHz(c) && c != 165) {
            const unsigned first = c < 149 ? 36 : 149;
            return (c < 149 ? 116 : 126) + (((c - first) / 4) & 1);
        }
        if (c <= 48) return 115;
        if (c <= 64) return 118;
        if (c <= 144) return 121;
        return ic && (ic->ic_awdl_shared_phy || ic->ic_awdl_iwx) && c > 161 ? 125 : 124;
    };
    auto fillVal = [&]() -> uint8_t {
        uint8_t fill = fChanSeqValid ? fChanSeq[9] : 255;
        if (listenerChan && fill && fill != 255) {
            fill = (listenerChan == 6 && ic && ic->ic_awdl_target_5g_chan) ?
                ic->ic_awdl_target_5g_chan : listenerChan;
        } else if (fill && fill != 255 && fChanSeqValid) {
            const auto *entries = reinterpret_cast<const apple80211_channel *>(fChanSeq + kChanSeqEntries);
            bool six = false, other = false;
            for (unsigned i = 0; i < count; i++) {
                if (entries[i].channel != fill)
                    continue;
                if (entries[i].flags & APPLE80211_C_FLAG_6GHZ)
                    six = true;
                else
                    other = true;
            }
            if (six) {
                const uint8_t index = other ? 0 : awdlChannelIndex(ic, fill, IEEE80211_CHAN_6GHZ);
                fill = index ? index : 255;
            }
        }
        return fill;
    };
    auto legacyChanSeq = [&](uint8_t *q) {
        q[0] = 15;          // count - 1
        q[1] = 1;           // legacy encoding: flags, channel
        q[2] = fChanSeqValid ? fChanSeq[8] : 0;
        q[3] = fChanSeqValid ? fChanSeq[kChanSeqStep] : (uint8_t)(pm - 1);
        const uint8_t fill = fillVal();
        if (fill == 255 || (ic && fill && IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[fill])))
            put16(q + 4, 0xffff);
        else
            put16(q + 4, (uint16_t)(ItlAWDL::legacySlotFlags(fill) | (channelNumber(fill) << 8)));
        for (unsigned i = 0; i < 16; i++) {
            uint8_t c = chanAt((uint16_t)(i * pm));
            if (ic && c && IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[c]))
                c = 0;
            q[6 + 2 * i] = ItlAWDL::legacySlotFlags(c);
            q[7 + 2 * i] = channelNumber(c);
        }
    };
    auto chanSeq = [&](uint8_t *q) {
        q[0] = 15;          // count - 1
        q[1] = 3;           // op class encoding: channel, op class
        // Header bytes as AppleBCMWLANProximityInterface::buildAWDLChanSequence
        // takes them from the system's sequence: step +7, duplicate +8,
        // fill +9 (255 = 0xffff, repeat the current channel).
        q[2] = fChanSeqValid ? fChanSeq[8] : 0;
        q[3] = fChanSeqValid ? fChanSeq[kChanSeqStep] : (uint8_t)(pm - 1);
        const uint8_t fill = fillVal();
        put16(q + 4, fill == 255 ? 0xffff : (uint16_t)(channelNumber(fill) | (opClass(fill) << 8)));
        for (unsigned i = 0; i < 16; i++) {
            uint8_t c = chanAt((uint16_t)(i * pm));
            q[6 + 2 * i] = channelNumber(c);
            q[7 + 2 * i] = opClass(c);
        }
    };
    p[0] = kAWDLSyncParamsTLV;
    put16(p + 1, (uint16_t)(syncLen - 3));
    uint8_t *v = p + 3;
    // This field describes the current extended AW, whose sequence is below.
    const uint8_t currentChannel = count ? chanAt(seq) : 0;
    v[0] = channelNumber(chan == 6 ? 6 : (currentChannel ? currentChannel : chan));
    put16(v + 1, down);                     // tx_down_counter
    // The current radio visit and the elected master's channel are distinct
    // fields in TLV 4. An AUX visit on 6 must not move a 44 master to 6.
    v[3] = masterChan;
    v[4] = 0;                               // guard time
    put16(v + 5, (uint16_t)period);         // aw_period
    put16(v + 7, (uint16_t)(fSyncParams.synchronization_frame_period ?: IEEE80211_AWDL_DEFAULT_SYNC_PERIOD_TU));
    put16(v + 9, 0x1800);                   // flags, as OWL
    put16(v + 11, (uint16_t)period);        // aw_ext_length (16, else "Zero AWExt")
    put16(v + 13, (uint16_t)period);        // aw_com_length
    int64_t rem = (int64_t)period - (((int64_t)nowUs - start) / 1024);
    put16(v + 15, (uint16_t)(rem > 0 ? rem : 0));
    v[17] = v[18] = v[19] = v[20] = (uint8_t)(pm - 1);
    memcpy(v + 21, &master, 6);
    v[27] = (uint8_t)pm;
    put16(v + 29, curAW);                   // next_aw_seq
    put16(v + 31, curAW);                   // ap_alignment
    legacyChanSeq(v + 33);
    p += syncLen;

    if (electionV1Len) {
        p[0] = 5;                           // Election Parameters v1
        put16(p + 1, 21);
        p[3 + 3] = (uint8_t)(height > 0xff ? 0xff : height);
        memcpy(p + 3 + 5, topMaster, 6);
        put32(p + 3 + 11, masterMetric);
        put32(p + 3 + 15, selfMetric);
        p += electionV1Len;
    }

    p[0] = kAWDLChanSeqTLV;
    put16(p + 1, (uint16_t)(seqLen - 3));
    chanSeq(p + 3);
    p += seqLen;

    if (tmplLen) {
        memcpy(p, payload, tmplLen);
        if (hasElectionV2 && isSyncMaster() && masterCounter == 0 &&
            electionV2Len >= 40 && selfCounter != 0)
            put32(p + electionV2Off + 3 + 12, selfCounter);
        if (hasDataPath && listenerChan) {
            uint8_t *dv = p + dataPathOff + 3;
            const size_t map = ItlAWDL::socialMapOffset(dv, dataPathLen);
            // TLV 12 lists supported data channels. A 36 listener can
            // later move to a permitted 44, but an AUX visit cannot ACK.
            const bool discovery = listenerChan == 6 && ic->ic_awdl_standalone_roc && !ic->ic_awdl_shared_phy;
            uint8_t advertised = (discovery ? 0 : ItlAWDL::socialBit(listenerChan)) |
                ItlAWDL::socialBit(ic->ic_awdl_target_5g_chan);
            if (ic->ic_awdl_iwx)
                advertised |= ic->ic_awdl_data_social_map;
            else
                advertised |= (ic->ic_awdl_aux_map & ~ItlAWDL::kSocial6) |
                    ItlAWDL::socialBit(ic->ic_awdl_listener_rx_chan);
            if (map && (advertised || ic->ic_awdl_iwx || discovery)) {
                put16(dv + map, advertised);
                const size_t ext = ItlAWDL::socialExtensionOffset(dv, dataPathLen, map);
                if (ext) {
                    if (advertised)
                        dv[ext] |= ItlAWDL::kSupportsSocialMap;
                    else
                        dv[ext] &= ~ItlAWDL::kSupportsSocialMap;
                }
            }
        }
    }
    return need;
}

int AirportItlwmAWDLInterface::
sendAWDLFrame(bool mi, uint8_t chan, const uint8_t *destination,
    const uint8_t *payload, size_t payloadLen)
{
    ieee80211com *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    if (!ic || !ic->ic_awdl_tx)
        return ENXIO;
    static uint8_t frame[2048];             // work loop only
    size_t len = buildAWDLFrame(frame, sizeof(frame), mi, chan, hostUs(),
        destination, payload, payloadLen);
    if (!len) {
        fTxLastErr = 0x100;
        fTxRefused++;
        return EMSGSIZE;
    }
    const uint32_t phyTx = static_cast<uint32_t>(hostUs());
    memcpy(frame + sizeof(struct ieee80211_frame) + 8, &phyTx, sizeof(phyTx));
    int err = ic->ic_awdl_tx(ic, chan, frame, len);
    if (err) {
        if (err != EAGAIN && err != EBUSY && err != ENOBUFS)
            fTxRefused++;
        fTxLastErr = err;
        return err;
    }
    fTxLastLen = (uint32_t)len;
    if (mi)
        fTxMI++;
    else {
        fTxPSF++;
        fLastPsfUs = hostUs();
    }
    return 0;
}

void AirportItlwmAWDLInterface::
sendPendingUnicastMI(uint64_t now)
{
    fTxUnicastMIUs = 0;
    if (now >= fTxEndUs)
        return;
    for (auto &request : fPendingUnicastMI) {
        if (request.expiresUs <= now) {
            request.expiresUs = 0;
            continue;
        }
        uint64_t retry = 0;
        if (findPeerSchedule(request.peer, now)) {
            const uint64_t next = dataTxTime(request.peer, fTxChan, now, fTxEndUs);
            if (next != now)
                retry = next;
        } else {
            const uint8_t observed = observedPeerChannel(now, request.peer);
            if ((observed ? observed : request.channel) != fTxChan)
                continue;
        }
        if (!retry) {
            const int err = sendAWDLFrame(true, fTxChan, request.peer, request.payload, request.length);
            if (err == EAGAIN || err == EBUSY || err == ENOBUFS || err == EINPROGRESS)
                retry = now + 1024;
            else
                request.expiresUs = 0;
        }
        if (retry && retry < fTxEndUs && retry < request.expiresUs &&
            (!fTxUnicastMIUs || retry < fTxUnicastMIUs))
            fTxUnicastMIUs = retry;
        now = hostUs();
        if (now >= fTxEndUs)
            break;
    }
}

uint64_t AirportItlwmAWDLInterface::
dataStartUs(const uint8_t *destination, uint64_t now, uint64_t marginUs) const
{
    const uint64_t first = fTxSlotUs + kTxDataAtUs;
    if (now >= first || marginUs != kShortDataMarginUs)
        return MAX(now, first);

    // The peer already sent us data in this dwell. Let its short reply use
    // the normal return guard instead of waiting for the first proactive TX.
    const auto *peer = findPeerSchedule(destination, now);
    if (peer && peer->lastDataRxChan == fTxChan && peer->lastDataRxUs >= fTxSlotUs &&
        peer->lastDataRxUs <= now && peerChannelAt(*peer, now) == fTxChan)
        return MAX(now, fTxSlotUs + ItlAWDL::kPeerResumeLateUs);
    return first;
}

void AirportItlwmAWDLInterface::
flushDataPass(ieee80211com *ic, uint64_t now)
{
    fInFlushData = true;
    fTxBackoffUntilUs = 0;
    uint64_t retryAt = fTxEndUs;
    if (fRangingKeys)
        sendRangingKeys(ic, now, retryAt);
    IwmAwdlAgg::beginPass(ic, fTxSlotUs);
    flushData(ic, true, now, retryAt);
    flushData(ic, false, now, retryAt);
    IwmAwdlAgg::endPass(ic);
    if ((!fDataPlane || !fDataPlane->txCount()) && !fLowLatencyDataQCount) {
        for (auto &peer : fPeers) {
            if (peer.gateHoldState.paused)
                peer.gateHoldState.step(false, now);
        }
    }
    updatePeerChannels(ic, now);
    if (retryAt < fTxEndUs) {
        fTxPending |= kTxPendingData;
        fTxDataUs = retryAt > fTxSlotUs ? retryAt - fTxSlotUs : kTxDataAtUs;
    } else {
        fTxPending &= ~kTxPendingData;
    }
    fInFlushData = false;
}

bool AirportItlwmAWDLInterface::
drainDataNow(uint64_t now)
{
    if (fInFlushData || !fAWRunning || !fTxTimer || !awDataAllowed())
        return false;
    auto *loop = fTxTimer->getWorkLoop();
    if (!loop || !loop->inGate() || now < fTxSlotUs + kTxDataAtUs || now >= fTxEndUs)
        return false;
    auto *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    if (!ic || ieee80211_awdl_management_only(ic, fTxChan))
        return false;
    if (ic->ic_awdl_tx_ready && !ic->ic_awdl_tx_ready(ic, fTxChan))
        return false;
    if ((!fDataPlane || !fDataPlane->txCount()) && !fLowLatencyDataQCount)
        return false;
    flushDataPass(ic, now);
    fTxPollUs = 0;
    scheduleTxTimer();
    return true;
}

void AirportItlwmAWDLInterface::
kickDataTx(uint64_t now, const uint8_t *destination, size_t minLen, bool lowLatency)
{
    if (!fAWRunning || !fTxTimer || now < fTxSlotUs || now >= fTxEndUs)
        return;
    const ieee80211com *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    if (ic && ieee80211_awdl_management_only(ic, fTxChan))
        return;
    const unsigned skyCount = fDataPlane ? fDataPlane->txCount() : 0;
    const unsigned qCount = lowLatency ? fLowLatencyDataQCount : skyCount;
    const uint64_t margin = destination && minLen ?
        dataFrameGateMarginUs(destination, minLen, lowLatency, qCount, now) : kDataMarginUs;
    const uint64_t earliest = dataStartUs(destination, now, margin);
    const uint64_t start = MAX(earliest, fTxBackoffUntilUs);
    if (start >= fTxEndUs)
        return;
    const uint64_t scheduled = (fTxPending & kTxPendingData) ? fTxSlotUs + fTxDataUs : fTxEndUs;
    if (scheduled <= start) {
        if (start == now)
            drainDataNow(now);
        return;
    }
    uint64_t next = scheduled;
    if (destination && minLen) {
        next = dataTxTime(destination, fTxChan, start, fTxEndUs, false, nullptr, margin);
    } else {
        if (fDataPlane) {
            // Already-due unicast to one peer shares one gate per frame class.
            // Multicast repeats and future deadlines still need their own time.
            const bool onePeer = destination && !IEEE80211_IS_MULTICAST(destination);
            bool checked[2] = {};
            for (unsigned i = 0; i < fDataPlane->txCount() && next > start; ++i) {
                size_t len;
                uint64_t queuedUs;
                const auto *frame = fDataPlane->txFrameAt(i, len, queuedUs);
                if (!frame || (destination && !IEEE80211_ADDR_EQ(destination, frame)) || queuedUs >= next)
                    continue;
                const uint64_t frameMargin = dataFrameGateMarginUs(frame, len, false, skyCount, now);
                if (onePeer && queuedUs <= start) {
                    const bool small = frameMargin == kShortDataMarginUs;
                    if (checked[small])
                        continue;
                    checked[small] = true;
                }
                const uint64_t at = dataTxTime(frame, fTxChan, MAX(start, queuedUs), fTxEndUs,
                    false, nullptr, frameMargin);
                next = MIN(next, at);
            }
        }
        if (destination && fLowLatencyDataQCount && next > start) {
            for (unsigned i = 0; i < fLowLatencyDataQCount; ++i) {
                const auto index = (fLowLatencyDataQHead + i) % kLowLatencyQueueLen;
                uint8_t dst[IEEE80211_ADDR_LEN];
                if (mbuf_copydata(fLowLatencyDataQ[index], 0, sizeof(dst), dst) ||
                    !IEEE80211_ADDR_EQ(destination, dst))
                    continue;
                const uint64_t at = dataTxTime(dst, fTxChan, start, fTxEndUs);
                next = MIN(next, at);
                break;
            }
        }
    }
    if (next >= scheduled || next >= fTxEndUs)
        return;
    if (next == now && drainDataNow(now))
        return;
    fTxPending |= kTxPendingData;
    fTxDataUs = next - fTxSlotUs;
    scheduleTxTimer();
}

static const uint64_t kDataMaxAgeUs = 10000000;

static bool awdlDataTransient(int error)
{
    return error == EAGAIN || error == EBUSY || error == ENOBUFS || error == EINPROGRESS;
}

// Keep held frames in order per destination while other destinations can use this window.
void AirportItlwmAWDLInterface::
flushData(ieee80211com *ic, bool lowLatency, uint64_t now, uint64_t &retryAt)
{
    auto transmit = lowLatency ? ic->ic_awdl_llw_tx : ic->ic_awdl_tx;
    if (!transmit || (!lowLatency && !dataPlaneActive()))
        return;
    const bool sky = !lowLatency;
    const unsigned count = lowLatency ? fLowLatencyDataQCount : fDataPlane->txCount();
    if (!count)
        return;
    auto *queue = fLowLatencyDataQ;
    auto *queuedUs = fLowLatencyDataQUs;
    const auto slot = [&](unsigned index) { return (fLowLatencyDataQHead + index) % kLowLatencyQueueLen; };
    const auto lengthAt = [&](unsigned index) -> size_t {
        if (sky) {
            size_t length = 0;
            uint64_t queued = 0;
            return fDataPlane->txFrameAt(index, length, queued) ? length : 0;
        }
        mbuf_t item = queue[slot(index)];
        return item ? mbuf_pkthdr_len(item) : 0;
    };
    const auto copyAt = [&](unsigned index, size_t offset, size_t length, void *dst) -> int {
        if (sky) {
            size_t total = 0;
            uint64_t queued = 0;
            const uint8_t *item = fDataPlane->txFrameAt(index, total, queued);
            if (!item || offset + length > total)
                return EINVAL;
            memcpy(dst, item + offset, length);
            return 0;
        }
        return length && mbuf_copydata(queue[slot(index)], offset, length, dst) ? EINVAL : 0;
    };
    const auto queuedAt = [&](unsigned index) -> uint64_t {
        if (sky) {
            size_t length = 0;
            uint64_t queued = 0;
            fDataPlane->txFrameAt(index, length, queued);
            return queued;
        }
        return queuedUs[slot(index)];
    };
    const auto keepAt = [&](unsigned index, unsigned to) {
        if (sky) {
            fDataPlane->txKeep(index, to);
            return;
        }
        queue[slot(to)] = queue[slot(index)];
        queuedUs[slot(to)] = queuedUs[slot(index)];
    };
    ifnet_t ifp = nullptr;
    if (lowLatency) {
#ifdef AIRPORT_WCL
        auto *llw = fController->fLLWBsdIf;
        ifp = llw ? llw->getIfnet() : nullptr;
#endif
    }
    static uint8_t frame[2048]; // work loop only
    const size_t hdr = sizeof(struct ieee80211_frame);
    const size_t header = hdr + 8 + (lowLatency ? 0 : 8);
    const auto buildFrame = [&](unsigned i, const uint8_t (&eh)[14], size_t length,
                                size_t overhead, bool qos) {
        memset(frame, 0, overhead);
        auto *wh = reinterpret_cast<struct ieee80211_frame *>(frame);
        wh->i_fc[0] = IEEE80211_FC0_VERSION_0 | IEEE80211_FC0_TYPE_DATA |
            (qos ? IEEE80211_FC0_SUBTYPE_QOS : IEEE80211_FC0_SUBTYPE_DATA);
        IEEE80211_ADDR_COPY(wh->i_addr1, eh);
        IEEE80211_ADDR_COPY(wh->i_addr2, &fMac);
        IEEE80211_ADDR_COPY(wh->i_addr3, ic->ic_awdl_bssid_valid ? ic->ic_awdl_bssid : kAWDLBssid);
        const uint16_t sequence = (uint16_t)(((qos && lowLatency) ? fLowLatencySeq : fTxSeq) << 4);
        wh->i_seq[0] = sequence & 0xff;
        wh->i_seq[1] = sequence >> 8;
        if (qos)
            frame[hdr] = lowLatency ? 6 : 0;
        uint8_t *snap = frame + hdr + (qos ? 2 : 0);
        snap[0] = 0xaa; snap[1] = 0xaa; snap[2] = 0x03;
        if (lowLatency) {
            snap[6] = eh[12]; snap[7] = eh[13];
        } else {
            snap[4] = 0x17; snap[5] = 0xf2; snap[6] = 0x08;
            uint8_t *awdl = snap + 8;
            awdl[0] = 0x03; awdl[1] = 0x04;
            awdl[2] = fDataSeq & 0xff; awdl[3] = fDataSeq >> 8;
            awdl[6] = eh[12]; awdl[7] = eh[13];
        }
        return copyAt(i, sizeof(eh), length - sizeof(eh), frame + overhead);
    };
    const auto tryAggregate = [&](unsigned startIndex, unsigned totalCount, const uint8_t (&eh)[14],
                                  size_t frameLength, unsigned &packedOut) -> int {
        packedOut = 1;
        const auto *snap = frame + hdr + 2;
        const size_t limit = ic->ic_awdl_tx_amsdu_limit(ic, eh, lowLatency ? 6 : 0);
        static uint8_t aggregate[IEEE80211_AWDL_MPDU_BULK]; // work loop only
        const size_t maxLen = MIN(limit, sizeof(aggregate));
        const size_t outer = hdr + 2;
        const size_t firstBody = frameLength - outer;
        const size_t firstRaw = sizeof(eh) + firstBody;
        const size_t firstPadded = (firstRaw + 3) & ~size_t(3);
        const uint64_t deadline = ic->ic_awdl_tx_window_end_us ?
            MIN(ic->ic_awdl_tx_window_end_us, fTxEndUs) : fTxEndUs;
        const uint64_t packUs = hostUs();
        if (maxLen <= outer + firstPadded + sizeof(eh) + 16 || packUs >= deadline ||
            deadline - packUs < 2048)
            return ENOTSUP;

        // Probe the second frame before touching the aggregate buffer.
        // Keep small (< 600 B) QUIC/TCP ACKs out of A-MSDU aggregation so they
        // are never dragged in behind a bulk frame and delayed on retransmission.
        const size_t secondLength = lengthAt(startIndex);
        const size_t secondBody = secondLength >= sizeof(eh) ? secondLength - sizeof(eh) + 16 : 0;
        uint8_t nextEh[sizeof(eh)];
        if (secondLength < kAWDLBulkFrameMin || !secondBody || outer + firstPadded + sizeof(eh) + secondBody > maxLen ||
            now - queuedAt(startIndex) > kDataMaxAgeUs ||
            copyAt(startIndex, 0, sizeof(nextEh), nextEh) || !IEEE80211_ADDR_EQ(eh, nextEh))
            return ENOTSUP;

        memcpy(aggregate, frame, outer);
        aggregate[hdr] |= IEEE80211_QOS_AMSDU;
        uint8_t *dst = aggregate + outer;
        memcpy(dst, eh, sizeof(eh) - 2);
        dst[12] = firstBody >> 8;
        dst[13] = firstBody & 0xff;
        memcpy(dst + sizeof(eh), snap, firstBody);
        memset(dst + firstRaw, 0, firstPadded - firstRaw);
        size_t pos = outer + firstPadded;
        unsigned subCount = 1;

        const unsigned maxFrames = ic->ic_awdl_iwx && maxLen > IEEE80211_AWDL_MPDU_BASE ? 4 : 2;
        for (unsigned idx = startIndex; idx < totalCount && subCount < maxFrames; ++idx) {
            const size_t subLen = lengthAt(idx);
            const size_t subBody = subLen >= sizeof(eh) ? subLen - sizeof(eh) + 16 : 0;
            if (subLen < kAWDLBulkFrameMin || !subBody || now - queuedAt(idx) > kDataMaxAgeUs)
                break;
            const size_t subRaw = sizeof(eh) + subBody;
            const size_t payloadPos = pos - outer;
            const size_t prevPad = (subCount > 1) ? (((payloadPos + 3) & ~size_t(3)) - payloadPos) : 0;
            if (pos + prevPad + subRaw > maxLen)
                break;
            if (idx != startIndex &&
                (copyAt(idx, 0, sizeof(nextEh), nextEh) || !IEEE80211_ADDR_EQ(eh, nextEh)))
                break;
            uint8_t *sub = aggregate + pos + prevPad;
            memcpy(sub, nextEh, sizeof(eh) - 2);
            sub[12] = subBody >> 8;
            sub[13] = subBody & 0xff;
            memcpy(sub + sizeof(eh), snap, 16);
            const uint16_t nextSeq = fDataSeq + subCount;
            sub[sizeof(eh) + 10] = nextSeq & 0xff;
            sub[sizeof(eh) + 11] = nextSeq >> 8;
            sub[sizeof(eh) + 14] = nextEh[12];
            sub[sizeof(eh) + 15] = nextEh[13];
            if (copyAt(idx, sizeof(eh), subLen - sizeof(eh), sub + sizeof(eh) + 16))
                break;
            if (prevPad)
                memset(aggregate + pos, 0, prevPad);
            pos += prevPad + subRaw;
            ++subCount;
        }
        if (subCount < 2 || hostUs() >= deadline)
            return ENOTSUP;
        packedOut = subCount;
        return transmit(ic, fTxChan, aggregate, pos);
    };
    unsigned kept = 0;
    bool backpressure = false;
    struct WaitingPeer {
        uint8_t address[IEEE80211_ADDR_LEN];
        uint64_t scheduleRetryAt[2];
        uint64_t hardwareRetryAt;
    };
    WaitingPeer waiting[nitems(fPeers)] = {};
    unsigned waitingCount = 0;

    for (unsigned i = 0; i < count; i++) {
        mbuf_t m = sky ? nullptr : queue[slot(i)];
        uint8_t eh[14];
        const size_t length = lengthAt(i);
        uint64_t frameRetryAt = now + 1024;
        bool qos = false;
        bool group = false;
        unsigned sent = 1;
        const uint64_t queuedUs = queuedAt(i);
        const auto sendFrame = [&]() -> int {
            if (now < queuedUs) {
                frameRetryAt = queuedUs;
                return EAGAIN;
            }
            if (length < sizeof(eh) || copyAt(i, 0, sizeof(eh), eh))
                return EINVAL;
            group = IEEE80211_IS_MULTICAST(eh);
            if (now - queuedUs > kDataMaxAgeUs)
                return ETIMEDOUT;
            if (backpressure)
                return EAGAIN;

            // Normal AWDL unicast uses TID 0 so a peer ADDBA can select the
            // backend's existing aggregation queue; LLW keeps its TID 6.
            qos = !group && (lowLatency ? ic->ic_awdl_llw_qos : ic->ic_awdl_tx_qos);
            const size_t overhead = header + (qos ? 2 : 0);
            const uint64_t marginUs = dataFrameGateMarginUs(eh, length, lowLatency, count, now);
            const bool shortMargin = marginUs == kShortDataMarginUs;
            const bool shortFrame = !group && !lowLatency && length < kAWDLBulkFrameMin;
            WaitingPeer *peerWait = nullptr;
            for (unsigned j = 0; !group && j < waitingCount; j++) {
                if (IEEE80211_ADDR_EQ(waiting[j].address, eh)) {
                    peerWait = &waiting[j];
                    break;
                }
            }
            const uint64_t peerRetryAt = peerWait ?
                MAX(peerWait->hardwareRetryAt, peerWait->scheduleRetryAt[shortMargin]) : 0;
            const auto rememberPeer = [&]() {
                if (!peerWait && !group && waitingCount < nitems(waiting)) {
                    peerWait = &waiting[waitingCount++];
                    IEEE80211_ADDR_COPY(peerWait->address, eh);
                }
                return peerWait;
            };
            if (!group && !peerRetryAt &&
                (!fTxPeerUs || now - fTxPeerUs > kPeerReplaceUs || IEEE80211_ADDR_EQ(&fTxPeer, eh))) {
                IEEE80211_ADDR_COPY(&fTxPeer, eh);
                fTxPeerUs = now;
            }
            const auto txUs = hostUs();
            if (overhead + length - sizeof(eh) > sizeof(frame))
                return EMSGSIZE;
            if (txUs >= fTxEndUs) {
                frameRetryAt = fTxEndUs;
                backpressure = true;
                return EAGAIN;
            }
            if (txUs < fTxSlotUs + kTxDataAtUs) {
                frameRetryAt = dataStartUs(eh, txUs, marginUs);
                if (frameRetryAt > txUs)
                    return EAGAIN;
            }
            if ((peerWait && peerWait->hardwareRetryAt) || txUs < peerRetryAt) {
                frameRetryAt = peerRetryAt;
                return EINPROGRESS;
            }
            ItlAWDL::SendGateReason gateReason = ItlAWDL::SendGateReason::Open;
            // ForbiddenItlwm awdlMiDue: publish the service before its mDNS
            // traffic, including when the management queue was busy.
            constexpr uint64_t miHoldUs = 300000;
            if (group && !lowLatency && awdlBonjourGroup(eh) &&
                fMIChangedUs && fMITmplLen && fTxMIBitmap &&
                txUs < fMIChangedUs + miHoldUs) {
                const uint64_t next = nextMiTxUs(txUs);
                frameRetryAt = MIN(fMIChangedUs + miHoldUs, MAX(next, txUs + 1024));
                return EAGAIN;
            }
            frameRetryAt = dataTxTime(eh, fTxChan, txUs, fTxEndUs, false, &gateReason, marginUs);
            // Peer hold limits must still leave room for the frame in our own dwell.
            if (!group && fTxEndUs - txUs >= marginUs) {
                for (auto &peer : fPeers) {
                    if (!peerScheduleFresh(peer, txUs) || !IEEE80211_ADDR_EQ(&peer.mac, eh))
                        continue;
                    if (!ItlAWDL::canGatePeer(ic->ic_awdl_iwx, peer.calib, peer.seenUs, txUs)) {
                        peer.gateHoldState.step(false, txUs);
                        break;
                    }
                    const uint64_t gateLimitUs = ItlAWDL::sendGateHoldLimitUs(
                        toScheduleView(peer), fTxChan, ic->ic_awdl_announce_home_chan, txUs);
                    if (frameRetryAt == txUs) {
                        peer.gateHoldState.step(false, txUs, gateLimitUs);
                    } else {
                        const int stepResult = peer.gateHoldState.step(true, txUs, gateLimitUs);
                        // On a trusted recurring visit keep the real next-open
                        // time. A pause timeout is not evidence of peer presence.
                        const bool scheduled = ic->ic_awdl_iwx &&
                            ItlAWDL::countChannelEntries(toScheduleView(peer), fTxChan);
                        if (!peer.gateHoldState.paused && !scheduled) {
                            if (stepResult < 0)
                                ++fCoexGateForcedResumes;
                            frameRetryAt = txUs;
                            gateReason = ItlAWDL::SendGateReason::Open;
                        } else {
                            const uint64_t ceilingAt = peer.gateHoldState.nextEventUs(txUs);
                            if (ceilingAt < frameRetryAt)
                                frameRetryAt = ceilingAt;
                        }
                    }
                    break;
                }
            }
            if (frameRetryAt != txUs) {
                ++fDataTxNotCommon;
                if (!group) {
                    ++fCoexGateHolds;
                    if (gateReason == ItlAWDL::SendGateReason::Doze)
                        ++fCoexGateDoze;
                    else
                        ++fCoexGateAway;
                    if (auto *entry = rememberPeer())
                        entry->scheduleRetryAt[shortMargin] = frameRetryAt;
                }
                return EAGAIN;
            }

            const size_t frameLength = overhead + length - sizeof(eh);
            int result = buildFrame(i, eh, length, overhead, qos);
            uint64_t runEnd = txUs;
            for (auto &peer : fPeers) {
                if (!peerScheduleFresh(peer, txUs) || !IEEE80211_ADDR_EQ(&peer.mac, eh) ||
                    !ItlAWDL::canGatePeer(ic->ic_awdl_iwx, peer.calib, peer.seenUs, txUs))
                    continue;
                const auto view = toScheduleView(peer);
                runEnd = ItlAWDL::peerRunEnd(view, fTxChan, txUs, fTxEndUs);
                break;
            }
            const uint64_t amsduLookaheadUs = MAX(kDataMarginUs,
                awdlBulkTailDrainUs(ic, fTxChan, !group && !shortFrame && length >= kAWDLBulkFrameMin, false));
            const bool peerHere = runEnd >= txUs + amsduLookaheadUs;
            if (peerHere && !shortFrame && length >= kAWDLBulkFrameMin && sky && ic->ic_awdl_iwx)
                ic->ic_awdl_tx_window_end_us = runEnd > ItlAWDL::kPeerPauseEarlyUs ?
                    runEnd - ItlAWDL::kPeerPauseEarlyUs : runEnd;
            // Aggregate only while the peer is on our slot and the frame is not
            // a short control/ACK-sized packet; long A-MSDUs must not straddle
            // the end of the window.
            if (!result && qos && sky && peerHere && !shortFrame && length >= kAWDLBulkFrameMin &&
                i + 1 < count && ic->ic_awdl_tx_amsdu_limit) {
                unsigned aggregated = 1;
                const int aggregateError = tryAggregate(i + 1, count, eh, frameLength, aggregated);
                if (!aggregateError && aggregated > 1) {
                    i += aggregated - 1;
                    sent = aggregated;
                    ++fDataTxAmsdu;
                } else if (awdlDataTransient(aggregateError)) {
                    result = aggregateError;
                }
            }
            if (!result && sent == 1)
                result = transmit(ic, fTxChan, frame, frameLength);
            if (!result && !group && length >= kAWDLBulkFrameMin) {
                fLastBulkTxUs = txUs;
                for (auto &peer : fPeers) {
                    if ((peer.seenUs || peer.observedUs) && IEEE80211_ADDR_EQ(&peer.mac, eh)) {
                        peer.lastBulkTxUs = txUs;
                        break;
                    }
                }
            }
            ic->ic_awdl_tx_window_end_us = 0;
            const bool waitForDataWindow = result == EINPROGRESS && ieee80211_awdl_management_only(ic, fTxChan);
            frameRetryAt = waitForDataWindow ? fTxEndUs : txUs + 1024;
            // A paused or not-yet-created station only blocks its own destination.
            // A full ring still stops the pass until reclaim wakes the timer.
            backpressure = result == EAGAIN || result == EBUSY || result == ENOBUFS;
            if (result == EINPROGRESS && !waitForDataWindow) {
                if (auto *entry = rememberPeer())
                    entry->hardwareRetryAt = frameRetryAt;
                else
                    backpressure = true;
            }
            if (awdlDataTransient(result))
                ++fDataTxDeferred;
            if (backpressure)
                fTxBackoffUntilUs = MAX(fTxBackoffUntilUs, frameRetryAt);
            return result;
        };
        const int err = sendFrame();
        if (awdlDataTransient(err)) {
            // Channel mismatches wait for a window boundary. Queue pressure can clear sooner.
            retryAt = MIN(retryAt, frameRetryAt);
            if (sky && backpressure) {
                fDataPlane->txFinishPass(i, kept);
                return;
            }
            const unsigned target = kept++;
            keepAt(i, target);
            if (!sky && target != i)
                queue[slot(i)] = nullptr;
            continue;
        }
        // txFinishPass releases a cancelled neighbour probe. It was
        // neither transmitted nor a hardware failure.
        if (sky && !group && ic->ic_awdl_iwx && err == ECANCELED)
            continue;
        if (err) {
            if (sky && group && err == ETIMEDOUT)
                fGroupExpired++;
            if (!lowLatency)
                fDataTxErr++;
            else if (ifp)
                ifnet_stat_increment_out(ifp, 0, 0, 1);
        } else {
            if (qos && lowLatency)
                fLowLatencySeq++;
            else
                fTxSeq++;
            if (!lowLatency) {
                fDataSeq += sent;
                fDataTx += sent;
                if (!group) {
                    const uint64_t txNowUs = hostUs();
                    // i points to the last accepted subframe. Account for each
                    // original packet with its own length before txFinishPass.
                    if (fTrackBulkRx) {
                        for (unsigned j = i + 1 - sent; j <= i; ++j) {
                            size_t txLength = 0;
                            uint64_t queued;
                            const auto *packet = fDataPlane->txFrameAt(j, txLength, queued);
                            if (packet)
                                notePeerData(eh, txNowUs, txLength, false, 0, 0, packet);
                        }
                    } else {
                        notePeerData(eh, txNowUs, length, false, 0, 0, nullptr);
                    }
                    if (fNativePeerCache)
                        notePeerCacheData(eh, txNowUs);
                }
            }
            if (ifp)
                ifnet_stat_increment_out(ifp, sent, 0, 0);
            if (sky && group) {
                const unsigned repeats = fDataPlane->txRepeatCount(i);
                if (repeats)
                    fGroupRepeated++;
                else
                    fGroupInitial++;
                if (repeats < 3) {
                    const unsigned target = kept++;
                    keepAt(i, target);
                    const uint64_t due = now + 64 * IEEE80211_DUR_TU;
                    retryAt = MIN(retryAt, due);
                    fGroupRepeatQueued++;
                    fGroupRepeatLastDueUs = due;
                    fDataPlane->txRepeatAfter(target, due);
                    continue;
                }
            }
        }
        if (!sky) {
            queue[slot(i)] = nullptr;
            mbuf_freem(m);
        }
    }
    if (sky)
        fDataPlane->txFinishPass(count, kept);
    else
        fLowLatencyDataQCount = kept;
}

bool AirportItlwmAWDLInterface::
enqueueLowLatencyData(mbuf_t m)
{
    if (!m)
        return false;
    if (fLowLatencyDataQCount >= kLowLatencyQueueLen) {
#ifdef AIRPORT_WCL
        auto *llw = fController ? fController->fLLWBsdIf : nullptr;
        ifnet_t llwIfp = llw ? llw->getIfnet() : nullptr;
        if (llwIfp)
            ifnet_stat_increment_out(llwIfp, 0, 0, 1);
#endif
        return false;
    }
    const auto index = (fLowLatencyDataQHead + fLowLatencyDataQCount) % kLowLatencyQueueLen;
    const auto now = hostUs();
    fLowLatencyDataQ[index] = m;
    fLowLatencyDataQUs[index] = now;
    fLowLatencyDataQCount++;
    uint8_t destination[IEEE80211_ADDR_LEN];
    if (!mbuf_copydata(m, 0, sizeof(destination), destination))
        kickDataTx(now, destination, mbuf_pkthdr_len(m), true);
    return true;
}

void AirportItlwmAWDLInterface::
clearLowLatencyData()
{
    while (fLowLatencyDataQCount) {
        mbuf_freem(fLowLatencyDataQ[fLowLatencyDataQHead]);
        fLowLatencyDataQ[fLowLatencyDataQHead] = nullptr;
        fLowLatencyDataQHead = (fLowLatencyDataQHead + 1) % kLowLatencyQueueLen;
        fLowLatencyDataQCount--;
    }
}

bool AirportItlwmAWDLInterface::
beginDataPlane(const ether_addr &mac)
{
    if (!fDataPlane) {
        fDataPlane = new AirportItlwmAWDLPlane();
        if (!fDataPlane)
            return false;
    }
    IOWorkLoop *loop = fController ? fController->getWorkLoop() : nullptr;
    const bool started = fDataPlane->start(this, this, loop, mac.octet,
        [](OSObject *owner, uint64_t nowUs, const uint8_t *dst, size_t minLen) {
            auto *self = OSDynamicCast(AirportItlwmAWDLInterface, owner);
            if (self)
                self->kickDataTx(nowUs, dst, minLen);
        });
    char state[96];
    if (started)
        snprintf(state, sizeof(state), "skywalk");
    else
        snprintf(state, sizeof(state), "failed: %s",
                 fDataPlane->reason()[0] ? fDataPlane->reason() : "unavailable");
    setProperty("AWDLDataPlane", state);
    setProperty("AWDLDataPlanePoolType", fDataPlane->poolType(), 32);
    if (!started)
        AWDL_LOG("skywalk data plane unavailable: %s", fDataPlane->reason());
    return started;
}

void AirportItlwmAWDLInterface::
endDataPlane()
{
    if (!fDataPlane)
        return;
    fDataPlane->stop();
    delete fDataPlane;
    fDataPlane = nullptr;
}

bool AirportItlwmAWDLInterface::
dataPlaneActive() const
{
    return fDataPlane && fDataPlane->active();
}

void AirportItlwmAWDLInterface::
publishDataState()
{
    setProperty("AWDLDataRx", fDataRx, 64);
    setProperty("AWDLDataRxUnicast", fDataRxUnicast, 64);
    setProperty("AWDLDataRxDuplicate", fDataRxDuplicate, 64);
    setProperty("AWDLDataRxBad", fDataRxBad, 64);
    setProperty("AWDLDataRxAmsdu", fDataRxAmsdu, 64);
    setProperty("AWDLDataRxNoBuf", fDataRxNoBuf, 64);
    setProperty("AWDLDataRxSkywalkRejected", fDataPlane ? fDataPlane->rxBad() : 0, 64);
    setProperty("AWDLNdSeeded", fNdSeeded, 32);
    setProperty("AWDLNdSeedSkipped", fNdSeedSkipped, 32);
    setProperty("AWDLNdSeedFailed", fNdSeedFailed, 32);
    for (unsigned int i = 0; i < kRxIpRecords; i++) {
        const RxIpRecord *r = &fRxIp[i];
        uint32_t sequence = __atomic_load_n(&r->sequence, __ATOMIC_ACQUIRE);
        if (!sequence)
            continue;
        char key[24], value[256];
        char dns[64] = {};
        if (r->dnsQr) {
            const uint8_t *dst = r->ip6Dst;
            snprintf(dns, sizeof(dns), " ip6dst=%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x qr=%s",
                dst[0], dst[1], dst[2], dst[3], dst[4], dst[5], dst[6], dst[7],
                dst[8], dst[9], dst[10], dst[11], dst[12], dst[13], dst[14], dst[15],
                r->dnsQr == 2 ? "response" : "query");
        }
        snprintf(key, sizeof(key), "AWDLRxIp%02u", i);
        snprintf(value, sizeof(value),
                 "seq=%u uptime_us=%llu dst=%02x:%02x:%02x:%02x:%02x:%02x src=%02x:%02x:%02x:%02x:%02x:%02x eth=%04x len=%u nh=%u icmp=%u tcpflags=0x%02x sport=%u dport=%u%s",
                 sequence, (unsigned long long)r->us, r->dst[0], r->dst[1], r->dst[2], r->dst[3], r->dst[4], r->dst[5],
                 r->src[0], r->src[1], r->src[2], r->src[3], r->src[4], r->src[5], r->ethType, r->len, r->nextHeader,
                 r->type, r->flags, r->srcPort, r->dstPort, dns);
        setProperty(key, value);
    }
    setProperty("AWDLRxIpFrames", __atomic_load_n(&fRxIpCount, __ATOMIC_ACQUIRE), 32);
    setProperty("AWDLRxGroupData", fRxGroupData, 32);
    setProperty("AWDLRxGroupUdp5353", fRxGroupUdp5353, 32);
    setProperty("AWDLDataRxLastLen", fDataRxLastLen, 32);
    setProperty("AWDLDataRxLastType", fDataRxLastType, 32);
    setProperty("AWDLDataTx", fDataTx, 64);
    setProperty("AWDLDataTxUnicast", fDataTxUnicast, 64);
    setProperty("AWDLDataTxQueued", fDataPlane ? fDataPlane->txQueued() : 0, 64);
    setProperty("AWDLDataTxDropFull", fDataPlane ? fDataPlane->txDropFull() : 0, 64);
    setProperty("AWDLDataTxDeferred", fDataTxDeferred, 64);
    setProperty("AWDLDataTxErr", fDataTxErr, 64);
    setProperty("AWDLDataTxPending", dataPlaneActive() ? fDataPlane->txCount() : 0, 32);
    setProperty("AWDLDataTxAmsdu", fDataTxAmsdu, 64);
    setProperty("AWDLDataTxNotCommon", fDataTxNotCommon, 64);
    setProperty("AWDLDataTxHeard", fDataTxHeard, 64);
    setProperty("AWDLGroupInitial", fGroupInitial, 64);
    setProperty("AWDLGroupRepeated", fGroupRepeated, 64);
    setProperty("AWDLGroupRepeatQueued", fGroupRepeatQueued, 64);
    setProperty("AWDLGroupExpired", fGroupExpired, 64);
    setProperty("AWDLGroupRepeatLastDueUs", fGroupRepeatLastDueUs, 64);
    setProperty("AWDLListenOwn", fListenOwn, 64);
    setProperty("AWDLListenPeerSlots", fListenPeerSlots, 64);
}

void AirportItlwmAWDLInterface::
publishQueues(ieee80211com *ic)
{
    char dump[1024] = {};
    if (ic->ic_awdl_dump)
        ic->ic_awdl_dump(ic, dump, sizeof(dump));
    setProperty("AWDLQueues", dump);
}

void AirportItlwmAWDLInterface::
publishTxState()
{
    setProperty("AWDLTxPSF", fTxPSF, 64);
    setProperty("AWDLTxMI", fTxMI, 64);
    setProperty("AWDLTxMIFirst", fTxMIFirst, 64);
    setProperty("AWDLTxRefused", fTxRefused, 64);
    setProperty("AWDLTxSkipMode", fTxSkipMode, 64);
    setProperty("AWDLTxLastErr", fTxLastErr, 32);
    setProperty("AWDLTxLastLen", fTxLastLen, 32);
    ieee80211com *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    if (!ic)
        return;
    setProperty("AWDLTxFwSent", ic->ic_awdl_tx_sent, 32);
    setProperty("AWDLTxFwBusy", ic->ic_awdl_tx_busy, 32);
    setProperty("AWDLTxFwErr", ic->ic_awdl_tx_err, 32);
    setProperty("AWDLTxFwOk", ic->ic_awdl_tx_ok, 32);
    setProperty("AWDLTxFwFail", ic->ic_awdl_tx_fail, 32);
    setProperty("AWDLTxUcData", ic->ic_awdl_tx_uc_data, 32);
    setProperty("AWDLTxFwLastStatus", ic->ic_awdl_tx_last_status, 32);
    setProperty("AWDLRxUcAction", ic->ic_awdl_rx_uc_action, 32);
    setProperty("AWDLRxUcData", ic->ic_awdl_rx_uc_data, 32);
    setProperty("AWDLRxUcOther", ic->ic_awdl_rx_uc_other, 32);
    setProperty("AWDLRxUcLastChannel", ic->ic_awdl_rx_uc_last_chan, 32);
    setProperty("AWDLRxUcChan6", ic->ic_awdl_rx_uc_by_chan[0], 32);
    setProperty("AWDLRxUcChan44", ic->ic_awdl_rx_uc_by_chan[1], 32);
    setProperty("AWDLRxUcChan149", ic->ic_awdl_rx_uc_by_chan[2], 32);
    setProperty("AWDLRxUcChanOther", ic->ic_awdl_rx_uc_by_chan[3], 32);
    setProperty("AWDLBaAccept", ic->ic_awdl_ba_accept ? true : false);
    // Recent frames submitted to the firmware, including the AW sequence and channel.
    for (unsigned int i = 0; i < IEEE80211_AWDL_TX_RECORDS; i++) {
        const struct ieee80211_awdl_tx_record *record = &ic->ic_awdl_tx_records[i];
        uint32_t sequence = __atomic_load_n(&record->sequence, __ATOMIC_ACQUIRE);
        if (!sequence)
            continue;
        char key[32], value[8 + 2 * IEEE80211_AWDL_TX_RECORD_BYTES + 192];
        char hex[2 * IEEE80211_AWDL_TX_RECORD_BYTES + 1];
        for (unsigned int b = 0; b < record->saved; b++)
            snprintf(hex + 2 * b, 3, "%02x", record->frame[b]);
        hex[2 * record->saved] = 0;
        uint64_t nanos;
        absolutetime_to_nanoseconds(record->rx_uptime, &nanos);
        snprintf(key, sizeof(key), "AWDLTxFrame%02u", i);
        snprintf(value, sizeof(value),
                 "seq=%u token=%u uptime_us=%llu chan=%u qid=%u sta=%u tid=%u phy=%u rate=0x%x len=%u frame=%s",
                 sequence, record->token, nanos / 1000, record->chan, record->qid,
                 record->sta_id, record->tid, record->phy_id, record->rate, record->len, hex);
        setProperty(key, value);
    }
    setProperty("AWDLTxFrames", __atomic_load_n(&ic->ic_awdl_tx_record_count, __ATOMIC_ACQUIRE), 32);
    setProperty("AWDLTxSubmissions", __atomic_load_n(&ic->ic_awdl_tx_submit_count, __ATOMIC_ACQUIRE), 32);
    setProperty("AWDLTxCompletions", __atomic_load_n(&ic->ic_awdl_tx_completion_count, __ATOMIC_ACQUIRE), 32);
    setProperty("AWDLTxCompletionFails",
        __atomic_load_n(&ic->ic_awdl_tx_completion_fail_count, __ATOMIC_ACQUIRE), 32);
    setProperty("AWDLTxCompletionFailLast",
        __atomic_load_n(&ic->ic_awdl_tx_completion_fail_last, __ATOMIC_RELAXED), 32);
    setProperty("AWDLTxCompletionMismatches",
        __atomic_load_n(&ic->ic_awdl_tx_completion_mismatch_count, __ATOMIC_ACQUIRE), 32);
    setProperty("AWDLTxCompletionUnattributed",
        __atomic_load_n(&ic->ic_awdl_tx_completion_unattributed_count, __ATOMIC_ACQUIRE), 32);
    for (unsigned int i = 0; i < IEEE80211_AWDL_TX_COMPLETIONS; i++) {
        const struct ieee80211_awdl_tx_completion *record = &ic->ic_awdl_tx_completions[i];
        uint32_t sequence = __atomic_load_n(&record->sequence, __ATOMIC_ACQUIRE);
        if (!sequence)
            continue;
        char key[32], value[512];
        snprintf(key, sizeof(key), "AWDLTxCompletion%02u", i);
        snprintf(value, sizeof(value),
            "seq=%u token=%u gen=%d/%d qid=%u slot=%d freed=%u hdr=%u status=0x%x acked=%u "
            "sta=%u/%u tid=%u/%u seqctl=%u bytes=%u frame_count=%u retry=%u rts=%u rate=0x%x/0x%x "
            "tlc=0x%x phy=%u chan=%u fc=%02x/%02x dst=%02x:%02x:%02x:%02x:%02x:%02x "
            "src=%02x:%02x:%02x:%02x:%02x:%02x queued_us=%llu done_us=%llu",
            sequence, record->token, record->generation, record->completion_generation, record->qid,
            record->status_slot == 0xffff ? -1 : int(record->status_slot),
            record->freed, unsigned(record->status_slot == 0xffff ? 0xff : record->status_slot),
            record->status, record->acked, record->expected_sta, record->reported_sta,
            record->expected_tid, record->reported_tid, record->seq, record->byte_count,
            record->frame_count, record->failure_frame, record->failure_rts,
            record->cmd_rate, record->initial_rate, record->tlc_info, record->phy_id,
            record->channel, record->frame_type, record->frame_control1,
            record->addr1[0], record->addr1[1], record->addr1[2], record->addr1[3],
            record->addr1[4], record->addr1[5], record->addr2[0], record->addr2[1],
            record->addr2[2], record->addr2[3], record->addr2[4], record->addr2[5],
            (unsigned long long)record->queued_us, (unsigned long long)record->done_us);
        setProperty(key, value);
    }
    for (unsigned int i = 0; i < IEEE80211_AWDL_LISTEN_RECORDS; i++) {
        const struct ieee80211_awdl_listen_record *record = &ic->ic_awdl_listen_records[i];
        uint32_t sequence = __atomic_load_n(&record->sequence, __ATOMIC_ACQUIRE);
        if (!sequence)
            continue;
        char key[32], value[160];
        uint64_t nanos;
        absolutetime_to_nanoseconds(record->rx_uptime, &nanos);
        snprintf(key, sizeof(key), "AWDLListenEvent%02u", i);
        snprintf(value, sizeof(value),
                 "seq=%u uptime_us=%llu event=%u chan=%u home=%u width=%u err=%d stage=%u",
                 sequence, nanos / 1000, record->event, record->chan, record->home_chan, record->width,
                 record->err, record->stage);
        setProperty(key, value);
    }
    setProperty("AWDLListenEvents", __atomic_load_n(&ic->ic_awdl_listen_record_count, __ATOMIC_ACQUIRE), 32);
    // The last unicast frames with the reason each did or did not go, and the peer station's bring-up.
    for (unsigned int i = 0; i < IEEE80211_AWDL_UC_RECORDS; i++) {
        const struct ieee80211_awdl_uc_record *record = &ic->ic_awdl_uc_records[i];
        uint32_t sequence = __atomic_load_n(&record->sequence, __ATOMIC_ACQUIRE);
        if (!sequence)
            continue;
        char key[32], value[8 + 2 * IEEE80211_AWDL_UC_RECORD_BYTES + 96];
        char hex[2 * IEEE80211_AWDL_UC_RECORD_BYTES + 1];
        for (unsigned int b = 0; b < record->saved; b++)
            snprintf(hex + 2 * b, 3, "%02x", record->frame[b]);
        hex[2 * record->saved] = 0;
        uint64_t nanos;
        absolutetime_to_nanoseconds(record->rx_uptime, &nanos);
        snprintf(key, sizeof(key), "AWDLUcFrame%02u", i);
        snprintf(value, sizeof(value), "seq=%u uptime_us=%llu result=%u chan=%u qid=%u len=%u frame=%s",
                 sequence, nanos / 1000, record->result, record->chan, record->qid, record->len, hex);
        setProperty(key, value);
    }
    setProperty("AWDLUcFrames", __atomic_load_n(&ic->ic_awdl_uc_record_count, __ATOMIC_ACQUIRE), 32);
    for (unsigned int i = 0; i < IEEE80211_AWDL_PEER_RECORDS; i++) {
        const struct ieee80211_awdl_peer_record *record = &ic->ic_awdl_peer_records[i];
        uint32_t sequence = __atomic_load_n(&record->sequence, __ATOMIC_ACQUIRE);
        if (!sequence)
            continue;
        char key[32], value[160];
        uint64_t nanos;
        absolutetime_to_nanoseconds(record->rx_uptime, &nanos);
        snprintf(key, sizeof(key), "AWDLPeerEvent%02u", i);
        snprintf(value, sizeof(value), "seq=%u uptime_us=%llu event=%u addr=%02x:%02x:%02x:%02x:%02x:%02x err=%d",
                 sequence, nanos / 1000, record->event, record->addr[0], record->addr[1], record->addr[2],
                 record->addr[3], record->addr[4], record->addr[5], record->err);
        setProperty(key, value);
    }
    setProperty("AWDLPeerEvents", __atomic_load_n(&ic->ic_awdl_peer_record_count, __ATOMIC_ACQUIRE), 32);
    {
        char ls[96];
        snprintf(ls, sizeof(ls), "chan=%u tries=%u failStage=%u failCode=%d", ic->ic_awdl_listener_chan,
            ic->ic_awdl_listener_tries, ic->ic_awdl_listener_stage, ic->ic_awdl_listener_code);
        setProperty("AWDLListener", ls);
        snprintf(ls, sizeof(ls), "station=%u 149:0x%02x 44:0x%02x 6:0x%02x", ic->ic_awdl_listener_station,
            ic->ic_awdl_listener_why[0], ic->ic_awdl_listener_why[1], ic->ic_awdl_listener_why[2]);
        setProperty("AWDLListenerPick", ls);
        if (ic->ic_awdl_iwx) {
            const auto candidate = ic->ic_awdl_native_5g;
            const unsigned local = ItlAWDL::dataEntries(ic->ic_awdl_native_plan, candidate);
            unsigned remote = 0;
            for (const auto ch : ic->ic_awdl_peer_plan)
                remote += candidate && ch == candidate;
            snprintf(ls, sizeof(ls), "candidate=%u local=%u/12 peer=%u/16 live=%u rtg=%u", candidate,
                local, remote, ic->ic_awdl_live_5g, ic->ic_awdl_realtime);
            setProperty("AWDLNativePlan", ls);
        }
        publishQueues(ic);
        char hist[900];
        size_t used = 0;
        hist[0] = 0;
        for (unsigned i = 0; i < nitems(ic->ic_awdl_notif_code) && used + 24 < sizeof(hist); i++)
            if (ic->ic_awdl_notif_count[i])
                used += snprintf(hist + used, sizeof(hist) - used, "%u/%u:%u ", ic->ic_awdl_notif_code[i] >> 8,
                    ic->ic_awdl_notif_code[i] & 0xff, ic->ic_awdl_notif_count[i]);
        setProperty("AWDLNotifs", hist);
    }
    setProperty("AWDLBaReq", ic->ic_awdl_ba_req, 32);
    setProperty("AWDLStationBusy", fDataPlane && fDataPlane->stationBusy());
    setProperty("AWDLBaRespSent", ic->ic_awdl_ba_resp_sent, 32);
    setProperty("AWDLBaRespErr", ic->ic_awdl_ba_resp_err, 32);
    setProperty("AWDLBaReqPending",
        ic->ic_awdl_ba_req > ic->ic_awdl_ba_resp_sent + ic->ic_awdl_ba_resp_err ?
            ic->ic_awdl_ba_req - ic->ic_awdl_ba_resp_sent - ic->ic_awdl_ba_resp_err : 0, 32);
    setProperty("AWDLFwUcMgmt", ic->ic_awdl_fw_uc_mgmt, 32);
    setProperty("AWDLFwUcData", ic->ic_awdl_fw_uc_data, 32);
    setProperty("AWDLFwUcBadCrc", ic->ic_awdl_fw_uc_badcrc, 32);
    {
        char mc[160];
        snprintf(mc, sizeof(mc), "v0:%u/%u v1:%u/%u v2:%u/%u v3:%u/%u",
            ic->ic_awdl_fw_mc_awdl[0], ic->ic_awdl_fw_mc_mgmt[0], ic->ic_awdl_fw_mc_awdl[1], ic->ic_awdl_fw_mc_mgmt[1],
            ic->ic_awdl_fw_mc_awdl[2], ic->ic_awdl_fw_mc_mgmt[2], ic->ic_awdl_fw_mc_awdl[3], ic->ic_awdl_fw_mc_mgmt[3]);
        setProperty("AWDLFwMcAwdlOverMgmt", mc);
        if (ic->ic_awdl_mld_profile) {
            char admission[160];
            snprintf(admission, sizeof(admission),
                "149=0x%x 44=0x%x bits=hint,vstaFail,phyBusy,indoorOnly,indoor,passive,vsta,vstaSup,mccSynced,active,go20",
                ic->ic_awdl_mld_admission[0], ic->ic_awdl_mld_admission[1]);
            setProperty("AWDLMLDAdmission", admission);
        }
        if (ic->ic_awdl_ty89) {
            char ty[160];
            snprintf(ty, sizeof(ty), "admit=0x%x hint149=%u hint44=%u rawAction=%u foreignDrop=%u first=%u err=%u",
                ic->ic_awdl_ty_admission, !!isset(ic->ic_beacon_hint, 149), !!isset(ic->ic_beacon_hint, 44),
                ic->ic_awdl_ty_action, ic->ic_awdl_ty_foreign_action,
                ic->ic_awdl_ty_first_failure >> 16, ic->ic_awdl_ty_first_failure & 0xffff);
            setProperty("AWDLTyDiscovery", ty);
        }
        snprintf(mc, sizeof(mc), "v1:%u v2:%u v3:%u", ic->ic_awdl_mc_variant_roc[1], ic->ic_awdl_mc_variant_roc[2], ic->ic_awdl_mc_variant_roc[3]);
        setProperty("AWDLMcVariantListens", mc);
    }
    setProperty("AWDLFwUcDropDecrypt", ic->ic_awdl_fw_uc_drop_decrypt, 32);
    setProperty("AWDLFwUcLastChannel", ic->ic_awdl_fw_uc_last_chan, 32);
    setProperty("AWDLFwUcLastFc", ic->ic_awdl_fw_uc_last_fc, 32);
    setProperty("AWDLFwForeignData", ic->ic_awdl_fw_foreign_data, 32);
    setProperty("AWDLPromisc", ic->ic_awdl_want_data ? true : false);
    setProperty("AWDLPromiscChanges", ic->ic_awdl_promisc_changes, 32);
    // Which net80211 drop path feeds the station's input errors.
    char st[256];
    snprintf(st, sizeof(st), "ccmp_dec %u unenc %u wepfail %u wrongdir %u wrongbss %u tooshort %u notassoc %u dup %u decap %u ctl %u",
             ic->ic_stats.is_ccmp_dec_errs, ic->ic_stats.is_rx_unencrypted, ic->ic_stats.is_rx_wepfail,
             ic->ic_stats.is_rx_wrongdir, ic->ic_stats.is_rx_wrongbss, ic->ic_stats.is_rx_tooshort,
             ic->ic_stats.is_rx_notassoc, ic->ic_stats.is_rx_dup, ic->ic_stats.is_rx_decap, ic->ic_stats.is_rx_ctl);
    setProperty("NetRxDropStats", st);
    setProperty("AWDLP2PAddrChanges", ic->ic_awdl_p2p_addr_changes, 32);
    if (ic->ic_awdl_rx_uc_action + ic->ic_awdl_rx_uc_data + ic->ic_awdl_rx_uc_other) {
        char src[24];
        snprintf(src, sizeof(src), "%s", ether_sprintf(ic->ic_awdl_rx_uc_last_src));
        setProperty("AWDLRxUcLastSrc", src);
    }
    char me[24];
    snprintf(me, sizeof(me), "%s", ether_sprintf(ic->ic_awdl_addr));
    setProperty("AWDLRadioAddr", me);
    if (ic->ic_awdl_bssid_valid) {
        char bs[24];
        snprintf(bs, sizeof(bs), "%s", ether_sprintf(ic->ic_awdl_bssid));
        setProperty("AWDLRadioBssid", bs);
    }
}

void AirportItlwmAWDLInterface::
publishSyncState()
{
    char buf[24];
    snprintf(buf, sizeof(buf), "%s", ether_sprintf(fSyncMaster.octet));
    setProperty("AWDLSyncMaster", buf);
    setProperty("AWDLSyncMode", fSyncMode, 32);
    setProperty("AWDLAWRunning", fAWRunning);
    setProperty("AWDLAWStarts", fAWStarts, 64);
    setProperty("AWDLAWSeq", fLastSeq, 32);
    setProperty("AWDLSyncUpdates", fSyncUpdates, 64);
    setProperty("AWDLSyncErrUs",
        (uint64_t)(fLastSyncErrUs < 0 ? -fLastSyncErrUs : fLastSyncErrUs), 32);
    setProperty("AWDLPresenceMode", presenceMode(), 32);
}

#pragma mark - creation, mirrors AppleBCMWLANCore::createProxInterface

#ifdef AIRPORT_WCL
IOReturn AirportItlwmSkywalkInterface::
setVIRTUAL_IF_CREATE(apple80211_virt_if_create_data *data)
{
    AirportItlwm *controller = OSDynamicCast(AirportItlwm, getController());
    if (!controller || !data)
        return kIOReturnBadArgument;
    if (data->role == APPLE80211_VIF_SOFT_AP) {
        const IOReturn ret = controller->createSapInterface(data);
        IOLog("itlwm: setVIRTUAL_IF_CREATE(SOFT_AP) -> 0x%x name=%s\n",
            ret, (const char *)data->bsd_name);
        return ret;
    }
    return controller->createAWDLInterface(data);
}

IOReturn AirportItlwm::
createAWDLInterface(apple80211_virt_if_create_data *data)
{
    XYLog("AWDL %s: role %u enabled %d\n", __FUNCTION__, data->role, fAWDLEnabled);
    if (!fAWDLEnabled || data->role != kAirportItlwmRoleAWDL)
        return kIOReturnUnsupported;
    if (fAWDLIf) {
        strlcpy((char *)data->bsd_name, fAWDLIf->getBSDName() ?: "awdl0", sizeof(data->bsd_name));
        return kIOReturnSuccess;
    }

    ether_addr mac;
    memcpy(mac.octet, data->mac, sizeof(mac.octet));
    ether_addr sapMac = {};
    bool sapPresent = false;
#if __IO80211_TARGET >= __MAC_26_0
    sapPresent = fSapIf != nullptr;
    if (sapPresent)
        fSapIf->copyAddress(sapMac);
#endif
    const auto *mainIc = fHalService ? fHalService->get80211Controller() : nullptr;
    if (!mac.octet[0] || (mac.octet[0] & 1) ||
        (mainIc && IEEE80211_ADDR_EQ(mac.octet, mainIc->ic_myaddr)) ||
        (sapPresent && IEEE80211_ADDR_EQ(mac.octet, sapMac.octet))) {
        if (mainIc)
            memcpy(mac.octet, mainIc->ic_myaddr, sizeof(mac.octet));
        else
            memset(mac.octet, 0, sizeof(mac.octet));
        mac.octet[0] |= 0x02;
        mac.octet[5] ^= 0xa5;
        if (mainIc && IEEE80211_ADDR_EQ(mac.octet, mainIc->ic_myaddr))
            mac.octet[5] ^= 0x3c;
        if (sapPresent && IEEE80211_ADDR_EQ(mac.octet, sapMac.octet))
            mac.octet[5] ^= 0x1e;
        memcpy(data->mac, mac.octet, sizeof(data->mac));
    }
    AirportItlwmAWDLInterface *awdl = AirportItlwmAWDLInterface::withController(this, &mac);
    if (!awdl)
        return kIOReturnNoMemory;
    if (!awdl->attach(this)) {
        XYLogE("AWDL %s: attach failed\n", __FUNCTION__);
        awdl->release();
        return kIOReturnError;
    }

    // Same registration sequence the station interface uses in start().
    IOSkywalkEthernetInterface::RegistrationInfo info;
    memset(&info, 0, sizeof(info));
    if (!awdl->initRegistrationInfo(&info, 1, sizeof(info))) {
        XYLogE("AWDL %s: initRegistrationInfo failed\n", __FUNCTION__);
        awdl->detach(this);
        awdl->release();
        return kIOReturnError;
    }
    awdl->mExpansionData->fRegistrationInfo = (IOSkywalkNetworkInterface::RegistrationInfo *)IOMalloc(sizeof(IOSkywalkNetworkInterface::RegistrationInfo));
    awdl->mExpansionData2->fRegistrationInfo = (IOSkywalkEthernetInterface::RegistrationInfo *)IOMalloc(sizeof(IOSkywalkEthernetInterface::RegistrationInfo));
    if (!awdl->mExpansionData->fRegistrationInfo || !awdl->mExpansionData2->fRegistrationInfo) {
        awdl->detach(this);
        awdl->release();
        return kIOReturnNoMemory;
    }
    memcpy(awdl->mExpansionData->fRegistrationInfo, &info, sizeof(info));
    fAWDLNetInfo = awdl->mExpansionData->fRegistrationInfo;
    fAWDLEthInfo = awdl->mExpansionData2->fRegistrationInfo;
    memcpy(awdl->mExpansionData2->fRegistrationInfo, &info, sizeof(info));
    if (!awdl->start(this)) {
        XYLogE("AWDL %s: start failed\n", __FUNCTION__);
        awdl->detach(this);
        awdl->release();
        return kIOReturnError;
    }
    fAWDLIf = awdl;

    if (!awDataAllowed() || !awdl->beginDataPlane(mac)) {
        XYLogE("AWDL %s: Skywalk registration failed\n", __FUNCTION__);
        destroyAWDLInterface();
        return kIOReturnError;
    }
    strlcpy((char *)data->bsd_name, "awdl0", sizeof(data->bsd_name));
    XYLog("AWDL %s: created %s (skywalk)\n", __FUNCTION__, data->bsd_name);
    return kIOReturnSuccess;
}

#endif

IOReturn AirportItlwm::
setAWDLLinkGated(OSObject *owner, void *arg0, void *, void *, void *)
{
    AirportItlwm *that = OSDynamicCast(AirportItlwm, owner);
    if (!that || !that->fAWDLIf)
        return kIOReturnNotReady;
    // Same call as AppleBCMWLANProximityInterface::bringupLink.
    that->fAWDLIf->setLinkState(arg0 ? kIO80211NetworkLinkUp : kIO80211NetworkLinkDown, 1);
    if (!arg0)
        that->fAWDLIf->clearNeighborSeeds();
    if (that->fAWDLIf->dataPlaneActive())
        that->fAWDLIf->dataPlane()->setLink(arg0 != nullptr);
    return kIOReturnSuccess;
}

// XYLogE is kprintf, which the unified log does not carry: a tester's capture never shows it. The outcome of the llw0 create
// goes to the I/O Registry (AWDLLlwStatus) and, for a failure, to IOLog as well.
#define AWDL_LLW_FAILED(step) do { \
    XYLogE("AWDL llw0: create failed at step " #step "\n"); \
    IOLog("itlwm: AWDL llw0: create failed at step " #step "\n"); \
    setProperty("AWDLLlwStatus", "failed at step " #step); \
} while (0)

#ifdef AIRPORT_WCL
IOReturn AirportItlwm::
createLowLatencyInterface(char *bsdName)
{
    if (!bsdName || !fAWDLEnabled || !fAWDLIf)
        return kIOReturnNotReady;
    if (!fHalService->get80211Controller()->ic_awdl_llw_tx)
        return kIOReturnUnsupported;
    if (fLLWBsdIf)
        return completeLowLatencyInterface(bsdName);
    if (fLLWIf)
        return kIOReturnBusy;

    // IO80211SkywalkInterface::getSelfMacAddr() returns the six bytes by value (in RAX), not a pointer to them. The
    // header declared a pointer, so this copy dereferenced the address itself: a general protection fault in
    // wifip2pd's request on every boot with -itlawdl, on every card (the RSI of all seven reported panics, read as a
    // little-endian value, is a locally administered MAC with two zero bytes above it). The address is ours anyway.
    fAWDLIf->copyAddress(fLLWMac);
    static const uint8_t zeroMac[sizeof(fLLWMac)] = {};
    if (!memcmp(&fLLWMac, zeroMac, sizeof(fLLWMac)))
        return kIOReturnNotReady;
    ether_addr *parentMac = &fLLWMac;

    auto *llw = new AirportItlwmLowLatencyInterface;
    if (!llw)
        return kIOReturnNoMemory;
    llw->setParentAddress(*parentMac);
    if (!llw->init(this)) {
        llw->release();
        return kIOReturnError;
    }
    fLLWIf = llw;
    fLLWAttached = false;
    fLLWStarted = false;
    llw->setInterfaceRole(kAirportItlwmLowLatencyRole);
    llw->setInterfaceId(kAirportItlwmLowLatencyInterfaceId);
    awdlSetLowLatencyEnabled(llw, true);
    awdlSetParentInterface(llw, fAWDLIf);
    awdlSetCompanionLowLatencySkywalkInterface(fAWDLIf, llw);
    awdlSetCompanionInterfaceId(llw, awdlGetInterfaceId(fAWDLIf));
    if (!llw->attach(this)) {
        AWDL_LLW_FAILED(1);
        destroyLowLatencyInterface();
        return kIOReturnError;
    }
    fLLWAttached = true;

    IOSkywalkEthernetInterface::RegistrationInfo info;
    memset(&info, 0, sizeof(info));
    if (!llw->initRegistrationInfo(&info, 1, sizeof(info))) {
        AWDL_LLW_FAILED(2);
        destroyLowLatencyInterface();
        return kIOReturnError;
    }

    // Match Tahoe's role-2 RegistrationInfo fields for AppleBCMWLANLowLatencyInterface.
    auto put32 = [](uint8_t *dst, uint32_t value) { memcpy(dst, &value, sizeof(value)); };
    const uint64_t registrationFlags = 0x8000000080ULL;
    const uint16_t txHeadroom = 64;
    const uint32_t lowLatencyFlags = 4;
    const char *prefix = "llw";
    put32(info.bytes + 0x0c, 3);
    put32(info.bytes + 0x14, kAirportItlwmLowLatencyRole);
    memcpy(info.bytes + 0x24, &registrationFlags, sizeof(registrationFlags));
    memcpy(info.bytes + 0x30, &prefix, sizeof(prefix));
    put32(info.bytes + 0x38, 0);
    memcpy(info.bytes + 0x3c, &txHeadroom, sizeof(txHeadroom));
    put32(info.bytes + 0x40, 0);
    memcpy(info.bytes + 0x108, fLLWMac.octet, 4);
    memcpy(info.bytes + 0x10c, fLLWMac.octet + 4, 2);
    put32(info.bytes + 0x120, lowLatencyFlags);

    auto *networkInfo = (IOSkywalkNetworkInterface::RegistrationInfo *)IOMalloc(
        sizeof(IOSkywalkNetworkInterface::RegistrationInfo));
    auto *ethernetInfo = (IOSkywalkEthernetInterface::RegistrationInfo *)IOMalloc(
        sizeof(IOSkywalkEthernetInterface::RegistrationInfo));
    if (!networkInfo || !ethernetInfo) {
        if (networkInfo) IOFree(networkInfo, sizeof(*networkInfo));
        if (ethernetInfo) IOFree(ethernetInfo, sizeof(*ethernetInfo));
        AWDL_LLW_FAILED(3);
        destroyLowLatencyInterface();
        return kIOReturnNoMemory;
    }
    memcpy(networkInfo, &info, sizeof(info));
    memcpy(ethernetInfo, &info, sizeof(info));
    llw->mExpansionData->fRegistrationInfo = networkInfo;
    llw->mExpansionData2->fRegistrationInfo = ethernetInfo;
    fLLWNetInfo = networkInfo;
    fLLWEthInfo = ethernetInfo;
    llw->deferBSDAttach(true);
    if (!llw->start(this)) {
        AWDL_LLW_FAILED(4);
        destroyLowLatencyInterface();
        return kIOReturnError;
    }
    fLLWStarted = true;

    IONetworkInterface *bsd = nullptr;
    fCreatingLLW = true;
    bool ok = IONetworkController::attachInterface(&bsd, false);
    fCreatingLLW = false;
    if (!ok || !bsd) {
        if (bsd) {
            detachInterface(bsd, true);
            bsd->release();
        }
        AWDL_LLW_FAILED(5);
        destroyLowLatencyInterface();
        return kIOReturnError;
    }
    fLLWBsdIf = OSDynamicCast(AirportItlwmLowLatencyEthernetInterface, bsd);
    if (!fLLWBsdIf) {
        detachInterface(bsd, true);
        bsd->release();
        AWDL_LLW_FAILED(6);
        destroyLowLatencyInterface();
        return kIOReturnError;
    }
    setProperty("AWDLLlwStatus", "registering");
    bsd->registerService(kIOServiceAsynchronous);
    return completeLowLatencyInterface(bsdName);
}

IOReturn AirportItlwm::
completeLowLatencyInterface(char *bsdName)
{
    auto *bsd = fLLWBsdIf;
    bsd->retain();
    if (!bsd->bsdRegistrationComplete()) {
        // BSD attach needs this same gate for prepareBSDInterface().
        AbsoluteTime deadline;
        clock_interval_to_deadline(1000, kMillisecondScale, reinterpret_cast<uint64_t *>(&deadline));
        while (fLLWBsdIf == bsd && !bsd->bsdRegistrationComplete()) {
            if (_fCommandGate->commandSleep(bsd, deadline, THREAD_INTERRUPTIBLE) != THREAD_AWAKENED)
                break;
        }
    }
    const bool current = fLLWBsdIf == bsd;
    const bool complete = bsd->bsdRegistrationComplete();
    const IOReturn result = complete ? bsd->bsdRegistrationResult() : kIOReturnNotReady;
    bsd->release();
    if (!current)
        return kIOReturnNotReady;
    if (!complete)
        return kIOReturnNotReady;
    ifnet_t ifp = bsd->getIfnet();
    if (result != kIOReturnSuccess || !ifp) {
        AWDL_LLW_FAILED(7);
        destroyLowLatencyInterface();
        return result != kIOReturnSuccess ? result : kIOReturnError;
    }

    const bool llwUp = fHalService->get80211Controller()->ic_state == IEEE80211_S_RUN &&
        (ifnet_flags(ifp) & IFF_UP);
    bsd->setLinkState(llwUp ? kIO80211NetworkLinkUp : kIO80211NetworkLinkDown);
    fLLWIf->setRunningState(llwUp);
    fLLWIf->reportLinkStatus(llwUp ? 3 : 1, llwUp ? 0x80 : 0);
    snprintf(bsdName, 16, "%s%u", ifnet_name(ifp), ifnet_unit(ifp));
    XYLog("AWDL companion created %s role %u id %u\n", bsdName,
          kAirportItlwmLowLatencyRole, kAirportItlwmLowLatencyInterfaceId);
    setProperty("AWDLLlwStatus", "created");
    return kIOReturnSuccess;
}

IOReturn AirportItlwm::
destroyLowLatencyInterface()
{
    if (!fLLWIf && !fLLWBsdIf)
        return kIOReturnNotFound;
    if (fAWDLIf) {
        awdlSetCompanionLowLatencySkywalkInterface(fAWDLIf, nullptr);
        fAWDLIf->clearLowLatencyData();
    }
    if (fLLWIf)
        awdlSetParentInterface(fLLWIf, nullptr);
    if (fLLWBsdIf) {
        auto *bsd = fLLWBsdIf;
        fLLWBsdIf = nullptr;
        if (_fCommandGate)
            _fCommandGate->commandWakeup(bsd);
        detachInterface(bsd, true);
        bsd->release();
    }
    if (fLLWIf) {
        takeOutOwnRegistrationInfo(fLLWIf, fLLWIf, fLLWNetInfo, fLLWEthInfo);
        if (fLLWStarted)
            fLLWIf->stop(this);
        if (fLLWAttached)
            fLLWIf->detach(this);
        fLLWIf->release();
        fLLWIf = nullptr;
    }
    freeOwnRegistrationInfo(fLLWNetInfo, fLLWEthInfo);
    fLLWStarted = false;
    fLLWAttached = false;
    memset(&fLLWMac, 0, sizeof(fLLWMac));
    return kIOReturnSuccess;
}

#endif

void AirportItlwm::
destroyAWDLInterface()
{
#ifdef AIRPORT_WCL
    destroyLowLatencyInterface();
#endif
    if (fAWDLIf) {
        fAWDLIf->endDataPlane();
        fAWDLIf->teardownAW();
        takeOutOwnRegistrationInfo(fAWDLIf, fAWDLIf, fAWDLNetInfo, fAWDLEthInfo);
        fAWDLIf->stop(this);
        fAWDLIf->detach(this);
        fAWDLIf->release();
        fAWDLIf = nullptr;
    }
    freeOwnRegistrationInfo(fAWDLNetInfo, fAWDLEthInfo);
}

// Log a setter that is accepted but not acted on yet.
#define AWDL_SET_STUB(NAME, TYPE)                       \
IOReturn AirportItlwmAWDLInterface::set##NAME(TYPE *d)  \
{                                                       \
    fCallCount++;                                       \
    AWDL_LOG("%p", d);                                  \
    return kIOReturnSuccess;                            \
}

// Getter without a known layout: tell the caller we have nothing.
#define AWDL_GET_STUB(NAME, TYPE)                       \
IOReturn AirportItlwmAWDLInterface::get##NAME(TYPE *d)  \
{                                                       \
    AWDL_LOG("unsupported");                            \
    return kIOReturnUnsupported;                        \
}

bool AirportItlwmAWDLInterface::
start(IOService *provider)
{
    if (!IO80211AWDLProtocol::start(provider))
        return false;
#ifndef AIRPORT_WCL
    // Sonoma starts the virtual interface returned by createVirtualInterface.
    if (fController && !fDataPlane && !beginDataPlane(fMac)) {
        IO80211AWDLProtocol::stop(provider);
        return false;
    }
#endif
    return true;
}

void AirportItlwmAWDLInterface::
stop(IOService *provider)
{
    fLastBulkTxUs = 0;
    fInFlushData = false;
    stopAWTimeline();
#ifndef AIRPORT_WCL
    endDataPlane();
#endif
    IO80211AWDLProtocol::stop(provider);
}

AirportItlwmAWDLInterface *AirportItlwmAWDLInterface::
withController(AirportItlwm *controller, ether_addr *mac)
{
    AirportItlwmAWDLInterface *ifp = new AirportItlwmAWDLInterface;
    if (!ifp)
        return nullptr;
    if (!ifp->init(controller, mac, kAirportItlwmRoleAWDL, "awdl")) {
        ifp->release();
        return nullptr;
    }
    ifp->fController = controller;
    // Runs on the controller work loop, like the rx path and the ioctls, so the
    // timeline state needs no extra locking.
    if (!awTimelineAllowed())
        return ifp;
    auto addTimer = [ifp, controller](IOTimerEventSource *&timer, IOTimerEventSource::Action action,
                                      const char *name) {
        timer = IOTimerEventSource::timerEventSource(kIOTimerEventSourceOptionsPriorityHigh, ifp, action);
        auto *loop = controller->getWorkLoop();
        if (timer && loop && loop->addEventSource(timer) == kIOReturnSuccess)
            return true;
        AWDL_LOG("%s timer setup failed", name);
        OSSafeReleaseNULL(timer);
        return false;
    };
    ifp->fPeerCacheDone = static_cast<PeerCacheRecord *>(
        IOMalloc(kPeerCacheQueueDepth * sizeof(PeerCacheRecord)));
    if (!ifp->fPeerCacheDone ||
        !addTimer(ifp->fAWTimer, awTimerFired, "AW") ||
        !addTimer(ifp->fPeerCacheTimer, peerCacheTimerFired, "peer cache")) {
        ifp->teardownAW();
        ifp->release();
        return nullptr;
    }
#if __IO80211_TARGET == __MAC_26_0 && !defined(ITL_MACOS27)
    const auto *ic = controller->fHalService->get80211Controller();
    ifp->fNativePeerCache = ic->ic_awdl_standalone_roc && ic->ic_awdl_peer_cache;
#endif
    if ((awUmiAckAllowed() && !addTimer(ifp->fUmiAckTimer, umiAckTimerFired, "umi ack")) ||
        (awListenAllowed() && !addTimer(ifp->fListenTimer, listenTimerFired, "listen")) ||
        (awListenAllowed() && awTxAllowed() && !addTimer(ifp->fTxTimer, txTimerFired, "tx"))) {
        ifp->teardownAW();
        ifp->release();
        return nullptr;
    }
    return ifp;
}

bool AirportItlwmAWDLInterface::
init(IO80211Controller *controller, ether_addr *mac, unsigned int role, char const *prefix)
{
    fLastBulkTxUs = 0;
    fInFlushData = false;
    if (!IO80211AWDLProtocol::init(controller, mac, role, prefix)) {
        AWDL_LOG("super::init failed");
        return false;
    }
    fController = nullptr;
    fDataPlane = nullptr;
    memcpy(&fMac, mac, sizeof(fMac));
    memset(&fSyncParams, 0, sizeof(fSyncParams));
    memset(&fExtensionStateMachineParameters, 0, sizeof(fExtensionStateMachineParameters));
    memset(&fElectionId, 0, sizeof(fElectionId));
    memset(&fElectionMetric, 0, sizeof(fElectionMetric));
    memset(&fElectionRssiThresholds, 0, sizeof(fElectionRssiThresholds));
    memset(&fMinRate, 0, sizeof(fMinRate));
    fExtensionStateMachineParametersValid = false;
    fElectionIdValid = false;
    fElectionMetricValid = false;
    fElectionRssiThresholdsValid = false;
    fMinRateValid = false;
    fSyncEnabled = false;
    fEncryptionType = APPLE80211_CIPHER_NONE;
    fSyncState = 0;
    fAwdlTrafficMask = 0;
    fTrackBulkRx = itlAWDLCoexMode() == kItlAWDLCoexDedicated;
    if (fTrackBulkRx)
        setProperty("AWDLTransferPriority", false);
    fCallCount = 0;
#ifdef DEBUG
    fTxProgress = {};
#endif
    fRxAF = 0;
    fRxAFDropped = 0;
    fRxGroupSync = 0;
    fAWTimer = nullptr;
    fPeerCacheTimer = nullptr;
    fUmiAckTimer = nullptr;
    fUmiAckCount = fUmiAckPosted = 0;
    fPeerCacheDoneCount = fPeerCacheCompleted = fPeerCacheDropped = 0;
    fAWRunning = false;
    fRefUs = 0;
    fMasterResyncPending = false;
    fRefSeq = 0;
    fLastValid = false;
    fLastStartUs = 0;
    fLastStartWallUs = 0;
    fLastSeq = 0;
    fAWStarts = 0;
    fSyncUpdates = 0;
    fLastSyncErrUs = 0;
    memset(&fSyncMaster, 0, sizeof(fSyncMaster));
    memset(&fSyncParent, 0, sizeof(fSyncParent));
    fSyncMode = 0;
    fPresenceMode = 0;
    fMasterPresenceMode = 0;
    fMasterSlotUs = 0;
    fAwaitingMasterSync = false;
    memset(fChanSeq, 0, sizeof(fChanSeq));
    fChanSeqValid = false;
    fHighDutyChanSeq = false;
    fChanSeqGets = 0;
    fChannelGets = 0;
    fReportedChannel = 0;
    fPeerSeq44Last = fPeerSeq44Min = fPeerSeq44Max = 0;
    fPeerSeq44Seen = false;
    fInAW = false;
    fTsfOffset = 0;
    fTsfValid = false;
    fSyncOutliers = 0;
    fSyncOutliersTotal = 0;
    fListenSlot = 0;
    fListenStarted = 0;
    fListenBusy = 0;
    fListenSkippedHome = 0;
    fListenRecovered = 0;
    fListenAlignedAtUs = 0;
    fListenDwellTU = kListenDwellTU;
    fListenEveryNth = kListenEveryNthSlot;
    fListenTimer = nullptr;
    fListenAlign = 1;
    fListenAlignedActive = false;
    fListenNextChan = 0;
    fListenNextDwellTU = 0;
    fListenNextTxStartUs = fListenNextEndUs = fListenNextResumeUs = 0;
    fListenAligned = 0;
    fListenNoSlot = 0;
    fListenHunt = 0;
    fHuntStartUs = fHuntNextUs = fListenNextHuntGapUs = 0;
    memset(fPeers, 0, sizeof(fPeers));
    for (auto &peer : fPeers)
        peer.calib.assumeZero = true;  // offset 0 is the wire format's own reading until frames say otherwise
    fListenPeer = 0;
    fTxPeerUs = 0;
    memset(fPendingUnicastMI, 0, sizeof(fPendingUnicastMI));
    fTxUnicastMIUs = fPeerPauseUs = 0;
    fPeerUpdates = 0;
    fPeerPredHit = 0;
    fPeerPredMiss = 0;
    fPeerLastErrUs = 0;
    fPeerPhaseJumps = 0;
    fRxAFChan6 = 0;
    fRxAFChan44 = 0;
    fRxAFChan149 = 0;
    fRxAFChanOther = 0;
    fRxAFChan161 = 0;
    memset(fListenOnChan, 0, sizeof(fListenOnChan));
    fSyncTmplLen = 0;
    fSyncTmplSets = 0;
    memset(fServiceMerge.peers, 0, sizeof(fServiceMerge.peers));
    fServiceMerge.clock = 0;
    fMITmplLen = 0;
    fOOBSets = 0;
    fOOBAutoSets = 0;
    fAfTxMode = 0;
    fTxTimer = nullptr;
    fTxChan = 0;
    fTxPending = 0;
    fTxMIOffsetUs = 0;
    fTxMIRetryUs = 0;
    fTxMIBitmap = 0;
    fMIChangedUs = 0;
    fTxMIFirst = 0;
    fTxSlotUs = fTxEndUs = fTxDataUs = fTxPollUs = fPeerPauseUs = fTxBackoffUntilUs = 0;
    fTxSeq = 0;
    fMasterChannel = 0;
    fSecondaryMasterChannel = 0;
    fTxPSF = 0;
    fTxMI = 0;
    fTxRefused = 0;
    fTxSkipMode = 0;
    fTxLastErr = 0;
    fTxLastLen = 0;
    fDataRx = 0;
    fDataRxUnicast = 0;
    fDataTxUnicast = 0;
    fDataRxBad = 0;
    fDataRxDuplicate = 0;
    fDataRxAmsdu = 0;
    fDataTxAmsdu = 0;
    fDataRxNoBuf = 0;
    fDataRxLastLen = 0;
    fDataRxLastType = 0;
    fNdSeeded = fNdSeedSkipped = fNdSeedFailed = 0;
    memset(fNdPeers, 0, sizeof(fNdPeers));
    memset(fRxIp, 0, sizeof(fRxIp));
    fRxIpCount = 0;
    fRxGroupData = fRxGroupUdp5353 = 0;
    memset(fLowLatencyDataQ, 0, sizeof(fLowLatencyDataQ));
    fLowLatencyDataQHead = 0;
    fLowLatencyDataQCount = 0;
    fLowLatencySeq = 0;
    fDataSeq = 0;
    fDataTx = 0;
    fPmRxSent = fPmTxSent = fPmRxAdded = fPmTxAdded = fPmFlushes = 0;
    fPmRxOff = fPmTxOff = 0;
    fPmState = 0;
    fDataTxDeferred = 0;
    fDataTxErr = 0;
    fGroupInitial = 0;
    fGroupRepeated = 0;
    fGroupRepeatQueued = 0;
    fGroupExpired = 0;
    fGroupRepeatLastDueUs = 0;
    fListenOwn = 0;
    fListenPeerSlots = fListenHandover = 0;
    memset(fRxGap, 0, sizeof(fRxGap));
    fBssidSets = 0;
    fPeerCacheOps = 0;
    fDataTxNotCommon = 0;
    fDataTxHeard = 0;
    fCoexGateHolds = 0;
    fCoexGateAway = 0;
    fCoexGateDoze = 0;
    fCoexGateForcedResumes = 0;
    fPeerPauseForcedResumes = 0;
    fLastPubCoexGateHolds = 0;
    fLastPubCoexGateAway = 0;
    fLastPubCoexGateDoze = 0;
    fLastPubCoexGateForcedResumes = 0;
    fLastPubPeerPauseForcedResumes = 0;
    AWDL_LOG("role %u prefix %s mac %s", role, prefix, ether_sprintf(mac->octet));
    return true;
}

void AirportItlwmAWDLInterface::
free()
{
    AWDL_LOG("calls %llu", fCallCount);
    endDataPlane();
    teardownAW();
    if (fPeerCacheDone)
        IOFree(fPeerCacheDone, kPeerCacheQueueDepth * sizeof(PeerCacheRecord));
    delete fRangingKeys;
    IO80211AWDLProtocol::free();
}

IOReturn AirportItlwmAWDLInterface::
setMacAddress(ether_addr &mac)
{
    if (memcmp(&fMac, &mac, sizeof(fMac)))
        clearRangingKeys();
    memcpy(&fMac, &mac, sizeof(fMac));
    AWDL_LOG("%s", ether_sprintf(mac.octet));
    publishAWDLAddress();
    return kIOReturnSuccess;
}

// Give the radio awdl0's address (P2P device MAC, unicast rx accounting).
void AirportItlwmAWDLInterface::
publishAWDLAddress()
{
    if (!awTxAllowed() || !fController)
        return;
    ieee80211com *ic = fController->fHalService->get80211Controller();
    if (!ic)
        return;
    if (ic->ic_awdl_addr_gen && !memcmp(ic->ic_awdl_addr, &fMac, sizeof(fMac)))
        return;
    memcpy(ic->ic_awdl_addr, &fMac, sizeof(fMac));
    ic->ic_awdl_addr_gen++;
}

template <typename Arg>
bool AirportItlwmAWDLInterface::
withAWDLGate(Arg *d, IOReturn (AirportItlwmAWDLInterface::*method)(Arg *), IOReturn *result)
{
    if (!d) {
        *result = kIOReturnBadArgument;
        return true;
    }
    IOWorkLoop *loop = _fCommandGate ? _fCommandGate->getWorkLoop() : nullptr;
    if (_fCommandGate && (!loop || !loop->inGate())) {
        struct GateCall {
            IOReturn (AirportItlwmAWDLInterface::*method)(Arg *);
            Arg *arg;
        } call{ method, d };
        *result = _fCommandGate->runAction(
            [](OSObject *, void *owner, void *ctx, void *, void *) -> IOReturn {
                auto *self = static_cast<AirportItlwmAWDLInterface *>(owner);
                auto *c = static_cast<GateCall *>(ctx);
                return (self->*(c->method))(c->arg);
            }, this, &call);
        return true;
    }
    return false;
}

#pragma mark - getters with cached state

IOReturn AirportItlwmAWDLInterface::
getSSID(apple80211_ssid_data *d)
{
    memset(d, 0, sizeof(*d));
    d->version = APPLE80211_VERSION;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getCHANNEL(apple80211_channel_data *d)
{
    auto *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    const uint8_t active = ic ? ic->ic_awdl_listen_chan : 0;
    const bool six = active && IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[active]);
    const uint8_t chan = six ? ieee80211_chan2number(ic, &ic->ic_channels[active]) :
        (ic && ic->ic_awdl_listener_chan ? ic->ic_awdl_listener_chan : 6);
    memset(d, 0, sizeof(*d));
    d->version = APPLE80211_VERSION;
    d->channel.version = APPLE80211_VERSION;
    d->channel.channel = chan;
    d->channel.flags = (six ? APPLE80211_C_FLAG_6GHZ :
        chan <= 14 ? APPLE80211_C_FLAG_2GHZ : APPLE80211_C_FLAG_5GHZ) |
        APPLE80211_C_FLAG_20MHZ;
    // Record the exact pair returned to IO80211 without publishing from a getter.
    __atomic_store_n(&fReportedChannel, (uint64_t(d->channel.flags) << 32) | chan, __ATOMIC_RELAXED);
    __atomic_add_fetch(&fChannelGets, 1, __ATOMIC_RELEASE);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getBSSID(apple80211_bssid_data *d)
{
    memset(d, 0, sizeof(*d));
    d->version = APPLE80211_VERSION;
    memcpy(&d->bssid, &fMac, sizeof(fMac));
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getSTATE(apple80211_state_data *d)
{
    if (!d)
        return kIOReturnBadArgument;
    memset(d, 0, sizeof(*d));
    d->version = APPLE80211_VERSION;
    d->state = fAWRunning ? APPLE80211_S_RUN : APPLE80211_S_INIT;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getAWDL_SYNC_PARAMS(apple80211_awdl_sync_params *d)
{
    if (!d)
        return kIOReturnBadArgument;
    memcpy(d, &fSyncParams, sizeof(*d));
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getAWDL_SYNC_ENABLED(apple80211_awdl_sync_enabled *d)
{
    memset(d, 0, sizeof(*d));
    d->version = APPLE80211_VERSION;
    d->enabled = fSyncEnabled;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getAWDL_SYNC_STATE(apple80211_awdl_sync_state *d)
{
    memset(d, 0, sizeof(*d));
    d->version = APPLE80211_VERSION;
    d->state = fSyncState;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getPEER_CACHE_MAXIMUM_SIZE(apple80211_peer_cache_maximum_size *d)
{
    memset(d, 0, sizeof(*d));
    d->version = APPLE80211_VERSION;
    d->max_peers = 32;
    return kIOReturnSuccess;
}

#pragma mark - setters with cached state

IOReturn AirportItlwmAWDLInterface::
setAWDL_SYNC_PARAMS(apple80211_awdl_sync_params *d)
{
    fCallCount++;
    memcpy(&fSyncParams, d, sizeof(fSyncParams));
    if (fController) {
        auto ic = fController->fHalService->get80211Controller();
        ic->ic_awdl_sync_period_tu = d->synchronization_frame_period ?:
            IEEE80211_AWDL_DEFAULT_SYNC_PERIOD_TU;
    }
    AWDL_LOG("aw_len %u aw_period %u ext_len %u sync_frame_period %u",
             d->availability_window_length, d->availability_window_period,
             d->extension_length, d->synchronization_frame_period);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_SYNC_ENABLED(apple80211_awdl_sync_enabled *d)
{
    IOReturn gated = kIOReturnSuccess;
    if (withAWDLGate(d, &AirportItlwmAWDLInterface::setAWDL_SYNC_ENABLED, &gated))
        return gated;
    fCallCount++;
    fSyncEnabled = d->enabled != 0;
    AWDL_LOG("enabled %u", d->enabled);
    if (!awTimelineAllowed())
        return kIOReturnSuccess;
    setProperty("AWDLSyncEnabled", fSyncEnabled);
    if (fSyncEnabled)
        startAWTimeline();
    else
        stopAWTimeline();
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_SYNC_STATE(apple80211_awdl_sync_state *d)
{
    fCallCount++;
    // IO80211AWDLPeerManager::programChipWithNewMaster: +4 mode, +8 the master
    // to follow (our own address when we are master), +16 op mode, +20 flags.
    const uint8_t *raw = (const uint8_t *)d;
    fSyncState = d->state;
    AWDL_LOG("state %u", d->state);
    if (!awTimelineAllowed())
        return kIOReturnSuccess;
    const ether_addr previousMaster = fSyncMaster;
    memcpy(&fSyncMaster, raw + 8, sizeof(fSyncMaster));
    memcpy(&fSyncMode, raw + 16, sizeof(fSyncMode));
    AWDL_LOG("state %u master %s mode %u flags 0x%x", d->state, ether_sprintf(fSyncMaster.octet),
             fSyncMode, raw[20]);
    if (fAWRunning &&
        (!IEEE80211_ADDR_EQ(&previousMaster, &fSyncMaster) || fAwaitingMasterSync)) {
        const auto action = [](OSObject *, void *owner, void *, void *, void *) -> IOReturn {
            auto that = static_cast<AirportItlwmAWDLInterface *>(owner);
            if (that->fAWRunning) {
                /* AW events synchronously run elections, which call this ioctl. */
                that->fMasterResyncPending = true;
                that->fAWTimer->setTimeoutUS(1);
            }
            return kIOReturnSuccess;
        };
        IOWorkLoop *loop = _fCommandGate ? _fCommandGate->getWorkLoop() : nullptr;
        if (_fCommandGate && (!loop || !loop->inGate()))
            _fCommandGate->runAction(action, this);
        else
            action(nullptr, this, nullptr, nullptr, nullptr);
    }
    publishSyncState();
    return kIOReturnSuccess;
}

// +4 BSSID (Broadcom stores it at ivars +608 and creates its firmware AWDL
// interface with it, AppleBCMWLANProximityInterface::setAWDL_BSSID); all zero
// tears the interface down. +10: a second address, logged only.
IOReturn AirportItlwmAWDLInterface::
setAWDL_BSSID(apple80211_awdl_bssid *d)
{
    IOReturn gated = kIOReturnSuccess;
    if (withAWDLGate(d, &AirportItlwmAWDLInterface::setAWDL_BSSID, &gated))
        return gated;
    fCallCount++;
    AWDL_LOG("bssid %s", ether_sprintf(d->bssid));
    if (!awTimelineAllowed())
        return kIOReturnSuccess;
    char b[48];
    snprintf(b, sizeof(b), "%s", ether_sprintf(d->bssid));
    size_t n = strlen(b);
    snprintf(b + n, sizeof(b) - n, " %s", ether_sprintf(d->unk_mac));
    setProperty("AWDLBssid", b);
    fBssidSets++;
    setProperty("AWDLBssidSets", fBssidSets, 64);
    if (!awDataAllowed() || !fController)
        return kIOReturnSuccess;
    ieee80211com *ic = fController->fHalService->get80211Controller();
    if (!ic)
        return kIOReturnSuccess;
    static const uint8_t zero[6] = {};
    bool valid = memcmp(d->bssid, zero, 6) != 0;
    if (valid == (ic->ic_awdl_bssid_valid != 0) && (!valid || !memcmp(ic->ic_awdl_bssid, d->bssid, 6)))
        return kIOReturnSuccess;
    memcpy(ic->ic_awdl_bssid, d->bssid, 6);
    ic->ic_awdl_bssid_valid = valid;
    ic->ic_awdl_addr_gen++;     // the P2P MAC is re-programmed before the next dwell
    return kIOReturnSuccess;
}

// Broadcom: awdl_peer_op puts the peer (address, HT/VHT/HE caps, its channel
// sequence) into the firmware peer cache before unicast. Layout as read by
// AppleBCMWLANProximityInterface::setPEER_CACHE_CONTROL: +4 opcode, +8 MAC,
// +16 HT IE (45, 26, ...), +44 ampdu, +45 VHT present, +46 VHT IE, +60 HE,
// +68.. channel sequence.
IOReturn AirportItlwmAWDLInterface::
setPEER_CACHE_CONTROL(apple80211_peer_cache_control *d)
{
    fCallCount++;
    if (!awTimelineAllowed())
        return kIOReturnSuccess;
    if (!d)
        return kIOReturnBadArgument;
    const uint8_t *r = (const uint8_t *)d;
    uint32_t op = 0;
    memcpy(&op, r + 4, sizeof(op));
    fPeerCacheOps++;
    char s[96];
    snprintf(s, sizeof(s), "op %u %s ht %u/%u vht %u he %u", op, ether_sprintf((uint8_t *)r + 8),
             r[16], r[17], r[45], r[60]);
    setProperty("AWDLPeerCacheLast", s);
    setProperty("AWDLPeerCacheOps", fPeerCacheOps, 64);
    if (op == 0 || op == 2 || op == 6) {
        if (!_fCommandGate || !fController)
            return fNativePeerCache ? kIOReturnNotReady : kIOReturnSuccess;
        const IOReturn result = _fCommandGate->runAction([](OSObject *, void *owner, void *data, void *operation,
                                                            void *) -> IOReturn {
            auto that = static_cast<AirportItlwmAWDLInterface *>(owner);
            if (that->fNativePeerCache &&
                (!that->fPeerCacheTimer || that->fPeerCacheDoneCount == kPeerCacheQueueDepth)) {
                that->setProperty("AWDLPeerCacheDropped", ++that->fPeerCacheDropped, 32);
                return kIOReturnNoResources;
            }
            ieee80211com *ic = that->fController->fHalService->get80211Controller();
            if (ic && ic->ic_awdl_peer_cache) {
                const auto *peer = static_cast<const uint8_t *>(data);
                int ampduParam = -1;
                if ((uintptr_t)operation != 2) {
                    const auto *ht = reinterpret_cast<const ieee80211_ie_htcap *>(peer + 8);
                    if (ht->hc_id == IEEE80211_ELEMID_HTCAPS && ht->hc_len == sizeof(*ht) - 2)
                        ampduParam = ht->hc_param;
                }
                ic->ic_awdl_peer_cache(ic, (uint32_t)(uintptr_t)operation, peer, ampduParam);
            }
            // Answer it, after this handler has returned and the caller is asleep (see the member comment).
            if (that->fPeerCacheTimer) {
                if (that->fPeerCacheDoneCount < kPeerCacheQueueDepth) {
                    uint8_t *slot = that->fPeerCacheDone[that->fPeerCacheDoneCount++];
                    memcpy(slot, (const uint8_t *)data - 8, kPeerCacheBytes);
                    const uint32_t result = (uint32_t)(uintptr_t)operation == 2 ? 3 : 1;
                    memcpy(slot + 4, &result, sizeof(result));
                    if (that->fPeerCacheDoneCount == 1 || !that->fNativePeerCache)
                        that->fPeerCacheTimer->setTimeoutMS(10);
                } else {
                    that->fPeerCacheDropped++;
                }
            }
            return kIOReturnSuccess;
        }, this, (void *)(r + 8), (void *)(uintptr_t)op);
        if (fNativePeerCache || result != kIOReturnSuccess)
            return result;
    }
    return kIOReturnSuccess;
}

void AirportItlwmAWDLInterface::
umiAckTimerFired(OSObject *owner, IOTimerEventSource *)
{
    if (auto *self = OSDynamicCast(AirportItlwmAWDLInterface, owner))
        self->postUmiAcks();
}

void AirportItlwmAWDLInterface::
confirmUnicastMI(const uint8_t *peer)
{
    if (!fAWRunning || !fUmiAckTimer || fUmiAckCount >= kUmiAckDepth)
        return;
    for (unsigned i = 0; i < fUmiAckCount; i++)
        if (IEEE80211_ADDR_EQ(fUmiAckPeers[i], peer))
            return;
    IEEE80211_ADDR_COPY(fUmiAckPeers[fUmiAckCount++], peer);
    if (fUmiAckCount == 1)
        fUmiAckTimer->setTimeoutMS(1);
}

void AirportItlwmAWDLInterface::
postUmiAcks()
{
#ifndef APPLE80211_M_AWDL_UNICAST_AF_STATUS
#define APPLE80211_M_AWDL_UNICAST_AF_STATUS 69
#endif
    uint8_t peers[kUmiAckDepth][6];
    const unsigned count = fUmiAckCount;
    memcpy(peers, fUmiAckPeers, sizeof(peers));
    fUmiAckCount = 0;
    for (unsigned i = 0; i < count; i++) {
        uint8_t status[64] = {};
        memcpy(status, peers[i], 6);            // status[6] = 0: acknowledged
        if (fNativePeerCache)
            reportDataPathEvents(APPLE80211_M_AWDL_UNICAST_AF_STATUS, status, sizeof(status), false);
        else
            postMessage(APPLE80211_M_AWDL_UNICAST_AF_STATUS, status, sizeof(status), false);
        fUmiAckPosted++;
    }
    if (count)
        setProperty("AWDLUmiAckPosted", fUmiAckPosted, 32);
}

void AirportItlwmAWDLInterface::
peerCacheTimerFired(OSObject *owner, IOTimerEventSource *)
{
    if (auto *self = OSDynamicCast(AirportItlwmAWDLInterface, owner)) {
        self->postPeerCacheCompletions();
        if (self->fAWRunning && self->fNativePeerCache)
            self->requestNativePeerCache(hostUs());
    }
}

void AirportItlwmAWDLInterface::
publishCoexGateState()
{
    if (fCoexGateHolds != fLastPubCoexGateHolds) {
        fLastPubCoexGateHolds = fCoexGateHolds;
        setProperty("AWDLCoexGateHolds", fCoexGateHolds, 64);
    }
    if (fCoexGateAway != fLastPubCoexGateAway) {
        fLastPubCoexGateAway = fCoexGateAway;
        setProperty("AWDLCoexGateAway", fCoexGateAway, 64);
    }
    if (fCoexGateDoze != fLastPubCoexGateDoze) {
        fLastPubCoexGateDoze = fCoexGateDoze;
        setProperty("AWDLCoexGateDoze", fCoexGateDoze, 64);
    }
    if (fCoexGateForcedResumes != fLastPubCoexGateForcedResumes) {
        fLastPubCoexGateForcedResumes = fCoexGateForcedResumes;
        setProperty("AWDLCoexGateForcedResumes", fCoexGateForcedResumes, 64);
    }
    if (fPeerPauseForcedResumes != fLastPubPeerPauseForcedResumes) {
        fLastPubPeerPauseForcedResumes = fPeerPauseForcedResumes;
        setProperty("AWDLPeerPauseForcedResumes", fPeerPauseForcedResumes, 64);
    }
}

void AirportItlwmAWDLInterface::
notePeerData(const uint8_t *address, uint64_t now, size_t length, bool received,
             uint8_t channel, uint32_t rxTsf, const uint8_t *packet)
{
    if (!fAWRunning || !address || IEEE80211_IS_MULTICAST(address))
        return;
    auto &peer = peerRecord(address);
    if (!IEEE80211_ADDR_EQ(&peer.mac, address)) {
        peer = {};
        IEEE80211_ADDR_COPY(&peer.mac, address);
    }
    if (!peer.seenUs && !peer.observedUs)
        peer.observedUs = now ? now : 1;

    const uint32_t nowMs = uint32_t(now / 1000);
    auto *ic = fController->fHalService->get80211Controller();
    __atomic_store_n(&ic->ic_awdl_last_data_us, now, __ATOMIC_RELAXED);
    const bool wasBulk = ItlAWDL::BulkRx::active(peer.bulkRx.confirmedMs, nowMs);
    if (packet && !peer.airDropRoles)
        peer.bulkRx.note(packet, length, received, nowMs, fMITmpl, fMITmplLen);
    if (packet && length >= kAWDLBulkFrameMin)
        peer.transfer.note(now, kCoexResumeGapUs, length, received,
            (peer.airDropRoles & (kAirDropLocal | kAirDropRemote)) != 0,
            received && nowMs && peer.bulkRx.confirmedMs == nowMs);

    // A quiet gap releases the STA, but the next file need not repeat TLV 35.
    // Small background replies alone must not restart an idle transfer.
    const uint8_t previous = peer.airDropRoles;
    const bool expired = (previous & kAirDropData) && !airDropDataActive(peer, now);
    if (previous) {
        const bool idle = (previous & kAirDropIdle) || expired;
        peer.airDropRoles = (previous & (kAirDropLocal | kAirDropRemote)) |
            (idle && length < kAWDLBulkFrameMin ? kAirDropIdle : kAirDropData);
    }
    if (received) {
        // Reordered data can arrive after another sync. Use its original RX time
        // against the current anchor, without changing the sync clock.
        if (rxTsf && fTsfValid && channel && peerScheduleFresh(peer, now)) {
            const uint32_t age = uint32_t(now) - (rxTsf + fTsfOffset);
            if (age <= now - peer.seenUs) {
                const int64_t delta = int64_t(now - age) - peer.refUs;
                const int64_t slot = floorDiv(delta, peer.slotUs);
                const uint16_t seq = uint16_t(peer.refSeq + slot * peer.pm);
                peer.calib.noteFrame(now - age, seq / peer.pm, delta - slot * peer.slotUs,
                    peer.slotUs, peer.channels, channel);
            }
        }
        peer.lastDataRxUs = now;
        peer.lastDataRxChan = channel;
    } else {
        peer.lastDataTxUs = now;
    }
    if (expired || previous != peer.airDropRoles ||
        (!wasBulk && ItlAWDL::BulkRx::active(peer.bulkRx.confirmedMs, nowMs)))
        updatePeerChannels(fController->fHalService->get80211Controller(), now);
}

void AirportItlwmAWDLInterface::
notePeerCacheData(const uint8_t *address, uint64_t now)
{
    if (!fAWRunning || !address || IEEE80211_IS_MULTICAST(address))
        return;
    auto &peer = peerRecord(address);
    if (!IEEE80211_ADDR_EQ(&peer.mac, address)) {
        peer = {};
        IEEE80211_ADDR_COPY(&peer.mac, address);
        peer.observedUs = now ? now : 1;
    } else if (!peer.seenUs && !peer.observedUs) {
        peer.observedUs = now ? now : 1;
    }
    if (peer.cacheDataUs && now - peer.cacheDataUs > kPeerCacheActiveUs)
        peer.cacheConfirmed = false;
    peer.cacheDataUs = now;
}

void AirportItlwmAWDLInterface::
requestNativePeerCache(uint64_t now)
{
#if __IO80211_TARGET == __MAC_26_0 && !defined(ITL_MACOS27)
    static constexpr uint64_t kPeerCacheRetryUs = 1000000;
    if (!fPeerCacheTimer || fPeerCacheDoneCount)
        return;
    for (auto &peer : fPeers) {
        if (!peer.cacheDataUs || now < peer.cacheDataUs || now - peer.cacheDataUs > kPeerCacheActiveUs ||
            peer.cacheConfirmed || (peer.cacheAskedUs && now - peer.cacheAskedUs < kPeerCacheRetryUs))
            continue;
        // Skywalk injection bypasses the native hooks that cache a peer on first data.
        ether_addr address = peer.mac;
        peer.cacheAskedUs = now;
        unsigned alreadyCached = 0;
        cachePeer(&address, &alreadyCached);
        setProperty("AWDLPeerCacheAsked", ++fNativePeerCacheAsked, 32);
        if (alreadyCached && IEEE80211_ADDR_EQ(&peer.mac, &address)) {
            peer.cacheConfirmed = true;
            setProperty("AWDLPeerCacheAlready", ++fNativePeerCacheAlready, 32);
        }
        break;
    }
    // D1: pass per-peer RX/TX activity timestamps to IO80211PeerManager so peers stay cached across transfers.
    void *pm = itlSkywalkGetPeerManager(static_cast<IO80211SkywalkInterface *>(this));
    if (pm && (reinterpret_cast<uintptr_t>(pm) < 0xffffff8000000000ULL ||
               *reinterpret_cast<const uintptr_t *>(pm) !=
                   reinterpret_cast<uintptr_t>(itlAWDLPeerManagerVtable + 2)))
        pm = nullptr;
    if (!pm)
        return;
    bool activityUpdated = false;
    for (auto &peer : fPeers) {
        if (!peer.seenUs && !peer.observedUs)
            continue;
        const bool needRx = peer.lastDataRxUs > peer.cacheRxGivenUs && peer.lastDataRxUs <= now;
        const bool needTx = peer.lastDataTxUs > peer.cacheTxGivenUs && peer.lastDataTxUs <= now;
        if (!needRx && !needTx)
            continue;
        void *nativePeer = itlPeerManagerFindPeer(pm, peer.mac.octet);
        if (!nativePeer)
            continue;
        uint64_t absTime = 0;
        if (needRx) {
            nanoseconds_to_absolutetime(peer.lastDataRxUs * 1000, &absTime);
            itlPeerSetLastRxUnicast(nativePeer, absTime);
            peer.cacheRxGivenUs = peer.lastDataRxUs;
            ++fPeerActivityRx;
            activityUpdated = true;
        }
        if (needTx) {
            nanoseconds_to_absolutetime(peer.lastDataTxUs * 1000, &absTime);
            itlPeerSetLastQueuePacket(nativePeer, absTime);
            peer.cacheTxGivenUs = peer.lastDataTxUs;
            ++fPeerActivityTx;
            activityUpdated = true;
        }
    }
    if (activityUpdated) {
        if (fPeerActivityRx != fLastPubPeerActivityRx) {
            fLastPubPeerActivityRx = fPeerActivityRx;
            setProperty("AWDLPeerActivityRx", fPeerActivityRx, 64);
        }
        if (fPeerActivityTx != fLastPubPeerActivityTx) {
            fLastPubPeerActivityTx = fPeerActivityTx;
            setProperty("AWDLPeerActivityTx", fPeerActivityTx, 64);
        }
    }
#endif
}

void AirportItlwmAWDLInterface::
postPeerCacheCompletions()
{
#ifndef APPLE80211_M_PEER_CACHE_CONTROL
#define APPLE80211_M_PEER_CACHE_CONTROL 51
#endif
    const unsigned count = fPeerCacheDoneCount;
    for (unsigned i = 0; i < count && fPeerCacheDoneCount; i++) {
        uint8_t record[kPeerCacheBytes];
        memcpy(record, fPeerCacheDone[0], sizeof(record));
        --fPeerCacheDoneCount;
        memmove(fPeerCacheDone, fPeerCacheDone + 1, fPeerCacheDoneCount * sizeof(record));
        if (fNativePeerCache) {
            uint32_t operation;
            ether_addr address;
            memcpy(&operation, record + 4, sizeof(operation));
            memcpy(&address, record + 8, sizeof(address));
            reportDataPathEvents(APPLE80211_M_PEER_CACHE_CONTROL, record, sizeof(record), false);
            if (operation == 3) {
                auto &peer = peerRecord(address.octet);
                if (IEEE80211_ADDR_EQ(&peer.mac, &address)) {
                    peer.cacheConfirmed = false;
                    peer.cacheAskedUs = 0;
                }
            }
        } else {
            postMessage(APPLE80211_M_PEER_CACHE_CONTROL, record, sizeof(record), false);
        }
        fPeerCacheCompleted++;
    }
    if (count) {
        setProperty("AWDLPeerCacheCompleted", fPeerCacheCompleted, 32);
        if (fPeerCacheDropped)
            setProperty("AWDLPeerCacheDropped", fPeerCacheDropped, 32);
    }
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_PRESENCE_MODE(apple80211_awdl_presence_mode *d)
{
    fCallCount++;
    fPresenceMode = d->mode;
    AWDL_LOG("mode %u", d->mode);
    return kIOReturnSuccess;
}

#pragma mark - stage 3: transmit peer-manager PSF and MI payloads

// Payload pointers come from IO80211AWDLPeerManager's own buffers
// (updateSyncFrameTemplate: 512 bytes on its stack; buildMasterIndicationTemplate:
// 0x4b0 bytes in its ivars). Only copy from kernel addresses.
static bool awdlKernelPtr(const void *p)
{
    return (uintptr_t)p >= 0xffffff8000000000ULL;
}

// "type:len type:len ..." of a TLV buffer, to check which TLVs the system
// supplies and which the firmware is expected to add.
static void awdlTLVList(const uint8_t *b, size_t len, char *out, size_t outLen)
{
    size_t off = 0, n = 0;
    out[0] = 0;
    while (off + 3 <= len && n + 12 < outLen) {
        uint16_t tlen = b[off + 1] | (b[off + 2] << 8);
        if (tlen > len - off - 3)
            break;
        n += snprintf(out + n, outLen - n, "%s%u:%u", n ? " " : "", b[off], tlen);
        off += 3 + tlen;
    }
    if (off != len && n + 12 < outLen)
        snprintf(out + n, outLen - n, " !%zu/%zu", off, len);
}

static void awdlHex(const uint8_t *b, size_t len, char *out, size_t outLen)
{
    size_t n = 0;
    out[0] = 0;
    for (size_t i = 0; i < len && n + 3 < outLen; i++)
        n += snprintf(out + n, outLen - n, "%02x", b[i]);
}

// ioctl 151, from IO80211AWDLPeerManager::updateSyncFrameTemplate: +4 length,
// +8 pointer. TLVs only (service params, election v2, data path state, ...);
// Broadcom hands it to the firmware ("awdl_payload"), which adds the AWDL
// header, the sync parameters and the channel sequence when it sends a PSF.
IOReturn AirportItlwmAWDLInterface::
setAWDL_SYNC_FRAME_TEMPLATE(apple80211_awdl_sync_frame_template *d)
{
    IOReturn gated = kIOReturnSuccess;
    if (withAWDLGate(d, &AirportItlwmAWDLInterface::setAWDL_SYNC_FRAME_TEMPLATE, &gated))
        return gated;
    fCallCount++;
    const uint8_t *raw = (const uint8_t *)d;
    uint32_t len = 0;
    const uint8_t *p = nullptr;
    memcpy(&len, raw + 4, sizeof(len));
    memcpy(&p, raw + 8, sizeof(p));
    AWDL_LOG("version %u len %u", d->version, len);
    if (!awTimelineAllowed())
        return kIOReturnSuccess;
    if (!len || len > sizeof(fSyncTmpl) || !awdlKernelPtr(p))
        return kIOReturnBadArgument;
    memcpy(fSyncTmpl, p, len);
    fSyncTmplLen = (uint16_t)len;
    fSyncTmplSets++;
    char tlvs[160];
    awdlTLVList(fSyncTmpl, len, tlvs, sizeof(tlvs));
    setProperty("AWDLTxSyncTmplLen", len, 32);
    setProperty("AWDLTxSyncTmplSets", fSyncTmplSets, 64);
    setProperty("AWDLTxSyncTmplTLVs", tlvs);
    return kIOReturnSuccess;
}

// ioctl 149 (send now; also IO80211AWDLPeerManager::sendUnicastMI) and 225
// (auto, from updatePrimaryPayloadMI). Layout from those builders and from
// AppleBCMWLANProximityInterface::setAWDL_OOB_(AUTO_)REQUEST:
// +4 destination MAC (ff.. for broadcast MI), +12 tx offset in the AW (us,
// auto), +16 MI bitmap (auto), +20 u16 (6, or 14 for UMI on the dwell
// channel), +22 6 bytes from PeerManager ivars (inferred: our address or the
// AWDL BSSID), +40 payload length, +48 payload pointer. The payload is TLVs
// (election v2, data path state, AirDrop, arpa, service params/responses).
void AirportItlwmAWDLInterface::
recordOOB(const void *req, bool autoReq)
{
    const uint8_t *raw = (const uint8_t *)req;
    uint16_t len;
    const uint8_t *p;
    memcpy(&len, raw + 40, sizeof(len));
    memcpy(&p, raw + 48, sizeof(p));
    const uint16_t oldMILen = fMITmplLen;
    char hdr[48 * 2 + 1];
    awdlHex(raw, 48, hdr, sizeof(hdr));
    setProperty(autoReq ? "AWDLTxOOBAutoHdr" : "AWDLTxOOBHdr", hdr);
    if (autoReq) {
        uint32_t offsetUs, bitmap;
        memcpy(&offsetUs, raw + 12, sizeof(offsetUs));
        memcpy(&bitmap, raw + 16, sizeof(bitmap));
        fOOBAutoSets++;
        fMITmplLen = 0;
        if (!len)
            fMIChangedUs = 0;
        fTxMIOffsetUs = offsetUs;
        fTxMIBitmap = bitmap;
        setProperty("AWDLTxOOBAutoSets", fOOBAutoSets, 64);
        setProperty("AWDLTxMIBitmap", bitmap, 32);
        setProperty("AWDLTxMIOffsetUs", offsetUs, 32);
    } else {
        fOOBSets++;
        setProperty("AWDLTxOOBSets", fOOBSets, 64);
    }
    if (!len || len > sizeof(fMITmpl) || !awdlKernelPtr(p))
        return;
    char tlvs[200];
    awdlTLVList(p, len, tlvs, sizeof(tlvs));
    setProperty(autoReq ? "AWDLTxOOBAutoTLVs" : "AWDLTxOOBTLVs", tlvs);
    char type2Hex[1025];
    size_t type2Length = 0;
    awdlType2TLVHex(p, len, type2Hex, sizeof(type2Hex), type2Length);
    setProperty(autoReq ? "AWDLTxOOBAutoType2" : "AWDLTxOOBType2", type2Hex);
    setProperty(autoReq ? "AWDLTxOOBAutoType2Len" : "AWDLTxOOBType2Len", type2Length, 32);
    setProperty(autoReq ? "AWDLTxOOBAutoLen" : "AWDLTxOOBLen", len, 32);
    if (autoReq) {
        if (!fMIChangedUs && (oldMILen != len || memcmp(fMITmpl, p, len)))
            fMIChangedUs = hostUs();
        memcpy(fMITmpl, p, len);
        fMITmplLen = len;
        const uint64_t now = hostUs();
        if (fAWRunning && fTxTimer && now < fTxEndUs) {
            if (fMIChangedUs) {
                const uint64_t slotTime = fTxPeriodicSync ? MAX(now, fTxSlotUs) : fTxSlotUs;
                fNextMiSlotK = floorDiv(int64_t(slotTime) - fRefUs, int64_t(slotUs()));
                fTxMIRetryUs = 0;
            }
            scheduleTxTimer();
        }
    }
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_OOB_REQUEST(apple80211_awdl_oob_request *d)
{
    fCallCount++;
    if (!d || !fController || !_fCommandGate)
        return kIOReturnBadArgument;
    auto action = [](OSObject *, void *owner, void *arg, void *, void *) -> IOReturn {
        auto that = static_cast<AirportItlwmAWDLInterface *>(owner);
        const uint8_t *raw = static_cast<const uint8_t *>(arg);
        uint16_t len = 0;
        const uint8_t *payload = nullptr;
        memcpy(&len, raw + 40, sizeof(len));
        memcpy(&payload, raw + 48, sizeof(payload));
        if (len > sizeof(that->fMITmpl) || (len && !awdlKernelPtr(payload)))
            return kIOReturnBadArgument;
        if (awTimelineAllowed())
            that->recordOOB(raw, false);
        if (!awTxAllowed() || !that->fAWRunning)
            return kIOReturnNotReady;
        ieee80211com *ic = that->fController->fHalService->get80211Controller();
        if (!ic || !ic->ic_awdl_tx || !that->fTxTimer)
            return kIOReturnNotReady;
        const uint8_t *destination = raw + 4;
        const uint8_t channel = (uint8_t)ic->ic_awdl_listen_chan;
        // IO80211AWDLPeerManager still requests a directed AirDrop MI in AF mode 3.
        if (IEEE80211_IS_MULTICAST(destination)) {
            if (!channel || that->fAfTxMode == 3)
                return kIOReturnNotReady;
            const int err = that->sendAWDLFrame(true, channel, destination, payload, len);
            if (err == EAGAIN || err == EBUSY || err == ENOBUFS)
                return kIOReturnBusy;
            return err ? kIOReturnError : kIOReturnSuccess;
        }
        const uint64_t now = hostUs();
        const uint8_t observed = that->observedPeerChannel(now, destination);
        if (!channel && !observed && !that->findPeerSchedule(destination, now))
            return kIOReturnNotReady;
        PendingUnicastMI *available = nullptr;
        for (auto &request : that->fPendingUnicastMI) {
            if (request.expiresUs <= now) {
                if (!available)
                    available = &request;
            } else if (IEEE80211_ADDR_EQ(request.peer, destination)) {
                return kIOReturnBusy;
            }
        }
        if (!available)
            return kIOReturnBusy;
        IEEE80211_ADDR_COPY(available->peer, destination);
        available->channel = observed ? observed : channel;
        available->length = len;
        if (len)
            memcpy(available->payload, payload, len);
        // IO80211Family waits up to three seconds for the peer's TX status.
        available->expiresUs = now + 3000000;
        that->noteAirDropRegistration(destination, payload, len, kAirDropLocal);
        if (now < that->fTxEndUs) {
            that->fTxUnicastMIUs = MAX(now, that->fTxSlotUs);
            that->scheduleTxTimer();
        }
        return kIOReturnSuccess;
    };
    IOWorkLoop *workLoop = _fCommandGate->getWorkLoop();
    if (workLoop && workLoop->inGate())
        return action(_fCommandGate, this, d, nullptr, nullptr);
    return _fCommandGate->runAction(action, this, d);
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_OOB_AUTO_REQUEST(apple80211_awdl_oob_request *d)
{
    IOReturn gated = kIOReturnSuccess;
    if (withAWDLGate(d, &AirportItlwmAWDLInterface::setAWDL_OOB_AUTO_REQUEST, &gated))
        return gated;
    fCallCount++;
    if (!d)
        return kIOReturnBadArgument;
    recordOOB(d, true);
    return kIOReturnSuccess;
}

// +4 channel number (AppleBCMWLANProximityInterface::setAWDL_MASTER_CHANNEL).
IOReturn AirportItlwmAWDLInterface::
setAWDL_MASTER_CHANNEL(apple80211_awdl_master_channel *d)
{
    fCallCount++;
    if (!d)
        return kIOReturnBadArgument;
    memcpy(&fMasterChannel, (const uint8_t *)d + 4, sizeof(fMasterChannel));
    AWDL_LOG("channel %u", fMasterChannel);
    if (awTimelineAllowed())
        setProperty("AWDLMasterChannel", fMasterChannel, 32);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_SECONDARY_MASTER_CHANNEL(apple80211_awdl_secondary_master_channel *d)
{
    IOReturn gated = kIOReturnSuccess;
    if (withAWDLGate(d, &AirportItlwmAWDLInterface::setAWDL_SECONDARY_MASTER_CHANNEL, &gated))
        return gated;
    fCallCount++;
    memcpy(&fSecondaryMasterChannel, (const uint8_t *)d + 4, sizeof(fSecondaryMasterChannel));
    auto *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    if (fAWRunning && ic && ic->ic_awdl_iwx)
        updatePeerChannels(ic, hostUs());
    AWDL_LOG("secondary channel %u", fSecondaryMasterChannel);
    if (awTimelineAllowed())
        setProperty("AWDLSecondaryMasterChannel", fSecondaryMasterChannel, 32);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_AF_TX_MODE(apple80211_awdl_af_tx_mode *d)
{
    fCallCount++;
    memcpy(&fAfTxMode, (const uint8_t *)d + 4, sizeof(fAfTxMode));
    AWDL_LOG("mode %u", fAfTxMode);
    if (awTimelineAllowed())
        setProperty("AWDLTxAfMode", fAfTxMode, 32);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(apple80211_awdl_sync_channel_sequence *d)
{
    IOReturn gated = kIOReturnSuccess;
    if (withAWDLGate(d, &AirportItlwmAWDLInterface::setAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE, &gated))
        return gated;
    fCallCount++;
    if (!awTimelineAllowed())
        return kIOReturnSuccess;
    const uint8_t *raw = (const uint8_t *)d;
    if (raw[kChanSeqCount] < 1 || raw[kChanSeqCount] > kChanSeqMax)
        return kIOReturnBadArgument;
    memcpy(fChanSeq, raw, sizeof(fChanSeq));
    fChanSeqValid = true;
    char seq[kChanSeqMax * 4 + 1] = {};
    unsigned active5gSlots = 0;
    uint8_t plan[16] = {};
    const auto *channels = reinterpret_cast<const apple80211_channel *>(raw + kChanSeqEntries);
    auto *ic = fController ? fController->fHalService->get80211Controller() : nullptr;
    for (unsigned i = 0, n = 0; i < raw[kChanSeqCount] && n + 4 < sizeof(seq); i++) {
        const auto *c = &channels[i];
        if (!(c->flags & APPLE80211_C_FLAG_6GHZ) && c->channel <= 177) {
            if (i < nitems(plan))
                plan[i] = c->channel;
            if (c->channel == 149 || c->channel == 44 ||
                (ic && ic->ic_awdl_iwx && raw[kChanSeqCount] == ItlAWDL::kPeerSeqEntries &&
                 i % 8 < 6 && ItlAWDL::nonSocialFiveGHz(c->channel)))
                active5gSlots++;
        }
        n += snprintf(seq + n, sizeof(seq) - n, " %u", c->channel);
    }
    fHighDutyChanSeq = active5gSlots >= 4;
    AWDL_LOG("count %u enc %u step %u:%s", raw[kChanSeqCount], raw[6], raw[kChanSeqStep], seq);
    setProperty("AWDLChanSeq", seq);
    char hdr[32];
    snprintf(hdr, sizeof(hdr), "enc %u step %u dup %u fill %u", raw[6], raw[kChanSeqStep], raw[8], raw[9]);
    setProperty("AWDLChanSeqHdr", hdr);
    {
        if (ic && ic->ic_awdl_iwx && fAWRunning)
            updatePeerChannels(ic, hostUs());
        const unsigned station = ic && ic->ic_state == IEEE80211_S_RUN && ic->ic_bss &&
            ic->ic_bss->ni_chan ? ieee80211_chan2ieee(ic, ic->ic_bss->ni_chan) : 0;
        fPlanMix.note(plan, unsigned(fSecondaryMasterChannel), station, hostUs());
        if (ic)
            ic->ic_awdl_dual_plan = raw[kChanSeqCount] == ItlAWDL::kPeerSeqEntries &&
                ((fPlanMix.now.home == 44 && fPlanMix.now.second == 149) ||
                 (fPlanMix.now.home == 149 && fPlanMix.now.second == 44));
    }
    if (awDataAllowed() && awListenAllowed() && fAWRunning)
        scheduleAlignedListen(hostUs());
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(apple80211_awdl_sync_channel_sequence *d)
{
    if (!d)
        return kIOReturnBadArgument;
    if (!fChanSeqValid)
        return kIOReturnUnsupported;
    fChanSeqGets++;
    // IO80211Family reads back the programmed schedule. The host maps its active
    // slots to the available RF channel when scheduling and encoding on-air frames.
    //
    // Rewriting the 5 GHz entries to the channel we actually advertise was tried
    // in b7c30071 and does nothing: IO80211Family does read this back
    // (AWDLChanSeqGets 33 -> 53 on 2026-12-10) but never adopts it, because its
    // plan comes from configureValidAWDLChannels' country table. It still asked
    // for ch 149 818 times, ch 36 233 times and ch 6 115 times, and for ch 44
    // not once, after 182 rewritten entries. Only the call counter is kept.
    memcpy(d, fChanSeq, sizeof(fChanSeq));
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getAWDL_PRESENCE_MODE(apple80211_awdl_presence_mode *d)
{
    if (!d)
        return kIOReturnBadArgument;
    if (!awTimelineAllowed())
        return kIOReturnUnsupported;
    memset(d, 0, sizeof(*d));
    d->version = APPLE80211_VERSION;
    d->mode = presenceMode();
    return kIOReturnSuccess;
}

#pragma mark - getters without a known layout

AWDL_GET_STUB(AWDL_ELECTION_PARAMS, apple80211_awdl_election_params)
AWDL_GET_STUB(AWDL_DEVICE_CAPABILITIES, apple80211_awdl_device_capabilities)
IOReturn AirportItlwmAWDLInterface::
getAWDL_EXTENSION_STATE_MACHINE_PARAMETERS(apple80211_awdl_extension_state_machine_parameter *d)
{
    if (!d)
        return kIOReturnBadArgument;
    if (!fExtensionStateMachineParametersValid)
        return kIOReturnNotReady;
    *d = fExtensionStateMachineParameters;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getAWDL_ELECTION_ID(apple80211_awdl_election_id *d)
{
    if (!d)
        return kIOReturnBadArgument;
    if (!fElectionIdValid)
        return kIOReturnNotReady;
    *d = fElectionId;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getAWDL_ELECTION_METRIC(apple80211_awdl_election_metric *d)
{
    if (!d)
        return kIOReturnBadArgument;
    if (!fElectionMetricValid)
        return kIOReturnNotReady;
    *d = fElectionMetric;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getAWDL_ELECTION_RSSI_THRESHOLDS(apple80211_awdl_election_rssi_thresholds *d)
{
    if (!d)
        return kIOReturnBadArgument;
    if (!fElectionRssiThresholdsValid)
        return kIOReturnNotReady;
    *d = fElectionRssiThresholds;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getAWDL_MIN_RATE(apple80211_awdl_min_rate *d)
{
    if (!d)
        return kIOReturnBadArgument;
    if (!fMinRateValid)
        return kIOReturnNotReady;
    *d = fMinRate;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getAWDL_MASTER_CHANNEL(apple80211_awdl_master_channel *d)
{
    if (!d)
        return kIOReturnBadArgument;
    memset(d, 0, sizeof(*d));
    d->version = APPLE80211_VERSION;
    d->master_channel = fMasterChannel;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getAWDL_SECONDARY_MASTER_CHANNEL(apple80211_awdl_secondary_master_channel *d)
{
    if (!d)
        return kIOReturnBadArgument;
    memset(d, 0, sizeof(*d));
    d->version = APPLE80211_VERSION;
    d->secondary_master_channel = fSecondaryMasterChannel;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getAWDL_AF_TX_MODE(apple80211_awdl_af_tx_mode *d)
{
    if (!d)
        return kIOReturnBadArgument;
    memset(d, 0, sizeof(*d));
    d->version = APPLE80211_VERSION;
    memcpy(reinterpret_cast<uint8_t *>(d) + 4, &fAfTxMode, sizeof(fAfTxMode));
    return kIOReturnSuccess;
}
IOReturn AirportItlwmAWDLInterface::
getAWDL_ENCRYPTION_TYPE(apple80211_encrypt *d)
{
    if (!d)
        return kIOReturnBadArgument;
    const uint32_t ver = APPLE80211_VERSION;
    memcpy(d, &ver, sizeof(ver));
    memcpy(reinterpret_cast<uint8_t *>(d) + 4, &fEncryptionType, sizeof(fEncryptionType));
    return kIOReturnSuccess;
}
AWDL_GET_STUB(AWDL_TXCAL_PERIOD, apple80211_awdl_txcal_period)
AWDL_GET_STUB(AWDL_DEV_STATS, apple80211_awdl_dev_stats)
AWDL_GET_STUB(AWDL_DFSP_CONFIG, apple80211_awdl_dfsp_config)
AWDL_GET_STUB(AWDL_CCA, apple80211_awdl_cca)
IOReturn AirportItlwmAWDLInterface::
getAWDL_AF_SECONDARY_PAYLOAD_CAPABILITIES(apple80211_awdl_cap *d)
{
    if (!d)
        return kIOReturnBadArgument;
    d->version = APPLE80211_VERSION;
    d->cap = 0;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
getLLW_PARAMS(apple80211_llw_params *d)
{
    fCallCount++;
    if (!d)
        return kIOReturnBadArgument;
    if (!_fCommandGate)
        return kIOReturnUnsupported;
    return _fCommandGate->runAction([](OSObject *, void *owner, void *arg, void *, void *) -> IOReturn {
        auto *that = static_cast<AirportItlwmAWDLInterface *>(owner);
        auto *params = reinterpret_cast<uint8_t *>(arg);
        params[0x0b] = (that->fAwdlTrafficMask & AirportItlwmAWDLInterface::kAwdlTrafficLLWParams) != 0;
        return kIOReturnSuccess;
    }, this, d);
}

#pragma mark - AWDL setters

AWDL_SET_STUB(SSID, apple80211_ssid_data)
AWDL_SET_STUB(CHANNEL, apple80211_channel_data)
AWDL_SET_STUB(AWDL_ELECTION_PARAMS, apple80211_awdl_election_params)
IOReturn AirportItlwmAWDLInterface::
setAWDL_EXTENSION_STATE_MACHINE_PARAMETERS(apple80211_awdl_extension_state_machine_parameter *d)
{
    fCallCount++;
    if (!d || d->version > APPLE80211_VERSION)
        return kIOReturnBadArgument;
    fExtensionStateMachineParameters = *d;
    fExtensionStateMachineParameters.version = APPLE80211_VERSION;
    fExtensionStateMachineParametersValid = true;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_ELECTION_ID(apple80211_awdl_election_id *d)
{
    fCallCount++;
    if (!d || d->version > APPLE80211_VERSION)
        return kIOReturnBadArgument;
    fElectionId = *d;
    fElectionId.version = APPLE80211_VERSION;
    fElectionIdValid = true;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_ELECTION_METRIC(apple80211_awdl_election_metric *d)
{
    fCallCount++;
    if (!d || d->version > APPLE80211_VERSION)
        return kIOReturnBadArgument;
    fElectionMetric = *d;
    fElectionMetric.version = APPLE80211_VERSION;
    fElectionMetricValid = true;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_ELECTION_RSSI_THRESHOLDS(apple80211_awdl_election_rssi_thresholds *d)
{
    fCallCount++;
    if (!d || d->version > APPLE80211_VERSION)
        return kIOReturnBadArgument;
    fElectionRssiThresholds = *d;
    fElectionRssiThresholds.version = APPLE80211_VERSION;
    fElectionRssiThresholdsValid = true;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
setAwdlTrafficReason(uint8_t reason, bool active)
{
    ieee80211com *ic = fController->fHalService->get80211Controller();
    if (!ic || !ic->ic_awdl_set_low_latency)
        return kIOReturnUnsupported;
    const uint8_t previous = fAwdlTrafficMask;
    const bool previousLowLatency = previous != 0;
    if (active)
        fAwdlTrafficMask |= reason;
    else
        fAwdlTrafficMask &= static_cast<uint8_t>(~reason);
    const bool lowLatency = fAwdlTrafficMask != 0;
    if (lowLatency == previousLowLatency && reason != kAwdlTrafficTransfer)
        return kIOReturnSuccess;
    int err = ic->ic_awdl_set_low_latency(ic, lowLatency);
    if (err) {
        // The transfer bit tracks host backpressure, even if the optional
        // firmware latency hint failed or a stop arrived during the command.
        if (reason != kAwdlTrafficTransfer)
            fAwdlTrafficMask = previous;
        return kIOReturnError;
    }
    setProperty("AWDLLowLatencyActive", lowLatency);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_PEER_TRAFFIC_REGISTRATION(apple80211_awdl_peer_traffic_registration *d)
{
    IOReturn gated = kIOReturnSuccess;
    if (withAWDLGate(d, &AirportItlwmAWDLInterface::setAWDL_PEER_TRAFFIC_REGISTRATION, &gated))
        return gated;
    fCallCount++;
    if (!d->name_len || d->name_len > sizeof(d->name))
        return kIOReturnBadArgument;
    if (!fController || !_fCommandGate)
        return kIOReturnUnsupported;

    const auto matches = [d](const char *name) {
        const auto n = strlen(name);
        return (d->name_len == n || (d->name_len == n + 1 && !d->name[n])) && !memcmp(d->name, name, n);
    };
    auto *ic = fController->fHalService->get80211Controller();
    const bool native = ic && ic->ic_awdl_iwx;
    const bool discovery = matches("wifid-assisted-discovery");
    if (native && d->name_len > 0x80)
        return kIOReturnBadArgument;
    const auto service = ItlAWDL::realTimeService(d->name, d->name_len);
    const bool sidecar = native ? service == ItlAWDL::RealTimeService::Sidecar : matches("sidecar");
    const uint8_t reason = discovery ? kAwdlTrafficAirDrop : sidecar ? kAwdlTrafficSidecar : kAwdlTrafficRTG;
    bool active = d->active != 0;
    auto peers = fRealTimePeers;
    if (!discovery && native) {
        using Registration = apple80211_awdl_peer_traffic_registration;
        static_assert(__builtin_offsetof(Registration, addr) == 4 &&
            __builtin_offsetof(Registration, name_len) == 12 && __builtin_offsetof(Registration, name) == 16 &&
            __builtin_offsetof(Registration, active) == 0xa8, "AWDL traffic registration layout");
        if (service == ItlAWDL::RealTimeService::None)
            return kIOReturnSuccess;
        // The first six bytes of the addr field contain an inline MAC, not a pointer.
        const auto *address = reinterpret_cast<const uint8_t *>(d) + __builtin_offsetof(Registration, addr);
        if (!peers.apply(address, service, active))
            return kIOReturnBadArgument;
        active = peers.count(sidecar) != 0;
    } else if (!discovery && !sidecar && !matches("MPRemoteCamera")) {
        return kIOReturnSuccess;
    }
    const bool startingDiscovery = discovery && active && !(fAwdlTrafficMask & kAwdlTrafficAirDrop);
    const IOReturn err = setAwdlTrafficReason(reason, active);
    if (err != kIOReturnSuccess)
        return err;
    if (startingDiscovery && fAWRunning) {
        const uint64_t now = hostUs();
        for (const auto &peer : fPeers)
            if (peerScheduleFresh(peer, now))
                refreshNeighbor(peer.mac.octet);
    }
    if (native && !discovery) {
        fRealTimePeers = peers;
        const unsigned count = peers.count(false) + peers.count(true);
        setProperty("AWDLRealtimeSessions", count, 32);
        if (fAWRunning)
            updatePeerChannels(ic, hostUs());
    }
    setProperty(discovery ? "AWDLDiscoveryActive" : sidecar ? "AWDLSidecarActive" : "AWDLRtgActive", active);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_MIN_RATE(apple80211_awdl_min_rate *d)
{
    fCallCount++;
    if (!d || d->version > APPLE80211_VERSION)
        return kIOReturnBadArgument;
    fMinRate = *d;
    fMinRate.version = APPLE80211_VERSION;
    fMinRateValid = true;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmAWDLInterface::
setAWDL_ENCRYPTION_KEYS(apple80211_key *d)
{
    fCallCount++;
    if (!d || !fController || !awDataAllowed())
        return kIOReturnBadArgument;
    ieee80211com *ic = fController->fHalService->get80211Controller();
    if (!ic || !ic->ic_awdl_key || !_fCommandGate)
        return kIOReturnUnsupported;
    const bool remove = d->key_cipher_type == APPLE80211_CIPHER_NONE;
    if (!remove && (d->key_cipher_type != APPLE80211_CIPHER_AES_CCM || d->key_len != 16 ||
        d->key_index >= 4 || d->key_rsc_len > APPLE80211_RSC_LEN))
        return kIOReturnUnsupported;
    return _fCommandGate->runAction([](OSObject *, void *owner, void *arg, void *, void *) -> IOReturn {
        auto that = static_cast<AirportItlwmAWDLInterface *>(owner);
        auto *key = static_cast<apple80211_key *>(arg);
        ieee80211com *ic = that->fController->fHalService->get80211Controller();
        uint32_t flags = 0;
        if (key->key_flags & APPLE80211_KEY_FLAG_MULTICAST)
            flags |= IEEE80211_AWDL_KEY_GROUP;
        if (key->key_flags & APPLE80211_KEY_FLAG_TX)
            flags |= IEEE80211_AWDL_KEY_TX;
        if (key->key_flags & APPLE80211_KEY_FLAG_RX)
            flags |= IEEE80211_AWDL_KEY_RX;
        uint64_t rsc = key->key_rsc_len >= 6 ? LE_READ_6(key->key_rsc) : 0;
        int err = ic->ic_awdl_key(ic, key->key_ea.octet, (uint8_t)key->key_index,
            key->key, (uint8_t)key->key_len, flags, rsc,
            key->key_cipher_type == APPLE80211_CIPHER_NONE);
        return err ? kIOReturnError : kIOReturnSuccess;
    }, this, d);
}
IOReturn AirportItlwmAWDLInterface::
setAWDL_ENCRYPTION_TYPE(apple80211_encrypt *d)
{
    fCallCount++;
    if (!d || !fController || !_fCommandGate)
        return kIOReturnBadArgument;
    uint32_t type = 0;
    memcpy(&type, reinterpret_cast<const uint8_t *>(d) + 4, sizeof(type));
    if (type != APPLE80211_CIPHER_NONE && type != APPLE80211_CIPHER_AES_CCM)
        return kIOReturnUnsupported;
    return _fCommandGate->runAction([](OSObject *, void *owner, void *value, void *, void *) -> IOReturn {
        auto that = static_cast<AirportItlwmAWDLInterface *>(owner);
        ieee80211com *ic = that->fController->fHalService->get80211Controller();
        if (!ic || !ic->ic_awdl_set_encryption)
            return kIOReturnUnsupported;
        uint32_t type = (uint32_t)(uintptr_t)value;
        int err = ic->ic_awdl_set_encryption(ic, type);
        if (err)
            return kIOReturnError;
        that->fEncryptionType = type;
        return kIOReturnSuccess;
    }, this, (void *)(uintptr_t)type);
}
AWDL_SET_STUB(AWDL_TXCAL_PERIOD, apple80211_awdl_txcal_period)
IOReturn AirportItlwmAWDLInterface::
setAWDL_AWDL_ADVERTISERS(awdl_peer_advert_add *d)
{
    IOReturn gated = kIOReturnSuccess;
    if (withAWDLGate(d, &AirportItlwmAWDLInterface::setAWDL_AWDL_ADVERTISERS, &gated))
        return gated;
    fCallCount++;
    if (!awTimelineAllowed())
        return kIOReturnSuccess;
    /*
     * IO80211AWDLElectionParameters names the elected root and this ioctl
     * carries the parent whose synchronization frames relay that clock.
     * Its fixed address slot is +0x26 (25G229 programChipWithNewMaster).
     */
    const uint8_t *raw = reinterpret_cast<const uint8_t *>(d);
    static const ether_addr zero = {};
    ether_addr parent;
    memcpy(&parent, raw + 0x26, sizeof(parent));
    const ether_addr previousParent = fSyncParent;
    if ((parent.octet[0] & 1) || IEEE80211_ADDR_EQ(&parent, &zero))
        memset(&fSyncParent, 0, sizeof(fSyncParent));
    else
        fSyncParent = parent;
    if (fAWRunning && !isSyncMaster() && !IEEE80211_ADDR_EQ(&previousParent, &fSyncParent)) {
        // A relay can change without a new root election. Use the same deferred
        // clock handoff as setAWDL_SYNC_STATE, even if that ioctl never follows.
        fAwaitingMasterSync = true;
        fMasterResyncPending = true;
        fAWTimer->setTimeoutUS(1);
    }
    char parentText[18], rootText[18], value[64];
    snprintf(parentText, sizeof(parentText), "%s", ether_sprintf(fSyncParent.octet));
    snprintf(rootText, sizeof(rootText), "%s", ether_sprintf(fSyncMaster.octet));
    snprintf(value, sizeof(value), "%s root %s", parentText, rootText);
    setProperty("AWDLAdvertisers", value);
    return kIOReturnSuccess;
}
AWDL_SET_STUB(AWDL_DFSP_CONFIG, apple80211_awdl_dfsp_config)
AWDL_SET_STUB(AWDL_DFSP_UCSA_CONFIG, apple80211_awdl_dfsp_ucsa_config)
IOReturn AirportItlwmAWDLInterface::
setCOMPANION_SKYWALK_IF_CREATE(apple80211_companion_skywalk_if_create *data)
{
#ifndef AIRPORT_WCL
    // llw0 is created only on the WCL targets; Sonoma has no companion path yet.
    (void)data;
    return kIOReturnUnsupported;
#else
    if (!data)
        return kIOReturnBadArgument;
    AirportItlwm *controller = OSDynamicCast(AirportItlwm, getController());
    if (!controller)
        return kIOReturnNotReady;
    // The native request owns the companion interface's lifetime.
    if (!itlAWDLLlwFlag()) {
        controller->setProperty("AWDLLlwStatus", "off (AWDL disabled)");
        return kIOReturnSuccess;
    }
    uint8_t *request = reinterpret_cast<uint8_t *>(data);
    if (!_fCommandGate)
        return kIOReturnNotReady;
    return _fCommandGate->runAction([](OSObject *, void *owner, void *arg, void *, void *) -> IOReturn {
        auto *driver = static_cast<AirportItlwm *>(owner);
        auto *request = static_cast<uint8_t *>(arg);
        uint32_t operation;
        memcpy(&operation, request + 4, sizeof(operation));
        if (operation == 0) {
            if (driver->fLLWBsdIf && !driver->fLLWBsdIf->bsdRegistrationComplete())
                return kIOReturnBusy;
            return driver->destroyLowLatencyInterface();
        }
        if (operation != 1)
            return kIOReturnSuccess;
        return driver->createLowLatencyInterface(reinterpret_cast<char *>(request + 8));
    }, controller, request);
#endif
}
AWDL_SET_STUB(AWDL_OOB_SEC_PAYLOAD_REQUEST, apple80211_awdl_af_sec_payload_request)
IOReturn AirportItlwmAWDLInterface::
setLLW_PARAMS(apple80211_llw_params *d)
{
    fCallCount++;
    if (!d)
        return kIOReturnBadArgument;
    if (!fController || !_fCommandGate)
        return kIOReturnUnsupported;
    return _fCommandGate->runAction([](OSObject *, void *owner, void *arg, void *, void *) -> IOReturn {
        auto *that = static_cast<AirportItlwmAWDLInterface *>(owner);
        const auto *params = reinterpret_cast<const uint8_t *>(arg);
        // Apple CoreMac LLW_PARAMS stores its enable flag at byte offset 0x0b.
        return that->setAwdlTrafficReason(kAwdlTrafficLLWParams, params[0x0b] != 0);
    }, this, d);
}
AWDL_SET_STUB(TX_RATE, apple80211_tx_rate)
AWDL_SET_STUB(P2P_COEX_PROTECTION, apple80211_p2p_coex_protection)
AWDL_SET_STUB(PSF_DWELL, apple80211_awdl_psf_dwell_params)
#if !(__IO80211_TARGET == __MAC_14_4 || __IO80211_TARGET == __MAC_14_0)
AWDL_SET_STUB(AWDL_CONFIG, apple80211_awdl_config_request)
#endif
AWDL_SET_STUB(AWDL_RTG_PEER_STATS_CONFIG, apple80211_rtg_peer_stats_cfg)

#endif /* ITL_AWDL_TARGET */
