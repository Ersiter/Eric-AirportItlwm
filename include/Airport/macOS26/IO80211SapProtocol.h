//
//  IO80211SapProtocol.h
//  AirportItlwm
//
//  macOS 26 IO80211SapProtocol ABI recovered from IO80211Family. The method
//  order matches vtable slots 0x0fc8 through 0x1098.
//

#ifndef IO80211SapProtocol_h
#define IO80211SapProtocol_h

#include <Airport/apple80211_var.h>
#include <Airport/apple80211_ioctl.h>
#include "IO80211VirtualInterface.h"

struct apple80211_host_ap_mode_hidden_t;
struct apple80211_mis_max_sta;
struct apple80211_peer_cache_control;
struct apple80211_rsn_conf_data;
struct apple80211_softap_csa_params;
struct apple80211_softap_extended_capabilities_info;
struct apple80211_softap_params;
struct apple80211_softap_stats;
struct apple80211_softap_wifi_network_info;
struct apple80211_sta_authorize_data;
struct apple80211_sta_disassoc_data;
struct apple80211_sta_ie_data;
struct apple80211_sta_stats_data;

class IO80211SapProtocol : public IO80211VirtualInterface {
    OSDeclareAbstractStructors(IO80211SapProtocol)

public:
    virtual IOReturn getSSID(apple80211_ssid_data *) = 0;
    virtual IOReturn getCHANNEL(apple80211_channel_data *) = 0;
    virtual IOReturn getSTATE(apple80211_state_data *) = 0;
    virtual IOReturn getOP_MODE(apple80211_opmode_data *) = 0;
    virtual IOReturn getSTATION_LIST(apple80211_sta_data *) = 0;
    virtual IOReturn getSTA_IE_LIST(apple80211_sta_ie_data *) = 0;
    virtual IOReturn getKEY_RSC(apple80211_key *) = 0;
    virtual IOReturn getSTA_STATS(apple80211_sta_stats_data *) = 0;
    virtual IOReturn getPEER_CACHE_MAXIMUM_SIZE(apple80211_peer_cache_maximum_size *) = 0;
    virtual IOReturn getHOST_AP_MODE_HIDDEN(apple80211_host_ap_mode_hidden_t *) = 0;
    virtual IOReturn getSOFTAP_PARAMS(apple80211_softap_params *) = 0;
    virtual IOReturn getSOFTAP_STATS(apple80211_softap_stats *) = 0;

    virtual IOReturn setSSID(apple80211_ssid_data *) = 0;
    virtual IOReturn setCIPHER_KEY(apple80211_key *) = 0;
    virtual IOReturn setCHANNEL(apple80211_channel_data *) = 0;
    virtual IOReturn setHOST_AP_MODE(apple80211_network_data *) = 0;
    virtual IOReturn setSTA_AUTHORIZE(apple80211_sta_authorize_data *) = 0;
    virtual IOReturn setSTA_DISASSOCIATE(apple80211_sta_disassoc_data *) = 0;
    virtual IOReturn setSTA_DEAUTH(apple80211_sta_disassoc_data *) = 0;
    virtual IOReturn setRSN_CONF(apple80211_rsn_conf_data *) = 0;
    virtual IOReturn setPEER_CACHE_CONTROL(apple80211_peer_cache_control *) = 0;
    virtual IOReturn setHOST_AP_MODE_HIDDEN(apple80211_host_ap_mode_hidden_t *) = 0;
    virtual IOReturn setSOFTAP_PARAMS(apple80211_softap_params *) = 0;
    virtual IOReturn setSOFTAP_TRIGGER_CSA(apple80211_softap_csa_params *) = 0;
    virtual IOReturn setSOFTAP_WIFI_NETWORK_INFO_IE(apple80211_softap_wifi_network_info *) = 0;
    virtual IOReturn setSOFTAP_EXTENDED_CAPABILITIES_IE(
        apple80211_softap_extended_capabilities_info *) = 0;
    virtual IOReturn setMIS_MAX_STA(apple80211_mis_max_sta *) = 0;
};

#endif /* IO80211SapProtocol_h */
