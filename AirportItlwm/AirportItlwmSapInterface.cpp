//
//  AirportItlwmSapInterface.cpp
//  AirportItlwm
//

#include "AirportItlwmV2.hpp"
#include "AirportItlwmSapInterface.hpp"
#include "AirportItlwmAWDLPlane.hpp"

#if __IO80211_TARGET >= __MAC_26_0
#include <HAL/ItlSapChannel.hpp>

#include <net80211/ieee80211_node.h>

struct apple80211_sta_ie_data {
    uint32_t version;
    ether_addr address;
    uint16_t reserved;
    uint32_t ie_len;
    uint8_t ie[1024];
};

struct apple80211_sta_stats_data {
    uint32_t version;
    ether_addr address;
    uint16_t reserved;
    uint64_t txBytes;
    uint64_t rxBytes;
    uint64_t txPackets;
};

struct apple80211_softap_params {
    uint32_t version;
    uint32_t channel;
    uint32_t flags;
    uint32_t bandwidth;
    uint32_t reserved;
    uint16_t beaconInterval;
    uint8_t powerState;
    uint8_t hidden;
    uint32_t maxStations;
};

struct apple80211_softap_stats {
    uint32_t version;
    uint32_t activeClients;
    uint64_t inputPackets;
    uint64_t inputBytes;
    uint64_t outputPackets;
    uint64_t outputBytes;
    uint32_t txErrors;
    uint32_t rxErrors;
    uint32_t txDropped;
    uint32_t associated;
    uint32_t refused;
    uint32_t deauthenticated;
    uint32_t rtsSuccess;
    uint32_t retries;
    uint32_t channel;
    uint32_t flags;
    uint32_t reserved[2];
};

struct apple80211_softap_csa_params {
    uint32_t version;
    apple80211_channel channel;
    uint8_t blockToken;
    uint8_t reserved[3];
    uint16_t count;
    uint16_t reserved2;
};

struct apple80211_softap_wifi_network_info {
    uint16_t identifier;
    uint8_t networkType;
    uint8_t ssidLength;
    uint8_t ssid[32];
};

struct apple80211_softap_extended_capabilities_info {
    uint8_t bytes[18];
};

struct apple80211_rsn_conf_data {
    uint8_t bytes[164];
};

struct apple80211_mis_max_sta {
    uint32_t maxStations;
};

static_assert(sizeof(apple80211_sta_ie_data) == 0x410,
    "Tahoe STA IE ABI");
static_assert(sizeof(apple80211_sta_stats_data) == 0x28,
    "Tahoe STA stats ABI");
static_assert(sizeof(apple80211_softap_params) == 0x1c,
    "Tahoe SoftAP params ABI");
static_assert(sizeof(apple80211_softap_stats) == 0x58,
    "Tahoe SoftAP stats ABI");
static_assert(sizeof(apple80211_softap_csa_params) == 0x18,
    "Tahoe SoftAP CSA ABI");
static_assert(sizeof(apple80211_softap_wifi_network_info) == 0x24,
    "Tahoe Wi-Fi network info ABI");
static_assert(sizeof(apple80211_softap_extended_capabilities_info) == 0x12,
    "Tahoe extended capabilities ABI");
static_assert(sizeof(apple80211_rsn_conf_data) == 0xa4,
    "Tahoe RSN config ABI");

struct apple80211_host_ap_mode_hidden_t {
    uint32_t version;
    uint32_t hidden;
};

struct apple80211_sta_authorize_data {
    uint32_t version;
    uint32_t authorized;
    ether_addr address;
};

struct apple80211_sta_disassoc_data {
    uint32_t version;
    uint32_t reason;
    ether_addr address;
};

OSDefineMetaClassAndStructors(AirportItlwmSapInterface, IO80211SapProtocol);

namespace {

constexpr uint32_t kSapRole = APPLE80211_VIF_SOFT_AP;

bool
stationVisible(const struct ieee80211_node *ni)
{
    return ni && ni->ni_associd && ni->ni_state == IEEE80211_STA_ASSOC;
}

bool
stationHasAddress(const struct ieee80211_node *ni, const uint8_t *address)
{
    return ni && address &&
        (IEEE80211_ADDR_EQ(ni->ni_macaddr, address) ||
         (ni->ni_mld_valid && IEEE80211_ADDR_EQ(ni->ni_mld_addr, address)));
}

size_t
validIeLength(const uint8_t *bytes, size_t capacity)
{
    if (!bytes || capacity < 2)
        return 0;
    const size_t length = 2 + bytes[1];
    return length <= capacity ? length : 0;
}

}

AirportItlwmSapInterface *
AirportItlwmSapInterface::withController(AirportItlwm *controller, ether_addr *mac)
{
    if (!controller || !mac)
        return nullptr;
    auto *interface = new AirportItlwmSapInterface;
    if (!interface)
        return nullptr;
    if (!interface->init(controller, mac, kSapRole, "ap")) {
        interface->release();
        return nullptr;
    }
    interface->fController = controller;
    return interface;
}

bool
AirportItlwmSapInterface::init(IO80211Controller *controller, ether_addr *mac,
                               unsigned int role, const char *prefix)
{
    if (!IO80211SapProtocol::init(controller, mac, role, prefix))
        return false;
    fController = nullptr;
    fPlane = nullptr;
    fStack = nullptr;
    memcpy(&fMac, mac, sizeof(fMac));
    memset(fSsid, 0, sizeof(fSsid));
    fSsidLength = 0;
    fChannel = 0;
    fBandwidth = 20;
    fAuthUpper = 0;
    fBeaconInterval = 100;
    fMaxPeers = 8;
    fIeLength = 0;
    memset(fIe, 0, sizeof(fIe));
    memset(fCredential, 0, sizeof(fCredential));
    fCredentialLength = 0;
    fKeyCipher = 0;
    fKeyFlags = 0;
    fKeyIndex = 0;
    memset(fMulticast, 0, sizeof(fMulticast));
    fMulticastCount = 0;
    fSecurity = ItlSapSecurityMode::Open;
    fAllMulticast = false;
    fHidden = false;
    fActive = false;
    fResumeAfterPowerOff = false;
    fPlaneStarted = false;
    return true;
}

bool
AirportItlwmSapInterface::start(IOService *provider)
{
    return IO80211SapProtocol::start(provider);
}

bool
AirportItlwmSapInterface::beginDataPlane()
{
    if (fPlaneStarted)
        return true;
    if (!fController)
        return false;
    if (!fPlane) {
        fPlane = new AirportItlwmAWDLPlane;
        if (!fPlane)
            return false;
    }
    // Upstream AppleBCMWLANCore::setVIRTUAL_IF_CREATE registers SoftAP as
    // prefix "ap", unit 1 ("ap1") with standard Ethernet MTU 1500.
    fPlaneStarted = fPlane->startAs(this,
        static_cast<IOSkywalkEthernetInterface *>(this),
        fController->getWorkLoop(), fMac.octet, "ap", transmitFrame, this,
        nullptr, 1, 1500);
    setProperty("SoftAPPlane", fPlane->reason());
    if (!fPlaneStarted) {
        setProperty("SoftAPPlaneError", fPlane->reason());
        return false;
    }
    setProperty("SoftAPUnit", 1, 32);
    setProperty("SoftAPMtu", 1500, 32);
    return true;
}

void
AirportItlwmSapInterface::endDataPlane()
{
    if (fPlane) {
        fPlane->stop();
        delete fPlane;
        fPlane = nullptr;
    }
    fPlaneStarted = false;
}

void
AirportItlwmSapInterface::stop(IOService *provider)
{
    stopHostAP();
    explicit_bzero(fCredential, sizeof(fCredential));
    fCredentialLength = 0;
    endDataPlane();
    IO80211SapProtocol::stop(provider);
}

void
AirportItlwmSapInterface::free()
{
    explicit_bzero(fCredential, sizeof(fCredential));
    fCredentialLength = 0;
    if (fPlane) {
        fPlane->stop();
        delete fPlane;
        fPlane = nullptr;
    }
    IO80211SapProtocol::free();
}

#pragma mark - control plane and state machine

template <typename Fn>
IOReturn
AirportItlwmSapInterface::withGate(Fn &&fn)
{
    IOCommandGate *gate = fController ? fController->getCommandGate() : nullptr;
    IOWorkLoop *loop = gate ? gate->getWorkLoop() : nullptr;
    if (!gate || (loop && loop->inGate()))
        return fn();
    return gate->runAction(
        [](OSObject *, void *ctx, void *, void *, void *) -> IOReturn {
            return (*static_cast<Fn *>(ctx))();
        }, &fn);
}

IOReturn
AirportItlwmSapInterface::startHostAP(apple80211_network_data *data)
{
    if (fActive)
        return kIOReturnSuccess;
    if (!data || !data->nd_ssid_len || data->nd_ssid_len > sizeof(fSsid) ||
        !ItlSapValidRequest(data->nd_channel))
        return kIOReturnBadArgument;
    const uint32_t authUpper = data->nd_auth_upper;
    const bool wpa3Requested = authUpper &
        (APPLE80211_AUTHTYPE_WPA3_SAE | APPLE80211_AUTHTYPE_WPA3_FT_SAE);
    const bool explicitWpa2 = authUpper &
        (APPLE80211_AUTHTYPE_WPA2 | APPLE80211_AUTHTYPE_WPA2_PSK);
    const bool credentialPresent = data->nd_key.key_len != 0;
    const bool wpa2Requested = explicitWpa2 ||
        (!wpa3Requested && credentialPresent);
    constexpr size_t storage = offsetof(apple80211_key, key_rsc_len) - offsetof(apple80211_key, key);
    static_assert(storage <= sizeof(fCredential), "Native AP credential storage");
    if (data->nd_key.key_len > storage)
        return kIOReturnBadArgument;
    if (authUpper && !wpa3Requested && !explicitWpa2)
        return kIOReturnUnsupported;
    const auto security = ItlSapSelectSecurity(wpa2Requested, wpa3Requested);
    IOReturn result = fController->startSoftAP(this, data, security);
    if (result != kIOReturnSuccess)
        return result;

    fSsidLength = data->nd_ssid_len;
    memcpy(fSsid, data->nd_ssid, fSsidLength);
    fAuthUpper = authUpper;
    fCredentialLength = data->nd_key.key_len;
    explicit_bzero(fCredential, sizeof(fCredential));
    const auto *credential = reinterpret_cast<const uint8_t *>(&data->nd_key) + offsetof(apple80211_key, key);
    memcpy(fCredential, credential, fCredentialLength);
    fKeyCipher = data->nd_key.key_cipher_type;
    fKeyFlags = data->nd_key.key_flags;
    fKeyIndex = data->nd_key.key_index;
    fSecurity = security;
    fStack = fController->getSoftAPController();
    refreshChannel();
    fActive = true;
    const char *securityName = fSecurity == ItlSapSecurityMode::Wpa3Sae ?
        "WPA3_SAE" : fSecurity == ItlSapSecurityMode::Wpa3Transition ?
        "WPA2_WPA3_TRANSITION" : fSecurity == ItlSapSecurityMode::Wpa2Psk ?
        "WPA2_PSK" : "OPEN";
    setProperty("SoftAPSecurity", securityName);
    setProperty("SoftAPChecksumOffload", "disabled");
    if (!applyMulticastFilter()) {
        stopHostAP();
        explicit_bzero(fCredential, sizeof(fCredential));
        fCredentialLength = 0;
        return kIOReturnError;
    }
    notifyLink(true);
    return kIOReturnSuccess;
}

void
AirportItlwmSapInterface::suspendForPowerOff()
{
    fResumeAfterPowerOff = fActive;
    if (fActive)
        stopHostAP();
}

void
AirportItlwmSapInterface::resumeAfterPowerOff()
{
    if (!fResumeAfterPowerOff || !fController)
        return;
    fResumeAfterPowerOff = false;

    apple80211_network_data network = {};
    network.version = APPLE80211_VERSION;
    network.nd_mode = APPLE80211_AP_MODE_INFRA;
    network.nd_auth_upper = fSecurity == ItlSapSecurityMode::Wpa2Psk ?
        APPLE80211_AUTHTYPE_WPA2_PSK :
        fSecurity == ItlSapSecurityMode::Wpa3Sae ?
        APPLE80211_AUTHTYPE_WPA3_SAE :
        fSecurity == ItlSapSecurityMode::Wpa3Transition ?
        APPLE80211_AUTHTYPE_WPA2_PSK | APPLE80211_AUTHTYPE_WPA3_SAE : 0;
    network.nd_channel.version = APPLE80211_VERSION;
    network.nd_channel.channel = fChannel;
    network.nd_channel.flags = fChannel <= 14 ? APPLE80211_C_FLAG_2GHZ :
        APPLE80211_C_FLAG_5GHZ;
    network.nd_channel.flags |= fBandwidth >= 160 ?
        APPLE80211_C_FLAG_160MHZ : fBandwidth >= 80 ?
        APPLE80211_C_FLAG_80MHZ : fBandwidth >= 40 ?
        APPLE80211_C_FLAG_40MHZ : APPLE80211_C_FLAG_20MHZ;
    network.nd_ssid_len = fSsidLength;
    memcpy(network.nd_ssid, fSsid, fSsidLength);
    network.nd_key.version = APPLE80211_VERSION;
    network.nd_key.key_cipher_type = fKeyCipher ?: APPLE80211_CIPHER_AES_CCM;
    network.nd_key.key_flags = fKeyFlags;
    network.nd_key.key_index = fKeyIndex;
    if (fSecurity != ItlSapSecurityMode::Open && fCredentialLength) {
        network.nd_key.key_len = fCredentialLength;
        memcpy(reinterpret_cast<uint8_t *>(&network.nd_key) + offsetof(apple80211_key, key),
            fCredential, fCredentialLength);
    }

    const IOReturn result = startHostAP(&network);
    explicit_bzero(&network.nd_key, sizeof(network.nd_key));
    setProperty("SoftAPResumeAfterWake", result);
}

void
AirportItlwmSapInterface::stopHostAP()
{
    if (!fActive)
        return;
    IOReturn ret = fController->stopSoftAP();
    if (ret != kIOReturnSuccess)
        XYLogE("%s: stopSoftAP failed=0x%x\n", __FUNCTION__, ret);
}

void
AirportItlwmSapInterface::notifyLink(bool up)
{
    if (!up) {
        fActive = false;
        fStack = nullptr;
        if (!fResumeAfterPowerOff) {
            explicit_bzero(fCredential, sizeof(fCredential));
            fCredentialLength = 0;
        }
    }
    setProperty("SoftAPState", up ? "RUN" : "STOPPED");
    setLinkState(up ? kIO80211NetworkLinkUp : kIO80211NetworkLinkDown, 0);
    if (fPlane)
        fPlane->setLink(up);
    postMessage(APPLE80211_M_LINK_CHANGED, nullptr, 0, false);
}

bool
AirportItlwmSapInterface::applyMulticastFilter()
{
    if (!fActive || !fController)
        return false;
    const ether_addr *addresses = fAllMulticast ? nullptr : fMulticast;
    const uint32_t count = fAllMulticast ? 0 : fMulticastCount;
    const IOReturn result = fController->configureSoftAPMulticast(addresses,
        count, fAllMulticast);
    setProperty("SoftAPMulticastAll", fAllMulticast);
    setProperty("SoftAPMulticastCount", count, 32);
    setProperty("SoftAPMulticastError", result != kIOReturnSuccess, 32);
    return result == kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::disconnectSoftAPStation(
    apple80211_sta_disassoc_data *data, uint8_t subtype, uint16_t defaultReason)
{
    if (!data)
        return kIOReturnBadArgument;
    return withGate([&]() -> IOReturn {
        if (!fStack)
            return kIOReturnBadArgument;
        const uint16_t reason = data->reason ? data->reason : defaultReason;
        struct ieee80211_node *ni = ieee80211_find_node(fStack, data->address.octet);
        if (ni) {
            IEEE80211_SEND_MGMT(fStack, ni, subtype, reason);
            ieee80211_node_leave(fStack, ni);
        }
        return fController->removeSoftAPStation(data->address.octet, reason);
    });
}

IOReturn
AirportItlwmSapInterface::applySoftAPBeaconIe(const ItlSapIeUpdate &update)
{
    if (update.length > sizeof(fIe))
        return kIOReturnBadArgument;
    fIeLength = update.length;
    memcpy(fIe, update.bytes, update.length);
    return fActive ? fController->configureSoftAP(ItlSapSetBeaconIe, &update) :
        kIOReturnSuccess;
}

#pragma mark - TX/RX data path

bool
AirportItlwmSapInterface::bridgeEthernet(mbuf_t m, bool &handled,
                                         bool &multicast)
{
    handled = false;
    multicast = false;
    if (!fActive || !fStack || !m ||
        mbuf_pkthdr_len(m) < sizeof(ether_header))
        return false;

    ether_header ether = {};
    if (mbuf_copydata(m, 0, sizeof(ether), &ether) != 0)
        return false;

    struct ieee80211_node *source =
        ieee80211_find_node(fStack, ether.ether_shost);
    if (!stationVisible(source))
        return false;

    multicast = (ether.ether_dhost[0] & 1) != 0;
    handled = true;
    if (multicast) {
        bool peerPresent = false;
        struct ieee80211_node *ni;
        RB_FOREACH(ni, ieee80211_tree, &fStack->ic_tree) {
            if (stationVisible(ni) && ni != source &&
                !stationHasAddress(ni, ether.ether_shost)) {
                peerPresent = true;
                break;
            }
        }
        if (!peerPresent) {
            handled = false;
            return false;
        }
    } else {
        struct ieee80211_node *target =
            ieee80211_find_node(fStack, ether.ether_dhost);
        if (!stationVisible(target) || target == source ||
            stationHasAddress(source, ether.ether_dhost)) {
            handled = false;
            return false;
        }
    }

    if (!multicast)
        return fController->transmitSoftAP(m) == kIOReturnSuccess;

    mbuf_t copy = nullptr;
    if (mbuf_copym(m, 0, MBUF_COPYALL, MBUF_DONTWAIT, &copy) != 0 || !copy)
        return false;
    return fController->transmitSoftAP(copy) == kIOReturnSuccess;
}

bool
AirportItlwmSapInterface::receiveEthernet(mbuf_t m)
{
    bool handled = false;
    bool multicast = false;
    const bool forwarded = bridgeEthernet(m, handled, multicast);
    if (handled && !multicast)
        return forwarded;

    if (!fPlane) {
        if (fStack && IC2IFP(fStack)->netStat)
            IC2IFP(fStack)->netStat->inputErrors++;
#ifdef DEBUG
        XYLog("%s: fPlane is null, dropping Ethernet packet\n", __FUNCTION__);
#endif
        mbuf_freem(m);
        return false;
    }
    const bool delivered = fPlane->deliverRx(m);
    if (!delivered) {
        if (fStack && IC2IFP(fStack)->netStat)
            IC2IFP(fStack)->netStat->inputErrors++;
#ifdef DEBUG
        XYLog("%s: deliverRx failed\n", __FUNCTION__);
#endif
    }
    mbuf_freem(m);
    return delivered;
}

bool
AirportItlwmSapInterface::transmitFrame(OSObject *context,
                                        const uint8_t *frame, size_t length)
{
    auto *self = OSDynamicCast(AirportItlwmSapInterface, context);
    if (!self || !self->fActive || !frame || length < sizeof(ether_header) ||
        length > AirportItlwmAWDLPlane::kTxFrameMax) {
        XYLogE("SoftAP transmitFrame rejected active=%d len=%zu\n",
            self ? self->fActive : 0, length);
        return false;
    }
    mbuf_t m = nullptr;
    unsigned maxChunks = 1;
    if (mbuf_allocpacket(MBUF_DONTWAIT, length, &maxChunks, &m) != 0 || !m) {
        XYLogE("SoftAP transmitFrame mbuf_allocpacket failed len=%zu\n", length);
        return false;
    }
    if (mbuf_copyback(m, 0, length, frame, MBUF_DONTWAIT) != 0) {
        XYLogE("SoftAP transmitFrame mbuf_copyback failed len=%zu\n", length);
        mbuf_freem(m);
        return false;
    }
    const IOReturn txRet = self->fController->transmitSoftAP(m);
    if (txRet != kIOReturnSuccess) {
        XYLogE("SoftAP transmitFrame transmitSoftAP failed ret=0x%x\n", txRet);
        return false;
    }
    return true;
}

#pragma mark - system interface callbacks

IOReturn
AirportItlwmSapInterface::setMacAddress(ether_addr &address)
{
    if (address.octet[0] & 1)
        return kIOReturnBadArgument;
    memcpy(&fMac, &address, sizeof(fMac));
    if (fStack)
        memcpy(fStack->ic_myaddr, fMac.octet, sizeof(fMac.octet));
    return kIOReturnSuccess;
}

UInt
AirportItlwmSapInterface::getHardwareAssists()
{
    // The Skywalk copy path carries completed Ethernet frames. Keep TCP/IP
    // checksum generation in the host stack.
    return 0;
}

bool
AirportItlwmSapInterface::setMulticastAddresses(ether_addr const *addresses,
                                                unsigned int count)
{
    if (count && !addresses)
        return false;
    if (count > nitems(fMulticast))
        count = nitems(fMulticast);
    fAllMulticast = false;
    fMulticastCount = count;
    if (count)
        memcpy(fMulticast, addresses, count * sizeof(fMulticast[0]));
    return !fActive || applyMulticastFilter();
}

void
AirportItlwmSapInterface::setAllMulticastModeEnable(bool enabled)
{
    fAllMulticast = enabled;
    if (fActive)
        applyMulticastFilter();
}

IOReturn
AirportItlwmSapInterface::getSSID(apple80211_ssid_data *data)
{
    if (!data)
        return kIOReturnBadArgument;
    memset(data, 0, sizeof(*data));
    data->version = APPLE80211_VERSION;
    data->ssid_len = fSsidLength;
    memcpy(data->ssid_bytes, fSsid, fSsidLength);
    return kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::getCHANNEL(apple80211_channel_data *data)
{
    if (!data)
        return kIOReturnBadArgument;
    memset(data, 0, sizeof(*data));
    data->version = APPLE80211_VERSION;
    data->channel.version = APPLE80211_VERSION;
    data->channel.channel = fChannel;
    data->channel.flags = fChannel <= 14 ? APPLE80211_C_FLAG_2GHZ :
        APPLE80211_C_FLAG_5GHZ;
    data->channel.flags |= fBandwidth >= 160 ? APPLE80211_C_FLAG_160MHZ :
        fBandwidth >= 80 ? APPLE80211_C_FLAG_80MHZ :
        fBandwidth >= 40 ? APPLE80211_C_FLAG_40MHZ :
        APPLE80211_C_FLAG_20MHZ;
    return kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::getSTATE(apple80211_state_data *data)
{
    if (!data)
        return kIOReturnBadArgument;
    data->version = APPLE80211_VERSION;
    data->state = !fActive ? APPLE80211_S_INIT :
        fStack && fStack->ic_state == IEEE80211_S_RUN ?
            APPLE80211_S_RUN : APPLE80211_S_SCAN;
    return kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::getOP_MODE(apple80211_opmode_data *data)
{
    if (!data)
        return kIOReturnBadArgument;
    data->version = APPLE80211_VERSION;
    data->op_mode = APPLE80211_M_HOSTAP;
    return kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::getSTATION_LIST(apple80211_sta_data *data)
{
    if (!data)
        return kIOReturnBadArgument;
    return withGate([&]() -> IOReturn {
        memset(data, 0, sizeof(*data));
        data->version = APPLE80211_VERSION;
        if (!fStack)
            return kIOReturnSuccess;
        struct ieee80211_node *ni;
        RB_FOREACH(ni, ieee80211_tree, &fStack->ic_tree) {
            if (!stationVisible(ni) ||
                data->num_stations >= APPLE80211_MAX_STATIONS)
                continue;
            auto &station = data->station_list[data->num_stations++];
            station.version = APPLE80211_VERSION;
            memcpy(&station.sta_mac, ni->ni_macaddr, sizeof(station.sta_mac));
            station.sta_rssi = -(IWX_MIN_DBM - ni->ni_rssi);
        }
        return kIOReturnSuccess;
    });
}

IOReturn
AirportItlwmSapInterface::getSTA_IE_LIST(apple80211_sta_ie_data *data)
{
    if (!data)
        return kIOReturnBadArgument;
    return withGate([&]() -> IOReturn {
        if (!fStack)
            return kIOReturnNotReady;
        struct ieee80211_node *ni = ieee80211_find_node(fStack, data->address.octet);
        if (!ni)
            return kIOReturnNotFound;
        data->version = APPLE80211_VERSION;
        data->ie_len = 0;
        memset(data->ie, 0, sizeof(data->ie));
        const uint8_t *source = ni->ni_assoc_rsne;
        size_t length = ni->ni_assoc_rsne_len;
        if (!length && ni->ni_rsnie_tlv_len) {
            source = ni->ni_rsnie_tlv;
            length = ni->ni_rsnie_tlv_len;
        }
        if (length > sizeof(data->ie))
            length = sizeof(data->ie);
        memcpy(data->ie, source, length);
        data->ie_len = (uint32_t)length;
        return kIOReturnSuccess;
    });
}

IOReturn
AirportItlwmSapInterface::getKEY_RSC(apple80211_key *data)
{
    if (!data)
        return kIOReturnBadArgument;
    return withGate([&]() -> IOReturn {
        if (!fStack)
            return kIOReturnNotReady;
        struct ieee80211_key *key = nullptr;
        if (data->key_flags & APPLE80211_KEY_FLAG_MULTICAST) {
            if (data->key_index >= nitems(fStack->ic_nw_keys))
                return kIOReturnBadArgument;
            key = &fStack->ic_nw_keys[data->key_index];
        } else {
            struct ieee80211_node *ni =
                ieee80211_find_node(fStack, data->key_ea.octet);
            if (!ni)
                return kIOReturnNotFound;
            key = &ni->ni_pairwise_key;
        }
        data->key_rsc_len = MIN((uint32_t)8, (uint32_t)sizeof(data->key_rsc));
        memcpy(data->key_rsc, &key->k_rsc[0], data->key_rsc_len);
        return kIOReturnSuccess;
    });
}

IOReturn
AirportItlwmSapInterface::getSTA_STATS(apple80211_sta_stats_data *data)
{
    if (!data)
        return kIOReturnBadArgument;
    return withGate([&]() -> IOReturn {
        if (!fStack)
            return kIOReturnNotReady;
        const ether_addr address = data->address;
        memset(data, 0, sizeof(*data));
        data->version = 1;
        data->address = address;
        struct ieee80211_node *ni = ieee80211_find_node(fStack, address.octet);
        if (!ni)
            return kIOReturnNotFound;
        return kIOReturnSuccess;
    });
}

IOReturn
AirportItlwmSapInterface::getPEER_CACHE_MAXIMUM_SIZE(
    apple80211_peer_cache_maximum_size *data)
{
    if (!data)
        return kIOReturnBadArgument;
    data->version = APPLE80211_VERSION;
    data->max_peers = fMaxPeers;
    return kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::getHOST_AP_MODE_HIDDEN(
    apple80211_host_ap_mode_hidden_t *data)
{
    if (!data)
        return kIOReturnBadArgument;
    data->version = APPLE80211_VERSION;
    data->hidden = fHidden;
    return kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::getSOFTAP_PARAMS(apple80211_softap_params *data)
{
    if (!data)
        return kIOReturnBadArgument;
    const uint32_t version = data->version;
    memset(data, 0, sizeof(*data));
    data->version = version ?: APPLE80211_VERSION;
    data->channel = fChannel;
    data->flags = fChannel <= 14 ? APPLE80211_C_FLAG_2GHZ :
        APPLE80211_C_FLAG_5GHZ;
    data->flags |= fBandwidth >= 160 ? APPLE80211_C_FLAG_160MHZ :
        fBandwidth >= 80 ? APPLE80211_C_FLAG_80MHZ :
        fBandwidth >= 40 ? APPLE80211_C_FLAG_40MHZ :
        APPLE80211_C_FLAG_20MHZ;
    data->bandwidth = fBandwidth;
    data->beaconInterval = (uint16_t)fBeaconInterval;
    data->hidden = fHidden;
    data->maxStations = fMaxPeers;
    return kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::getSOFTAP_STATS(apple80211_softap_stats *data)
{
    if (!data)
        return kIOReturnBadArgument;
    memset(data, 0, sizeof(*data));
    data->version = APPLE80211_VERSION;
    data->channel = fChannel;
    data->flags = fActive ? 1 : 0;
    if (!fStack)
        return kIOReturnSuccess;
    data->activeClients = 0;
    struct ieee80211_node *ni;
    RB_FOREACH(ni, ieee80211_tree, &fStack->ic_tree) {
        if (!stationVisible(ni))
            continue;
        data->activeClients++;
        data->associated++;
    }
    return kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::setSSID(apple80211_ssid_data *data)
{
    if (!data || data->ssid_len > sizeof(fSsid))
        return kIOReturnBadArgument;
    fSsidLength = data->ssid_len;
    memcpy(fSsid, data->ssid_bytes, fSsidLength);
    if (fStack) {
        memcpy(fStack->ic_des_essid, fSsid, fSsidLength);
        fStack->ic_des_esslen = fSsidLength;
    }
    return fActive ? fController->configureSoftAP(ItlSapSetSsid, data) :
        kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::setCIPHER_KEY(apple80211_key *data)
{
    if (!data || data->key_rsc_len > sizeof(data->key_rsc))
        return kIOReturnBadArgument;
    if (data->key_cipher_type != APPLE80211_CIPHER_AES_CCM)
        return kIOReturnUnsupported;
    if (data->key_len != ieee80211_cipher_keylen(IEEE80211_CIPHER_CCMP))
        return kIOReturnBadArgument;
    return withGate([&]() -> IOReturn {
        if (!fStack)
            return kIOReturnNotReady;

        const bool isMulticast = (data->key_flags & APPLE80211_KEY_FLAG_MULTICAST) != 0;
        if (isMulticast && data->key_index >= nitems(fStack->ic_nw_keys))
            return kIOReturnBadArgument;
        struct ieee80211_node *ni = fStack->ic_bss;
        if (!isMulticast)
            ni = ieee80211_find_node(fStack, data->key_ea.octet);
        if (!ni)
            return kIOReturnNotFound;

        ItlSapKey key = {};
        key.cipher = data->key_cipher_type;
        key.flags = data->key_flags;
        key.index = data->key_index;
        key.length = data->key_len;
        key.rxSequence = 0;
        key.txSequence = 0;
        memcpy(key.address, &data->key_ea, sizeof(key.address));
        memcpy(key.key, data->key, key.length);
        if (data->key_rsc_len)
            for (unsigned i = 0; i < MIN(data->key_rsc_len, 8U); ++i)
                key.rxSequence |= ((uint64_t)data->key_rsc[i]) << (8U * i);
        key.valid = true;

        IOReturn result = fController->installSoftAPKey(key, false);
        if (result != kIOReturnSuccess)
            return result;

        struct ieee80211_key *slot = isMulticast ?
            &fStack->ic_nw_keys[key.index] : &ni->ni_pairwise_key;
        ieee80211_delete_key(fStack, ni, slot);
        memset(slot, 0, sizeof(*slot));
        slot->k_id = key.index;
        slot->k_len = key.length;
        slot->k_cipher = IEEE80211_CIPHER_CCMP;
        slot->k_flags = isMulticast ? IEEE80211_KEY_GROUP : 0;
        if (key.flags & APPLE80211_KEY_FLAG_TX)
            slot->k_flags |= IEEE80211_KEY_TX;
        memcpy(slot->k_key, key.key, key.length);
        slot->k_rsc[0] = key.rxSequence;
        slot->k_tsc = key.txSequence;
        result = ieee80211_set_key(fStack, ni, slot) == 0 ?
            kIOReturnSuccess : kIOReturnError;
        if (result != kIOReturnSuccess)
            fController->installSoftAPKey(key, true);
        else if (isMulticast)
            fStack->ic_def_txkey = key.index;
        return result;
    });
}

void
AirportItlwmSapInterface::refreshChannel()
{
    const auto *bss = fStack->ic_bss;
    fChannel = ieee80211_chan2number(fStack, bss->ni_chan);
    fBandwidth = bss->ni_chw == IEEE80211_CHAN_WIDTH_160 ? 160 :
        bss->ni_chw == IEEE80211_CHAN_WIDTH_80 ? 80 :
        bss->ni_chw == IEEE80211_CHAN_WIDTH_40 ? 40 : 20;
    setProperty("SoftAPChannel", fChannel, 32);
    setProperty("SoftAPBandwidth", fBandwidth, 32);
}

IOReturn
AirportItlwmSapInterface::setCHANNEL(apple80211_channel_data *data)
{
    if (!data || !ItlSapValidRequest(data->channel))
        return kIOReturnBadArgument;
    if (!fActive) {
        fChannel = data->channel.channel;
        fBandwidth = ItlSapBandwidth(data->channel.flags);
        return kIOReturnSuccess;
    }
    IOReturn result = fController->configureSoftAP(ItlSapSetChannel, data);
    if (result == kIOReturnSuccess)
        refreshChannel();
    return result;
}

IOReturn
AirportItlwmSapInterface::setHOST_AP_MODE(apple80211_network_data *data)
{
    return withGate([&]() -> IOReturn {
        if (!data || data->nd_mode == APPLE80211_AP_MODE_UNKNOWN ||
            data->nd_mode == APPLE80211_AP_MODE_IBSS) {
            stopHostAP();
            return kIOReturnSuccess;
        }
        return startHostAP(data);
    });
}

IOReturn
AirportItlwmSapInterface::setSTA_AUTHORIZE(apple80211_sta_authorize_data *data)
{
    if (!data)
        return kIOReturnBadArgument;
    return withGate([&]() -> IOReturn {
        if (!fStack)
            return kIOReturnBadArgument;
        struct ieee80211_node *ni = ieee80211_find_node(fStack, data->address.octet);
        if (!ni)
            return kIOReturnNotFound;
        ni->ni_port_valid = data->authorized != 0;
        if (ni->ni_port_valid)
            ni->ni_flags |= IEEE80211_NODE_TXRXPROT;
        else
            ni->ni_flags &= ~IEEE80211_NODE_TXRXPROT;
        return data->authorized ?
            fController->addSoftAPStation(data->address.octet, ni->ni_associd) :
            kIOReturnSuccess;
    });
}

IOReturn
AirportItlwmSapInterface::setSTA_DISASSOCIATE(apple80211_sta_disassoc_data *data)
{
    return disconnectSoftAPStation(data, IEEE80211_FC0_SUBTYPE_DISASSOC,
        IEEE80211_REASON_ASSOC_LEAVE);
}

IOReturn
AirportItlwmSapInterface::setSTA_DEAUTH(apple80211_sta_disassoc_data *data)
{
    return disconnectSoftAPStation(data, IEEE80211_FC0_SUBTYPE_DEAUTH,
        IEEE80211_REASON_AUTH_LEAVE);
}

IOReturn
AirportItlwmSapInterface::setRSN_CONF(apple80211_rsn_conf_data *data)
{
    if (!data)
        return kIOReturnBadArgument;
    ItlSapRsnUpdate update = {};
    const ItlSapSecurityMode security =
        fSecurity == ItlSapSecurityMode::Open ?
            ItlSapSecurityMode::Wpa2Psk : fSecurity;
    update.length = ItlSapBuildRsnIe(security, update.bytes,
        sizeof(update.bytes));
    if (!update.length)
        return kIOReturnBadArgument;
    return fActive ? fController->configureSoftAP(ItlSapSetRsnIe, &update) :
        kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::setPEER_CACHE_CONTROL(apple80211_peer_cache_control *data)
{
    return data ? kIOReturnSuccess : kIOReturnBadArgument;
}

IOReturn
AirportItlwmSapInterface::setHOST_AP_MODE_HIDDEN(
    apple80211_host_ap_mode_hidden_t *data)
{
    if (!data || data->hidden > 1)
        return kIOReturnBadArgument;
    fHidden = data->hidden != 0;
    return fActive ? fController->configureSoftAP(ItlSapSetHidden, &fHidden) :
        kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::setSOFTAP_PARAMS(apple80211_softap_params *data)
{
    if (!data || data->hidden > 1 || data->maxStations > 8)
        return kIOReturnBadArgument;
    apple80211_channel_data channel = {};
    channel.version = APPLE80211_VERSION;
    channel.channel.version = data->version ?: APPLE80211_VERSION;
    channel.channel.channel = data->channel;
    channel.channel.flags = data->flags;
    IOReturn result = setCHANNEL(&channel);
    if (result != kIOReturnSuccess)
        return result;
    apple80211_host_ap_mode_hidden_t hidden = {
        APPLE80211_VERSION, data->hidden
    };
    result = setHOST_AP_MODE_HIDDEN(&hidden);
    if (result != kIOReturnSuccess)
        return result;
    if (data->beaconInterval && data->beaconInterval != fBeaconInterval) {
        fBeaconInterval = data->beaconInterval;
        if (fActive &&
            (result = fController->configureSoftAP(ItlSapSetBeaconInterval,
                &fBeaconInterval)) != kIOReturnSuccess)
            return result;
    }
    if (data->maxStations) {
        fMaxPeers = data->maxStations;
        if (fActive &&
            (result = fController->configureSoftAP(ItlSapSetMaxStations,
                &fMaxPeers)) != kIOReturnSuccess)
            return result;
    }
    return kIOReturnSuccess;
}

IOReturn
AirportItlwmSapInterface::setSOFTAP_TRIGGER_CSA(
    apple80211_softap_csa_params *data)
{
    if (!data || !data->channel.channel || !ItlSapValidRequest(data->channel))
        return kIOReturnBadArgument;
    ItlSapCsaUpdate update = {
        (uint8_t)data->channel.channel,
        (uint8_t)MIN(MAX(data->count, 1U), 255U),
    };
    if (fActive) {
        const auto result = fController->configureSoftAP(ItlSapSetCsa, &update);
        if (result == kIOReturnSuccess)
            refreshChannel();
        return result;
    }
    apple80211_channel_data channel = {};
    channel.version = APPLE80211_VERSION;
    channel.channel = data->channel;
    return setCHANNEL(&channel);
}

IOReturn
AirportItlwmSapInterface::setSOFTAP_WIFI_NETWORK_INFO_IE(
    apple80211_softap_wifi_network_info *data)
{
    if (!data)
        return kIOReturnBadArgument;
    ItlSapIeUpdate update = {};
    const size_t direct = validIeLength(data->ssid, sizeof(data->ssid));
    if (direct) {
        update.length = (uint32_t)direct;
        memcpy(update.bytes, data->ssid, direct);
    } else {
        uint8_t *ie = update.bytes;
        *ie++ = IEEE80211_ELEMID_VENDOR;
        *ie++ = 4 + sizeof(*data);
        *ie++ = 0x00;
        *ie++ = 0x17;
        *ie++ = 0xf2;
        *ie++ = 0x0a;
        memcpy(ie, data, sizeof(*data));
        update.length = 6 + sizeof(*data);
    }
    return applySoftAPBeaconIe(update);
}

IOReturn
AirportItlwmSapInterface::setSOFTAP_EXTENDED_CAPABILITIES_IE(
    apple80211_softap_extended_capabilities_info *data)
{
    if (!data)
        return kIOReturnBadArgument;
    ItlSapIeUpdate update = {};
    const size_t direct = validIeLength(data->bytes, sizeof(data->bytes));
    if (direct && data->bytes[0] == IEEE80211_ELEMID_XCAPS) {
        update.length = (uint32_t)direct;
        memcpy(update.bytes, data->bytes, direct);
    } else {
        update.length = sizeof(data->bytes);
        update.bytes[0] = IEEE80211_ELEMID_XCAPS;
        update.bytes[1] = sizeof(data->bytes) - 2;
        memcpy(update.bytes + 2, data->bytes, sizeof(data->bytes) - 2);
    }
    return applySoftAPBeaconIe(update);
}

IOReturn
AirportItlwmSapInterface::setMIS_MAX_STA(apple80211_mis_max_sta *data)
{
    if (!data || !data->maxStations)
        return kIOReturnBadArgument;
    fMaxPeers = MIN(data->maxStations, (uint32_t)8);
    return fActive ? fController->configureSoftAP(ItlSapSetMaxStations,
        &fMaxPeers) : kIOReturnSuccess;
}

#endif
