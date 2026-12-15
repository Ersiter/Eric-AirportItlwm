//
//  AirportItlwmSapInterface.hpp
//  AirportItlwm
//
//  Tahoe ap1 interface. IO80211SapProtocol is a separate role from en0 and
//  awdl0 and has its own net80211 stack and Skywalk queues.
//

#ifndef AirportItlwmSapInterface_hpp
#define AirportItlwmSapInterface_hpp

#include <Airport/Apple80211.h>
#if __IO80211_TARGET >= __MAC_26_0
#include <Airport/macOS26/IO80211SapProtocol.h>
#endif

class AirportItlwm;
class AirportItlwmAWDLPlane;
struct ieee80211com;

#if __IO80211_TARGET >= __MAC_26_0

class AirportItlwmSapInterface : public IO80211SapProtocol {
    OSDeclareDefaultStructors(AirportItlwmSapInterface)

public:
    static AirportItlwmSapInterface *withController(AirportItlwm *, ether_addr *);

    bool init(IO80211Controller *, ether_addr *, unsigned int, char const *) override;
    bool start(IOService *) override;
    void stop(IOService *) override;
    void free() override;
    IOReturn setMacAddress(ether_addr &) override;
    UInt getHardwareAssists() override;
    bool setMulticastAddresses(ether_addr const *, unsigned int) override;
    void setAllMulticastModeEnable(bool) override;

    IOReturn getSSID(apple80211_ssid_data *) override;
    IOReturn getCHANNEL(apple80211_channel_data *) override;
    IOReturn getSTATE(apple80211_state_data *) override;
    IOReturn getOP_MODE(apple80211_opmode_data *) override;
    IOReturn getSTATION_LIST(apple80211_sta_data *) override;
    IOReturn getSTA_IE_LIST(apple80211_sta_ie_data *) override;
    IOReturn getKEY_RSC(apple80211_key *) override;
    IOReturn getSTA_STATS(apple80211_sta_stats_data *) override;
    IOReturn getPEER_CACHE_MAXIMUM_SIZE(apple80211_peer_cache_maximum_size *) override;
    IOReturn getHOST_AP_MODE_HIDDEN(apple80211_host_ap_mode_hidden_t *) override;
    IOReturn getSOFTAP_PARAMS(apple80211_softap_params *) override;
    IOReturn getSOFTAP_STATS(apple80211_softap_stats *) override;

    IOReturn setSSID(apple80211_ssid_data *) override;
    IOReturn setCIPHER_KEY(apple80211_key *) override;
    IOReturn setCHANNEL(apple80211_channel_data *) override;
    IOReturn setHOST_AP_MODE(apple80211_network_data *) override;
    IOReturn setSTA_AUTHORIZE(apple80211_sta_authorize_data *) override;
    IOReturn setSTA_DISASSOCIATE(apple80211_sta_disassoc_data *) override;
    IOReturn setSTA_DEAUTH(apple80211_sta_disassoc_data *) override;
    IOReturn setRSN_CONF(apple80211_rsn_conf_data *) override;
    IOReturn setPEER_CACHE_CONTROL(apple80211_peer_cache_control *) override;
    IOReturn setHOST_AP_MODE_HIDDEN(apple80211_host_ap_mode_hidden_t *) override;
    IOReturn setSOFTAP_PARAMS(apple80211_softap_params *) override;
    IOReturn setSOFTAP_TRIGGER_CSA(apple80211_softap_csa_params *) override;
    IOReturn setSOFTAP_WIFI_NETWORK_INFO_IE(apple80211_softap_wifi_network_info *) override;
    IOReturn setSOFTAP_EXTENDED_CAPABILITIES_IE(
        apple80211_softap_extended_capabilities_info *) override;
    IOReturn setMIS_MAX_STA(apple80211_mis_max_sta *) override;

    bool receiveEthernet(mbuf_t);
    bool beginDataPlane();
    void endDataPlane();
    bool active() const { return fActive; }
    void copyAddress(ether_addr &address) const { memcpy(&address, &fMac, sizeof(address)); }
    bool hidden() const { return fHidden; }
    uint32_t beaconInterval() const { return fBeaconInterval; }
    uint32_t maxPeers() const { return fMaxPeers; }
    uint32_t ieLength() const { return fIeLength; }
    const uint8_t *ieBytes() const { return fIe; }
    void notifyLink(bool up);
    void suspendForPowerOff();
    void resumeAfterPowerOff();

private:
    static bool transmitFrame(OSObject *, const uint8_t *, size_t);
    bool bridgeEthernet(mbuf_t, bool &, bool &);
    void refreshChannel();
    bool applyMulticastFilter();
    IOReturn startHostAP(apple80211_network_data *);
    void stopHostAP();
    IOReturn disconnectSoftAPStation(apple80211_sta_disassoc_data *, uint8_t, uint16_t);
    IOReturn applySoftAPBeaconIe(const ItlSapIeUpdate &);
    template <typename Fn>
    IOReturn withGate(Fn &&fn);

    AirportItlwm *fController;
    AirportItlwmAWDLPlane *fPlane;
    ieee80211com *fStack;
    ether_addr fMac;
    uint8_t fSsid[32];
    uint32_t fSsidLength;
    uint32_t fChannel;
    uint32_t fBandwidth;
    uint32_t fAuthUpper;
    uint32_t fBeaconInterval;
    uint32_t fMaxPeers;
    uint32_t fIeLength;
    uint8_t fIe[1024];
    uint8_t fCredential[64];
    uint32_t fCredentialLength;
    uint32_t fKeyCipher;
    uint16_t fKeyFlags;
    uint16_t fKeyIndex;
    ether_addr fMulticast[256];
    uint32_t fMulticastCount;
    ItlSapSecurityMode fSecurity;
    bool fAllMulticast;
    bool fHidden;
    bool fActive;
    bool fResumeAfterPowerOff;
    bool fPlaneStarted;
};

#endif

#endif /* AirportItlwmSapInterface_hpp */
