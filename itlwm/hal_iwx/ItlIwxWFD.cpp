#include <HAL/ItlWFDTx.hpp>
#include "../hal_iwm/ItlIwm.hpp"
#include "ItlIwx.hpp"
#include "iwx_fw_contract.hpp"
#include "../hal_iwn/ItlIwn.hpp"
#include <net80211/ieee80211_crypto.h>
#ifdef ITL_WFD_IWX
#include <IOKit/IOUserClient.h>
#include "ItlIwxAWDLInternal.hpp"
#include "iwx_airtime.hpp"
#include <HAL/ItlWFD.h>
#include <HAL/ItlSapChannel.hpp>
#include <net80211/ieee80211_priv.h>

namespace {
constexpr uint8_t macID = IWX_AWDL_CH6_MAC_ID, linkID = 2,
                  stationID = IWX_AWDL_CH6_STA_ID;
constexpr uint8_t broadcast[6] = {255, 255, 255, 255, 255, 255};
constexpr uint8_t zero[6] = {};
constexpr unsigned depth = 32;
bool equal(const uint8_t *a, const uint8_t *b) { return !memcmp(a, b, 6); }
bool unicast(const uint8_t *a) { return !(a[0] & 1) && !equal(a, zero); }
bool p2p(const uint8_t *b, size_t n) {
    if (n < 7)
        return false;
    return ((b[0] == 4 && b[1] == 9 && b[6] <= 8 && n >= 8) || (b[0] == 127 && b[5] <= 3)) &&
           !memcmp(b + (b[0] == 4 ? 2 : 1), "\x50\x6f\x9a\x09", 4);
}

struct Context {
    IwxMld::Claim claim;
    int generation, mgmt, data;
    uint8_t channel, owner[6], keys;
    uint16_t aid, seq;
    uint64_t pn[4][17];
    iwx_phy_ctxt phy;
    uint32_t homeMac;
    bool shared;
    bool own, mac, link, active, sta, mgmtRemoved, dataRemoved;
    unsigned ackSlot;
    uint32_t ack;
    wfd::PeerTx tx;
};
} // namespace

class ItlDisplayRadio : public IOService {
    OSDeclareDefaultStructors(ItlDisplayRadio)
public:
    ItlIwx *hw = nullptr;
    ItlIwm *ac = nullptr;
    ItlIwn *pan = nullptr;
#ifdef AIRPORT_WCL
    ieee80211_key panKeys[4] = {};
    int panPhy(uint8_t);
    int panTune(uint8_t, const uint8_t *);
    int panKey(int, const uint8_t *);
    int panRelease();
    int panSend(const wfd_packet &, bool, bool);
    bool panData(const uint8_t *, size_t, unsigned, bool);
#endif
    static void publish(IOPCIDevice *, IOCommandGate *, ItlIwx *, ItlIwm *, ItlIwn * = nullptr);
    void unpublish();
    int yieldRadio();
    bool reserved(const struct ieee80211com *awdl) const;
    void invalidate();
    bool receive(const uint8_t *, size_t, uint32_t, uint8_t);
    bool completion(int, int, bool);
    int acPhy(uint8_t);
    int acTune(uint8_t, const uint8_t *);
    int acMac(uint32_t);
    int acBind(bool);
    int acKey(int, const uint8_t *);
    int acRelease();
    int acSend(const wfd_packet &, bool, bool);
    int acQuota();
    IOCommandGate *gate = nullptr;
    IOUserClient *client = nullptr;
    Context c = {};
    bool busy = false, revoked = false;
    uint8_t local[6] = {}, peer[6] = {};
    unsigned head = 0, count = 0;
    wfd_packet *events = nullptr;
    IOReturn newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **) override;
    void free() override;
    int request(const wfd_packet &, wfd_packet &);
    int tune(uint8_t, const uint8_t *);
    int releaseContext();
    int mac(uint32_t);
    int link(uint32_t, uint32_t, bool);
    int station();
    int key(int, const uint8_t *);
    int send(const wfd_packet &);
    int phy(uint8_t);
    int check(int result) const {
        if (!c.channel) return ENXIO;
        if (pan) return result; // iwn_hw_stop invalidates c before changing DMA epochs.
        if (hw && hw->com.sc_use_mld_api && !hw->com.sc_mld_resources.matches(c.claim))
            return ENXIO;
        return (hw || ac) && c.generation == (hw ? hw->com.sc_generation : ac->com.sc_generation)
            ? result : ENXIO;
    }
    void post(const uint8_t *, size_t, bool, bool = false);
};

class ItlDisplayClient : public IOUserClient {
    OSDeclareDefaultStructors(ItlDisplayClient)
public:
    ItlDisplayRadio *radio = nullptr;
    IOReturn externalMethod(uint32_t sel, IOExternalMethodArguments *a, IOExternalMethodDispatch *,
                            OSObject *, void *) override {
        if (sel || !a || a->structureInputSize != sizeof(wfd_packet) ||
            a->structureOutputSize < sizeof(wfd_packet) || !a->structureInput || !a->structureOutput ||
            a->structureInputDescriptor || a->structureOutputDescriptor)
            return kIOReturnBadArgument;
        a->structureOutputSize = sizeof(wfd_packet);
        return dispatch((const wfd_packet *)a->structureInput, (wfd_packet *)a->structureOutput);
    }
    IOReturn dispatch(const wfd_packet *in, wfd_packet *out) {
        return radio->gate->runAction(
            [](OSObject *, void *a, void *b, void *d, void *) -> IOReturn {
                auto self = static_cast<ItlDisplayClient *>(a);
                auto r = self->radio;
                if ((!r->hw && !r->ac && !r->pan) || r->client != self)
                    return kIOReturnOffline;
                if (!b) {
                    r->yieldRadio();
                    r->client = nullptr;
                    return kIOReturnSuccess;
                }
                if (r->busy)
                    return kIOReturnBusy;
                auto &in = *static_cast<const wfd_packet *>(b);
                auto &out = *static_cast<wfd_packet *>(d);
                if (in.version != WFD_ABI || in.size > sizeof(in.bytes))
                    return kIOReturnBadArgument;
                memset(&out, 0, sizeof(out));
                out.version = WFD_ABI;
                r->busy = true;
                int err = r->request(in, out);
                r->busy = false;
                r->gate->commandWakeup(&r->busy);
                if (err == EBUSY || err == EAGAIN)
                    return kIOReturnBusy;
                if (err == ENXIO)
                    return kIOReturnOffline;
                return err ? kIOReturnError : kIOReturnSuccess;
            },
            this, const_cast<wfd_packet *>(in), out);
    }
    IOReturn clientClose() override {
        dispatch(nullptr, nullptr);
        terminate();
        return kIOReturnSuccess;
    }
    void free() override {
        OSSafeReleaseNULL(radio);
        IOUserClient::free();
    }
};
OSDefineMetaClassAndStructors(ItlDisplayRadio, IOService)
OSDefineMetaClassAndStructors(ItlDisplayClient, IOUserClient)

IOReturn ItlDisplayRadio::newUserClient(task_t task, void *token, UInt32 type, OSDictionary *props,
                                        IOUserClient **out) {
    if (type || IOUserClient::clientHasPrivilege(token, kIOClientPrivilegeAdministrator) != kIOReturnSuccess)
        return kIOReturnNotPrivileged;
    auto u = new ItlDisplayClient;
    if (!u)
        return kIOReturnNoMemory;
    u->radio = this;
    retain();
    if (!u->initWithTask(task, token, type, props) || !u->attach(this) || !u->start(this)) {
        if (u->getProvider())
            u->detach(this);
        u->release();
        return kIOReturnError;
    }
    auto status = gate->runAction(
        [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
            auto u = static_cast<ItlDisplayClient *>(a);
            auto r = u->radio;
            if ((!r->hw && !r->ac && !r->pan) || r->client || r->busy)
                return kIOReturnExclusiveAccess;
            r->client = u;
            return kIOReturnSuccess;
        },
        u);
    if (status != kIOReturnSuccess) {
        u->terminate();
        u->release();
        return status;
    }
    *out = u;
    return kIOReturnSuccess;
}

void ItlDisplayRadio::free() {
    if (events)
        IOFree(events, depth * sizeof(*events));
    OSSafeReleaseNULL(gate);
    IOService::free();
}

void ItlDisplayRadio::publish(IOPCIDevice *pci, IOCommandGate *gate, ItlIwx *x, ItlIwm *m, ItlIwn *n) {
    auto r = new ItlDisplayRadio;
    if (!r)
        return;
    if (!r->init() || !r->attach(pci) || !r->start(pci)) {
        if (r->getProvider())
            r->detach(pci);
        r->release();
        return;
    }
    r->gate = gate;
    r->gate->retain();
    r->hw = x;
    r->ac = m;
    r->pan = n;
    if (x)
        x->displayRadio = r;
    else if (m)
        m->displayRadio = r;
#ifdef AIRPORT_WCL
    else
        n->displayRadio = r;
#endif
    r->registerService();
}

void ItlDisplayRadio::unpublish() {
    gate->runAction(
        [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
            auto r = static_cast<ItlDisplayRadio *>(a);
            r->yieldRadio();
            if (r->hw)
                r->hw->displayRadio = nullptr;
            else if (r->ac)
                r->ac->displayRadio = nullptr;
#ifdef AIRPORT_WCL
            else {
                r->invalidate();
                r->pan->displayRadio = nullptr;
            }
#endif
            r->pan = nullptr;
            r->ac = nullptr;
            r->hw = nullptr;
            return kIOReturnSuccess;
        },
        this);
    terminate();
    release();
}

void ItlDisplayRadio::invalidate() {
    revoked = true;
    count = 0;
#ifdef AIRPORT_WCL
    if (pan)
        for (int i = 0; i < 4; ++i)
            if (c.keys & (1u << i)) panKey(i, nullptr);
#endif
    if (ac && ac->displayNode) {
        ac->displayNode->in_phyctxt = nullptr;
        auto &key = ac->displayNode->in_ni.ni_pairwise_key;
        explicit_bzero(&key, sizeof(key));
    }
    c = {};
}

static bool wfdAWDLDemand(const struct ieee80211com *ic) {
    return ic->ic_awdl_transfer_busy || ic->ic_awdl_airdrop_active ||
        ic->ic_awdl_tx_pending || ic->ic_awdl_want_data;
}

bool ItlDisplayRadio::reserved(const struct ieee80211com *awdl) const {
    if (!client || revoked || (!c.active && !busy))
        return false;
    // WPS can reassociate before streaming. Keep the selected peer across that gap.
    if (unicast(peer))
        return true;
    // A passive listen must not abort discovery. Data or a new AP may preempt it.
    return awdl && !wfdAWDLDemand(awdl);
}

int ItlDisplayRadio::yieldRadio() {
    if (!client && !c.channel && !busy)
        return 0;
    revoked = true;
    while (busy)
        gate->commandSleep(&busy, THREAD_UNINT);
    busy = true;
    int err = releaseContext();
    count = 0;
    busy = false;
    gate->commandWakeup(&busy);
    return err;
}

int ItlDisplayRadio::phy(uint8_t ch) {
#ifdef AIRPORT_WCL
    if (pan) return panPhy(ch);
#endif
    if (ac) return acPhy(ch);
    auto sc = &hw->com;
    if (!ch || ch > 165 ||
        !ItlSapPreferredChannel(&sc->sc_ic, ch, !sc->sc_nvm.lar_enabled || sc->sc_mcc_profile_synced,
            0, ItlChannelPolicy::Role::WFD))
        return -1;
    wfd::Inventory v = {};
    // iwl_mld_iface_combinations allows one P2P device and one
    // client/GO/AP role. A free numeric MAC alone is insufficient.
    v.conflict =
        sc->sc_sap.stack || sc->sc_p2p_mac || sc->sc_listener_go || sc->sc_ic.ic_wcl_join_requested ||
        wfdAWDLDemand(&sc->sc_ic) ||
        iwx_awdl_transfer_active(sc, iwx_uptime_us()) || sc->sc_capa_num_stations <= stationID ||
        (sc->sc_mld_sta_mask & (1u << stationID)) ||
        ((sc->sc_mld_link_active | sc->sc_mld_active_links | sc->sc_mld_pending_links) & (1u << linkID)) ||
        sc->sc_ic.ic_mld_link_count > linkID ||
        sc->sc_awdl_discovery_state != IWX_AWDL_DISCOVERY_IDLE ||
        sc->sc_awdl_ch6_qid >= 0 || iwx_awdl_roc_busy(sc) ||
        iwx_awdl_window_active(sc) || sc->sc_awdl_peer_busy ||
        sc->sc_listener_state != IWX_AWDL_LISTENER_DOWN ||
        sc->sc_listener_stop_pending || sc->sc_mld_link_update_pending;
    if (!sc->sc_use_mld_api) {
        // The legacy firmware pre-creates all PHYs. Never replace a standing
        // listener's binding or a pending association on the infrastructure PHY.
        if (v.conflict || sc->sc_p2p_bound || sc->sc_legacy_peers[stationID].used ||
            !isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_DYNAMIC_QUOTA))
            return -1;
        if (sc->sc_flags & IWX_FLAG_BINDING_ACTIVE) {
            auto home = reinterpret_cast<iwx_node *>(sc->sc_ic.ic_bss);
            if (!home || !home->in_phyctxt || sc->sc_ic.ic_state != IEEE80211_S_RUN ||
                home->in_phyctxt->id != 0)
                return -1;
            if (home->in_phyctxt->channel == &sc->sc_ic.ic_channels[ch])
                return 0;
        }
        return IWX_NUM_PHY_CTX - 1;
    }
    auto add = [&](const iwx_phy_ctxt &p) {
        if (!p.channel || p.id >= IWX_NUM_PHY_CTX) {
            v.conflict = true;
            return;
        }
        if (!(v.occupied & (1u << p.id)))
            ++v.channels;
        v.occupied |= 1u << p.id;
        if (p.channel == &sc->sc_ic.ic_channels[ch])
            v.shared |= 1u << p.id;
    };
    for (int i = 0; i < IWX_NUM_PHY_CTX; ++i)
        if (sc->sc_mld_phy_active & (1u << i))
            add(sc->sc_phyctxt[i]);
    if (iwx_awdl_listener_is_up(sc))
        add(sc->sc_listener_phy);
    // Only the infrastructure PHY is stable for borrowing across group formation.
    v.shared &= sc->sc_mld_phy_active;
    return wfd::allocate(v);
}

int ItlDisplayRadio::mac(uint32_t action) {
    if (ac) return acMac(action);
    if (!hw->com.sc_use_mld_api) {
        iwx_mac_ctx_cmd cmd = {};
        cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(macID, 0));
        cmd.action = htole32(action);
        cmd.tsf_id = htole32(IWX_TSF_ID_B);
        bool client = unicast(c.owner);
        cmd.mac_type = htole32(client ? IWX_FW_MAC_TYPE_P2P_STA : IWX_FW_MAC_TYPE_P2P_DEVICE);
        memcpy(cmd.node_addr, local, 6);
        memcpy(cmd.bssid_addr, client ? c.owner : broadcast, 6);
        cmd.cck_rates = htole32(0xf);
        cmd.ofdm_rates = htole32(0x15);
        cmd.filter_flags = htole32(IWX_MAC_FILTER_IN_CONTROL_AND_MGMT | IWX_MAC_FILTER_ACCEPT_GRP |
            IWX_MAC_FILTER_IN_BEACON | (client ? 0 : IWX_MAC_FILTER_IN_PROBE_REQUEST));
        if (client) {
            cmd.sta.bi = cmd.sta.dtim_interval = htole32(100);
            cmd.sta.bi_reciprocal = cmd.sta.dtim_reciprocal = htole32(iwx_reciprocal(100));
            cmd.sta.listen_interval = htole32(10);
            cmd.sta.is_assoc = htole32(c.aid != 0);
            cmd.sta.assoc_id = htole32(c.aid);
        }
        if (c.channel > 14)
            cmd.cck_rates = 0;
        if (c.tx.negotiated(c.aid)) {
            static const uint8_t fifo[] = {2, 1, 3, 4};
            c.tx.configure(cmd, fifo, IWX_MAC_QOS_FLG_UPDATE_EDCA |
                (c.tx.supported ? IWX_MAC_QOS_FLG_TGN : 0), IWX_MAC_FLG_SHORT_SLOT);
        }
        if (c.channel > 14)
            cmd.short_slot = htole32(IWX_MAC_FLG_SHORT_SLOT);
        return check(hw->iwx_send_cmd_pdu(&hw->com, IWX_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd));
    }
    iwx_mld_mac_config_cmd m = {};
    m.action = htole32(action);
    m.id_and_color = htole32(macID);
    m.mac_type = htole32(unicast(c.owner) ? IWX_FW_MAC_TYPE_P2P_STA : IWX_FW_MAC_TYPE_P2P_DEVICE);
    memcpy(m.local_mld_addr, local, 6);
    m.filter_flags =
        htole32(IWX_MLD_MAC_CFG_FILTER_ACCEPT_CONTROL_AND_MGMT | IWX_MLD_MAC_CFG_FILTER_ACCEPT_BEACON |
                IWX_MLD_MAC_CFG_FILTER_ACCEPT_GRP | IWX_MLD_MAC_CFG_FILTER_ACCEPT_PROBE_REQ |
                IWX_MLD_MAC_CFG_FILTER_ACCEPT_BCAST_PROBE_RESP);
    if (c.aid) {
        m.client.is_assoc = 1;
        m.client.assoc_id = htole16(c.aid);
    }
    return check(hw->iwx_mld_send_mac_cfg(&hw->com, &m));
}

int ItlDisplayRadio::link(uint32_t action, uint32_t mask, bool active) {
    if (!hw->com.sc_use_mld_api) {
        if (!c.shared)
            return check(hw->iwx_legacy_binding_cmd(&hw->com, &c.phy, action, macID));
        iwx_binding_cmd bind = {};
        bind.id_and_color = bind.phy = htole32(IWX_FW_CMD_ID_AND_COLOR(c.phy.id, c.phy.color));
        bind.action = htole32(IWX_FW_CTXT_ACTION_MODIFY);
        for (auto &slot : bind.macs)
            slot = htole32(IWX_FW_CTXT_INVALID);
        bind.macs[0] = c.homeMac;
        if (action == IWX_FW_CTXT_ACTION_ADD)
            bind.macs[1] = htole32(IWX_FW_CMD_ID_AND_COLOR(macID, 0));
        bind.lmac_id = htole32(hw->iwx_lmac_id(&hw->com, c.phy.channel));
        uint32_t status = 0;
        int err = hw->iwx_send_cmd_pdu_status(&hw->com, IWX_BINDING_CONTEXT_CMD,
                                               sizeof(bind), &bind, &status);
        return check(err ? err : (status ? EIO : 0));
    }
    iwx_mld_link_config_cmd l = {};
    l.action = htole32(action);
    l.mac_id = htole32(macID);
    l.link_id = htole32(linkID);
    l.phy_id = htole32(action == IWX_FW_CTXT_ACTION_MODIFY ? c.phy.id : IWX_FW_CTXT_INVALID);
    memcpy(l.local_link_addr, local, 6);
    l.active = htole32(active);
    l.ofdm_rates = htole32(0x15);
    l.short_slot = htole32(1);
    l.modify_mask = htole32(mask);
    if ((mask & IWX_MLD_LINK_CONTEXT_MODIFY_QOS_PARAMS) && c.tx.negotiated(c.aid)) {
        static const uint8_t fifo[] = {1, 0, 2, 3};
        c.tx.configure(l, fifo, IWX_MAC_QOS_FLG_UPDATE_EDCA |
            (c.tx.supported ? IWX_MAC_QOS_FLG_TGN : 0), IWX_MAC_FLG_SHORT_SLOT);
    }
    return check(hw->iwx_mld_send_link_cfg(&hw->com, &l));
}

int ItlDisplayRadio::station() {
    if (!hw->com.sc_use_mld_api) {
        iwx_add_sta_cmd sta = {};
        sta.sta_id = stationID;
        sta.station_type = unicast(c.owner) ? IWX_STA_LINK : IWX_STA_GENERAL_PURPOSE;
        sta.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(macID, 0));
        memcpy(&sta.addr, unicast(c.owner) ? c.owner : broadcast, 6);
        sta.tid_disable_tx = htole16(0xffff);
        sta.station_flags = htole32(IWX_STA_FLG_FAT_EN_20MHZ | IWX_STA_FLG_MIMO_EN_SISO);
        sta.station_flags_msk = htole32(IWX_STA_FLG_FAT_EN_MSK | IWX_STA_FLG_MIMO_EN_MSK);
        uint32_t status = IWX_ADD_STA_SUCCESS;
        int err = hw->iwx_send_cmd_pdu_status(&hw->com, IWX_ADD_STA, sizeof(sta), &sta, &status);
        return check(err ? err : ((status & IWX_ADD_STA_STATUS_MASK) == IWX_ADD_STA_SUCCESS ? 0 : EIO));
    }
    iwx_mld_sta_cfg_cmd_v2 s = {};
    s.sta_id = htole32(stationID);
    s.link_id = htole32(linkID);
    auto addr = unicast(c.owner) ? c.owner : broadcast;
    s.station_type = htole32(unicast(c.owner) ? IWX_STA_LINK : IWX_STA_GENERAL_PURPOSE);
    memcpy(s.peer_link_address, addr, 6);
    memcpy(s.peer_mld_address, addr, 6);
    s.assoc_id = htole32(c.aid);
    return check(hw->iwx_mld_send_sta_cfg(&hw->com, &s));
}

int ItlDisplayRadio::tune(uint8_t ch, const uint8_t *owner) {
    if (c.active && !c.mgmtRemoved && !c.dataRemoved && c.channel == ch && equal(c.owner, owner))
        return check(0);
#ifdef AIRPORT_WCL
    if (pan) return panTune(ch, owner);
#endif
    if (ac) return acTune(ch, owner);
    auto sc = &hw->com;
    int id = phy(ch);
    if (id < 0 || (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN | IWX_FLAG_SCAN_ABORTING)))
        return EBUSY;
    int err = releaseContext();
    if (err || revoked) {
        revoked = true;
        return err ?: ENXIO;
    }
    if (id != phy(ch))
        return EBUSY;
    c.channel = ch;
    c.generation = sc->sc_generation;
    if (sc->sc_use_mld_api &&
        sc->sc_mld_resources.claim(c.claim, IwxMld::Role::Wfd, macID, linkID, id,
            !(sc->sc_mld_phy_active & (1u << id)), stationID) != IwxMld::Result::Ok) {
        c = {};
        return EBUSY;
    }
    const auto identity = c.claim;
    auto current = [&]() {
        return !sc->sc_use_mld_api || sc->sc_mld_resources.matches(identity);
    };
    c.mgmt = c.data = -1;
    memcpy(c.owner, owner, 6);
    c.phy.id = id;
    if (!sc->sc_use_mld_api) {
        auto &phy = sc->sc_phyctxt[id];
        c.phy = phy;
        if (!id) {
            auto home = reinterpret_cast<iwx_node *>(sc->sc_ic.ic_bss);
            c.shared = true;
            c.homeMac = htole32(IWX_FW_CMD_ID_AND_COLOR(home->in_id, home->in_color));
        } else {
            c.phy.channel = &sc->sc_ic.ic_channels[ch];
            c.phy.mld_config_valid = 1;
            c.phy.mld_width = IEEE80211_CHAN_WIDTH_20;
            c.phy.mld_center_freq = 0;
            err = check(hw->iwx_phy_ctxt_apply(sc, &phy, c.phy, 1, 1, 0));
            if (!err)
                c.phy = phy;
        }
    } else if (!(sc->sc_mld_phy_active & (1u << id))) {
        c.phy.channel = &sc->sc_ic.ic_channels[ch];
        c.phy.mld_config_valid = 1;
        c.phy.mld_width = IEEE80211_CHAN_WIDTH_20;
        err = check(hw->iwx_phy_ctxt_cmd(sc, &c.phy, 1, 1, IWX_FW_CTXT_ACTION_ADD, 0));
        if (!current()) return ENXIO;
        c.own = !err;
    }
    if (!err) {
        err = mac(IWX_FW_CTXT_ACTION_ADD);
        if (!current()) return ENXIO;
        c.mac = !err;
    }
    if (!err) {
        err = link(IWX_FW_CTXT_ACTION_ADD, 0, false);
        if (!current()) return ENXIO;
        c.link = !err;
    }
    if (!err && sc->sc_use_mld_api)
        err = link(IWX_FW_CTXT_ACTION_MODIFY, IWX_MLD_LINK_CONTEXT_MODIFY_RATES_INFO, false);
    if (!current()) return ENXIO;
    if (!err) {
        if (sc->sc_use_mld_api)
            err = link(IWX_FW_CTXT_ACTION_MODIFY, IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE, true);
        if (!current()) return ENXIO;
        c.active = !err;
        if (sc->sc_use_mld_api && !err)
            sc->sc_mld_resources.activate(identity.link, identity.owner, true);
    }
    if (!err) {
        err = station();
        if (!current()) return ENXIO;
        c.sta = !err;
    }
    auto add = [&](int tid, int &q) {
        if (!hw->iwx_nic_lock(sc))
            return EBUSY;
        int value = hw->iwx_tvqm_enable_txq(sc, tid, 0, IWX_DEFAULT_QUEUE_SIZE, stationID);
        hw->iwx_nic_unlock(sc);
        if (!current()) return ENXIO;
        // A revoked tune still needs its accepted queue ID for releaseContext.
        if (sc->sc_use_mld_api && value >= 0)
            q = value;
        if (check(0))
            return ENXIO;
        if (value < 0)
            return -value;
        if (!sc->sc_use_mld_api)
            q = value;
        return 0;
    };
    if (!err)
        err = add(IWX_MGMT_TID, c.mgmt);
    if (!err && unicast(owner))
        err = add(0, c.data);
    if (err || revoked) {
        if (!current()) return ENXIO;
        if (err == ETIMEDOUT && sc->sc_use_mld_api) {
            sc->sc_mld_resources.unwind(c.claim, true);
            return err;
        }
        revoked = true;
        releaseContext();
        return err ?: ENXIO;
    }
    return 0;
}

int ItlDisplayRadio::key(int index, const uint8_t *bytes) {
    if (!c.sta || index < 0 || index >= 4)
        return EINVAL;
    if (!(c.keys & (1u << index)) && !bytes)
        return 0;
    if ((c.keys & (1u << index)) && bytes)
        return EALREADY;
#ifdef AIRPORT_WCL
    if (pan) return panKey(index, bytes);
#endif
    if (ac) return acKey(index, bytes);
    if (!hw->com.sc_use_mld_api) {
        iwx_add_sta_key_cmd cmd = {};
        cmd.common.sta_id = stationID;
        // Keep the primary STA's offsets 0 and 1 intact.
        cmd.common.key_offset = 10 + index;
        cmd.common.key_flags = htole16(IWX_STA_KEY_FLG_CCM | IWX_STA_KEY_FLG_WEP_KEY_MAP |
            ((index << IWX_STA_KEY_FLG_KEYID_POS) & IWX_STA_KEY_FLG_KEYID_MSK) |
            (index ? IWX_STA_KEY_MULTICAST : 0) | (bytes ? 0 : IWX_STA_KEY_NOT_VALID));
        uint64_t seq = 0;
        if (bytes) {
            memcpy(cmd.common.key, bytes, 16);
            memcpy(&seq, bytes + 16, 6);
        }
        uint32_t status = IWX_ADD_STA_SUCCESS;
        int err = check(hw->iwx_send_cmd_pdu_status(&hw->com, IWX_ADD_STA_KEY, sizeof(cmd), &cmd, &status));
        explicit_bzero(&cmd, sizeof(cmd));
        if (err || status != IWX_ADD_STA_SUCCESS)
            return err ?: EIO;
        c.keys ^= 1u << index;
        for (auto &pn : c.pn[index])
            pn = seq;
        return 0;
    }
    iwx_mld_sec_key_cmd cmd = {};
    uint32_t flags = IWX_MLD_SEC_KEY_FLAG_CIPHER_CCMP;
    if (index)
        flags |= IWX_MLD_SEC_KEY_FLAG_MCAST_KEY;
    uint64_t seq = 0;
    if (bytes)
        memcpy(&seq, bytes + 16, 6);
    if (!iwx_fw::secKey(cmd, hw->iwx_lookup_cmd_ver(&hw->com, IWX_DATA_PATH_GROUP,
            IWX_MLD_SEC_KEY_CMD), !bytes, 1u << stationID, index, flags,
            bytes, 16, seq, 0))
        return ENOTSUP;
    int err = check(hw->iwx_send_cmd_pdu(&hw->com, IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_MLD_SEC_KEY_CMD), 0,
                                         sizeof(cmd), &cmd));
    explicit_bzero(&cmd, sizeof(cmd));
    if (!err) {
        c.keys ^= 1u << index;
        for (auto &pn : c.pn[index])
            pn = seq;
    }
    return err;
}

int ItlDisplayRadio::releaseContext() {
    if (!c.channel)
        return 0;
    if (check(0)) {
        invalidate();
        return 0;
    }
#ifdef AIRPORT_WCL
    if (pan) return panRelease();
#endif
    if (ac) return acRelease();
    auto sc = &hw->com;
    int err;
    auto &resources = sc->sc_mld_resources;
    const auto original = c.claim;
    auto live = [&]() { return !sc->sc_use_mld_api || resources.matches(original); };
    auto failed = [&](int status) {
        if (sc->sc_use_mld_api && resources.matches(original)) {
            auto token = original;
            resources.unwind(token, true);
        }
        return status;
    };
    if (c.sta) {
        auto &ledger = sc->sc_mld_resources;
        const auto owner = IwxMld::Role::Wfd;
        const auto parent = sc->sc_use_mld_api ? ledger.current<IwxMld::StaHandle>(stationID) :
            IwxMld::StaHandle{};
        if (c.mgmt >= 0 || c.data >= 0) {
            err = check(hw->iwx_flush_sta_tids(sc, stationID, 0xffff));
            if (!live()) return ENXIO;
            if (err) {
                if (sc->sc_use_mld_api) ledger.quarantinePeerQueues(parent, owner);
                return failed(err);
            }
        }
        for (int i = 0; i < 4; ++i)
            if ((err = key(i, nullptr)))
                return err;
        auto drop = [&](int q, int tid, bool &removed) {
            if (q < 0 || removed)
                return 0;
            auto &ring = sc->txq[q];
            AbsoluteTime deadline;
            clock_interval_to_deadline(2000, kMillisecondScale, (uint64_t *)&deadline);
            while (ring.queued) {
                const auto sleeping = c.claim;
                int result = gate->commandSleep(&ring.queued, deadline, THREAD_UNINT);
                if (sc->sc_use_mld_api && !sc->sc_mld_resources.matches(sleeping))
                    return ENXIO;
                if (check(0))
                    return ENXIO;
                if (result != THREAD_AWAKENED && ring.queued)
                    return EBUSY;
            }
            if (!sc->sc_use_mld_api)
                return 0; // REMOVE_STA releases legacy TVQM queues.
            const auto queue = ledger.current<IwxMld::TxqHandle>(q);
            if (ledger.checkPeerQueue(parent, owner, queue, tid) != IwxMld::Result::Ok ||
                ledger.beginRelease(queue, owner) != IwxMld::Result::Ok)
                return EBUSY;
            int e = check(hw->iwx_mld_queue_cmd(sc, 1u << stationID, tid, 1, 0, 0, 0, nullptr, nullptr));
            if (!live()) return ENXIO;
            if (e || ledger.confirmRelease(queue, owner) != IwxMld::Result::Ok) {
                ledger.quarantinePeerQueues(parent, owner);
                return e ? e : EBUSY;
            }
            removed = !e;
            return e;
        };
        if (!live()) return ENXIO;
        if ((err = drop(c.data, 0, c.dataRemoved))) return failed(err);
        if (!live()) return ENXIO;
        if ((err = drop(c.mgmt, IWX_MGMT_TID, c.mgmtRemoved))) return failed(err);
        if (!live()) return ENXIO;
        if (sc->sc_use_mld_api) {
            if (ledger.canRemoveStation(parent, owner) != IwxMld::Result::Ok)
                return failed(EBUSY);
            iwx_mld_mvm_remove_sta_cmd s = {};
            if (!iwx_fw::staRemove(s, hw->iwx_lookup_cmd_ver(sc,
                    IWX_MAC_CONF_GROUP, IWX_MLD_STA_REMOVE_CMD), stationID))
                err = ENOTSUP;
            else
                err = check(hw->iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP,
                    IWX_MLD_STA_REMOVE_CMD), 0, sizeof(s), &s));
        } else {
            iwx_rm_sta_cmd s = {};
            s.sta_id = stationID;
            err = check(hw->iwx_send_cmd_pdu(sc, IWX_REMOVE_STA, 0, sizeof(s), &s));
        }
        if (!live()) return ENXIO;
        if (err) {
            if (sc->sc_use_mld_api) ledger.markUncertain(parent, owner);
            return failed(err);
        }
        c.sta = false;
        if (c.data >= 0)
            hw->iwx_free_tx_ring(sc, &sc->txq[c.data]);
        if (c.mgmt >= 0)
            hw->iwx_free_tx_ring(sc, &sc->txq[c.mgmt]);
        c.data = c.mgmt = -1;
    }
    if (c.active && sc->sc_use_mld_api) {
        if ((err = link(IWX_FW_CTXT_ACTION_MODIFY, IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE, false)))
            return failed(err);
        if (!live()) return ENXIO;
        c.active = false;
    }
    if (c.link) {
        if ((err = link(IWX_FW_CTXT_ACTION_REMOVE, 0, false)))
            return failed(err);
        if (!live()) return ENXIO;
        c.link = false;
    }
    if (c.mac) {
        if ((err = mac(IWX_FW_CTXT_ACTION_REMOVE)))
            return failed(err);
        if (!live()) return ENXIO;
        c.mac = false;
    }
    if (c.own && sc->sc_use_mld_api &&
        resources.modifyPhy(original.phy, original.owner) != IwxMld::Result::Ok) return failed(EBUSY);
    if (c.own && (err = check(hw->iwx_phy_ctxt_cmd(sc, &c.phy, 1, 1, IWX_FW_CTXT_ACTION_REMOVE, 0))))
        return failed(err);
    if (!live()) return ENXIO;
    if (sc->sc_use_mld_api) {
        resources.unwind(c.claim, false);
        c = {};
        err = resources.drainStation([&](unsigned i) {
            return hw->iwx_phy_ctxt_cmd(sc, &sc->sc_phyctxt[i], 1, 1, IWX_FW_CTXT_ACTION_REMOVE, 0);
        });
        return err;
    }
    c = {};
#ifdef AIRPORT_WCL
    iwx_airtime::reevaluate(sc);
#endif
    return 0;
}

int ItlDisplayRadio::request(const wfd_packet &in, wfd_packet &out) {
    auto sc = hw ? &hw->com : nullptr;
    auto &ic = hw ? hw->com.sc_ic : ac ? ac->com.sc_ic : pan->com.sc_ic;
    if (in.op == WFD_RELEASE) {
        revoked = true;
        return releaseContext();
    }
    if ((sc && (sc->sc_flags & (IWX_FLAG_RFKILL | IWX_FLAG_SHUTDOWN | IWX_FLAG_INIT_HW | IWX_FLAG_HW_ERR))) ||
        (ac && (ac->com.sc_flags & (IWM_FLAG_RFKILL | IWM_FLAG_SHUTDOWN | IWM_FLAG_HW_ERR))) ||
        !(ic.ic_ac.ac_if.if_flags & IFF_RUNNING))
        return ENXIO;
    if (in.op == WFD_OPEN) {
        if (!ic.ic_bss || !unicast(ic.ic_myaddr))
            return EBUSY;
        if (c.channel && (!revoked || releaseContext()))
            return EBUSY;
        if (ac && !ac->displayNode) {
            ac->displayNode = (iwm_node *)ac->iwm_node_alloc(&ic);
            if (!ac->displayNode) return ENOMEM;
            ac->displayNode->in_ni.ni_refcnt = 1;
            ac->displayNode->in_ni.ni_ic = &ic;
            ac->displayNode->in_sta_id = IWM_WFD_STA_ID;
            ac->displayNode->in_ni.ni_txmcs = -1;
        }
        if (!events)
            events = (wfd_packet *)IOMalloc(depth * sizeof(wfd_packet));
        if (!events)
            return ENOMEM;
        head = count = 0;
        revoked = false;
        memcpy(local, ic.ic_myaddr, 6);
        local[0] |= 2;
        local[5] ^= 0x80;
        memcpy(out.addr, local, 6);
        memset(peer, 0, 6);
        for (unsigned i = 1; i <= 165; ++i) {
            int p = phy(i);
            if (p < 0)
                continue;
            if ((sc && sc->sc_use_mld_api) ? (sc->sc_mld_phy_active & (1u << p)) : p == 0)
                out.channel = i;
            out.bytes[out.size++] = i;
        }
        return out.size ? 0 : EBUSY;
    }
    if (!events || revoked || (c.channel && check(0)))
        return ENXIO;
    switch (in.op) {
    case WFD_SELECT:
        if (!unicast(in.addr) || unicast(peer) || equal(in.addr, local))
            return EINVAL;
        memcpy(peer, in.addr, 6);
        return 0;
    case WFD_TUNE:
        return tune(in.channel, zero);
    case WFD_JOIN:
        if (!unicast(peer) || !unicast(in.addr) || equal(in.addr, local) || !ic.ic_bss ||
            equal(in.addr, ic.ic_bss->ni_bssid))
            return EINVAL;
        return tune(in.channel, in.addr);
    case WFD_ASSOCIATED:
        if (!unicast(c.owner) || !in.aid || in.aid > 2007 || !c.sta)
            return EINVAL;
        c.aid = in.aid;
        if (pan) return 0; // WIPAN uses the standalone software-protected PAN context.
        if (sc && sc->sc_use_mld_api) {
            if (int err = station())
                return err;
            if (c.tx.negotiated(c.aid)) {
                if (int err = link(IWX_FW_CTXT_ACTION_MODIFY, IWX_MLD_LINK_CONTEXT_MODIFY_QOS_PARAMS, true))
                    return err;
            }
        }
        return mac(IWX_FW_CTXT_ACTION_MODIFY);
    case WFD_KEY:
        if (!c.aid || (in.size != 22 && in.size))
            return EINVAL;
        return key(in.flags, in.size ? in.bytes : nullptr);
    case WFD_SEND:
        if (!pan && c.active && !c.aid && unicast(c.owner) && in.size >= 28 &&
            in.bytes[0] == 0 && equal(in.bytes + 4, c.owner) && equal(in.bytes + 10, local) &&
            equal(in.bytes + 16, c.owner)) {
            // Reuse the reply buffer rather than putting a second frame on the kernel stack.
            auto abi = out.version;
            out = in;
            bool offered = c.tx.offer(out.bytes, out.size, sizeof(out.bytes));
            int err = send(offered ? out : in);
            if (err) c.tx = {};
            memset(&out, 0, sizeof(out));
            out.version = abi;
            return err;
        }
        return send(in);
    case WFD_RECV:
        if (count) {
            out = events[head];
            head = (head + 1) % depth;
            --count;
        }
        return 0;
    default:
        return EINVAL;
    }
}

void ItlDisplayRadio::post(const uint8_t *b, size_t n, bool status, bool ok) {
    if (count == depth || n > sizeof(events->bytes) || revoked || !events)
        return;
    auto &ev = events[(head + count++) % depth];
    memset(&ev, 0, sizeof(ev));
    ev.version = WFD_ABI;
    ev.op = status ? WFD_ACK : WFD_FRAME;
    ev.token = status ? c.ack : 0;
    ev.flags = ok;
    ev.channel = c.channel;
    ev.size = n;
    if (n)
        memcpy(ev.bytes, b, n);
}

bool ItlDisplayRadio::completion(int qid, int slot, bool ok) {
    if (!c.channel || (qid != c.data && qid != c.mgmt))
        return false;
    if (qid == c.data && c.keys && c.tx.negotiated(c.aid))
        c.tx.completed(ok);
    if (qid == c.mgmt && c.ack && slot == c.ackSlot) {
        post(nullptr, 0, true, ok);
        c.ack = 0;
    }
    return true;
}

bool ItlDisplayRadio::receive(const uint8_t *b, size_t n, uint32_t status, uint8_t channel) {
    if (!c.active || n < 24 || channel != c.channel || revoked || check(0))
        return false;
    bool ours = equal(b + 4, local);
    if (!ours && !equal(b + 4, broadcast))
        return false;
    if (b[0] == 0x50 || b[0] == 0x80 || b[0] == 0x40) {
        // Copy only Wi-Fi Direct advertisements, and leave normal scans untouched.
        size_t i = b[0] == 0x40 ? 24 : 36;
        while (i + 2 <= n && i + 2 + b[i + 1] <= n) {
            if (b[i] == 221 && b[i + 1] >= 4 && !memcmp(b + i + 2, "\x50\x6f\x9a\x09", 4)) {
                post(b, n, false);
                break;
            }
            i += 2 + b[i + 1];
        }
        return ours;
    }
    if (b[0] == 0xd0 && ours && equal(b + 10, peer) && p2p(b + 24, n - 24)) {
        post(b, n, false);
        return true;
    }
    if (!unicast(c.owner) || !equal(b + 10, c.owner))
        return ours;
        if (!c.aid && b[0] == 0x10 && equal(b + 16, c.owner))
            c.tx.response(b, n);
    if (ours && (b[0] == 0xb0 || b[0] == 0x10 || b[0] == 0xc0 || b[0] == 0xa0)) {
        post(b, n, false);
        return true;
    }
    if (!c.aid || (b[0] != 8 && b[0] != 0x88) || (b[1] & 7) != 2 || (b[22] & 15))
        return ours;
    unsigned h = b[0] == 8 ? 24 : 26;
    if (n < h + 8 || (h == 26 && (b[24] & 0x80)) || (b[1] & 0x80))
        return ours;
    bool secure = b[1] & 0x40;
#ifdef AIRPORT_WCL
    if (pan && secure)
        return panData(b, n, h, ours);
#endif
    if (secure) {
        const auto required = IWX_RX_MPDU_RES_STATUS_DEC_DONE | IWX_RX_MPDU_RES_STATUS_MIC_OK;
        if (n < h + 16 || (status & required) != required ||
            (status & IWX_RX_MPDU_RES_STATUS_SEC_ENC_MSK) != IWX_RX_MPDU_RES_STATUS_SEC_CCM_ENC)
            return ours;
        auto iv = b + h;
        unsigned id = iv[3] >> 6;
        if (!(c.keys & (1u << id)) || (ours != (id == 0)))
            return ours;
        uint64_t pn = iv[0] | (uint64_t(iv[1]) << 8);
        for (int i = 4; i < 8; ++i)
            pn |= uint64_t(iv[i]) << ((i - 2) * 8);
        auto &last = c.pn[id][h == 24 ? 16 : b[24] & 15];
        if (pn <= last)
            return ours;
        last = pn;
        h += 8;
    }
    if (memcmp(b + h, "\xaa\xaa\x03\0\0\0", 6))
        return ours;
    auto type = b[h + 6] * 256 + b[h + 7];
    if ((ours && type == 0x888e) || (secure && (type == 0x800 || type == 0x806)))
        post(b, n, false);
    return true;
}

int ItlDisplayRadio::send(const wfd_packet &in) {
    auto b = in.bytes;
    unsigned n = in.size;
    if (!c.active || c.channel != in.channel || n < 26 || !equal(b + 10, local) ||
        c.dataRemoved || c.mgmtRemoved)
        return EINVAL;
    bool data = b[0] == 8, secure = false;
    if (data) {
        if (n < 32 || !c.aid || !equal(b + 4, c.owner) ||
            (!equal(b + 16, c.owner) && !equal(b + 16, broadcast)) || memcmp(b + 24, "\xaa\xaa\x03\0\0\0", 6))
            return EINVAL;
        int type = b[30] * 256 + b[31];
        secure = type != 0x888e || in.flags;
        if (type != 0x888e && type != 0x800 && type != 0x806)
            return EINVAL;
        if (secure && !(c.keys & 1))
            return EACCES;
    } else if (b[0] == 0x40) {
        if (!equal(b + 4, broadcast) || !equal(b + 16, broadcast) || n < 33 || b[24] || b[25] < 7 ||
            b[25] > 32 || n < 26u + b[25] || memcmp(b + 26, "DIRECT-", 7))
            return EINVAL;
    } else if (b[0] == 0x50) {
        if (n < 36 || !equal(b + 4, peer) || !unicast(peer) || !equal(b + 16, local))
            return EINVAL;
    } else if (b[0] == 0xd0) {
        if (!unicast(peer) || !equal(b + 4, peer) || !p2p(b + 24, n - 24) ||
            (!equal(b + 16, peer) && !equal(b + 16, local) && !equal(b + 16, broadcast)))
            return EINVAL;
    } else if (!unicast(c.owner) || !equal(b + 4, c.owner) || !equal(b + 16, c.owner) ||
               !((b[0] == 0xb0 && n == 30 && !memcmp(b + 24, "\0\0\1\0\0\0", 6)) ||
                 (b[0] == 0 && n >= 37 && !b[28] && !memcmp(b + 30, "DIRECT-", 7))))
        return EINVAL;
#ifdef AIRPORT_WCL
    if (pan) return panSend(in, data, secure);
#endif
    if (ac) return acSend(in, data, secure);
    auto sc = &hw->com;
    if (!sc->sc_ic.ic_bss) return ENXIO;
    int q = data ? c.data : c.mgmt;
    if (q <= 0 || q >= (int)nitems(sc->txq))
        return ENXIO;
    auto ring = &sc->txq[q];
    const int idx = ring->cur & (ring->ring_count - 1);
    if (!ring->ring_count || !ring->desc || (!ring->cmd && !ring->cmd_pages) ||
        ring->queued >= ring->hi_mark || (!data && ring->queued) || ring->data[idx].m)
        return EBUSY;
    auto txd = &ring->data[idx];
    mbuf_t m = nullptr;
    unsigned chunks = 1;
    if (mbuf_allocpacket(MBUF_DONTWAIT, n - 24, &chunks, &m) || !m)
        return ENOMEM;
    if (mbuf_copyback(m, 0, n - 24, b + 24, MBUF_DONTWAIT)) {
        mbuf_freem(m);
        return ENOMEM;
    }
    IOPhysicalSegment segs[IWX_TFH_NUM_TBS - 2];
    int count = bus_dmamap_packet(txd->map, m, segs, nitems(segs), false);
    if (!count) {
        mbuf_freem(m);
        return ENOMEM;
    }
    auto cmd = iwx_tx_cmd_slot(ring, idx);
    cmd->hdr.cmd = IWX_TX_CMD;
    cmd->hdr.group_id = 0;
    cmd->hdr.qid = q;
    cmd->hdr.idx = idx;
    const uint32_t flags = IWX_TX_FLAGS_CMD_RATE | (secure ? 0 : IWX_TX_FLAGS_ENCRYPT_DIS);
    auto version = hw->iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_TX_CMD);
    uint32_t rate = (1u << sc->sc_mgmt_last_antenna_idx) << IWX_RATE_MCS_ANT_POS;
    if (secure && version != IWX_FW_CMD_VER_UNKNOWN && c.tx.negotiated(c.aid) && c.tx.supported) {
        rate |= (version > 8 ? IWX_RATE_MCS_HT_MSK : IWX_RATE_MCS_HT_MSK_V1) | c.tx.mcs;
    } else if (version > 8 && version != IWX_FW_CMD_VER_UNKNOWN)
        rate |= IWX_RATE_MCS_LEGACY_OFDM_MSK | (secure ? hw->iwx_rate2idx(48) : 0);
    else
        rate |= secure ? IWX_RATE_24M_PLCP : IWX_RATE_6M_PLCP;
    unsigned txSize;
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210) {
        auto tx = (iwx_tx_cmd_gen3 *)cmd->data;
        txSize = sizeof(*tx);
        memset(tx, 0, txSize);
        tx->len = htole16(n);
        tx->offload_assist = htole32(itlTxOffloadHeader(24, false));
        tx->flags = htole16(flags);
        tx->rate_n_flags = htole32(rate);
    } else {
        auto tx = (iwx_tx_cmd_gen2 *)cmd->data;
        txSize = sizeof(*tx);
        memset(tx, 0, txSize);
        tx->len = htole16(n);
        tx->offload_assist = htole16(itlTxOffloadHeader(24, false));
        tx->flags = htole32(flags);
        tx->rate_n_flags = htole32(rate);
    }
    auto header = (uint8_t *)cmd->data + txSize;
    memcpy(header, b, 24);
    header[1] = data ? (secure ? 0x41 : 1) : 0;
    header[2] = header[3] = 0;
    uint16_t seq = htole16((c.seq++ & 0xfff) << 4);
    memcpy(header + 22, &seq, 2);
    auto desc = &ring->desc[idx];
    memset(desc, 0, sizeof(*desc));
    desc->num_tbs = htole16(count + 2);
    auto set = [&](int i, uint64_t address, unsigned length) {
        address = htole64(address);
        memcpy(&desc->tbs[i].addr, &address, sizeof(address));
        desc->tbs[i].tb_len = htole16(length);
    };
    set(0, txd->cmd_paddr, IWX_FIRST_TB_SIZE);
    set(1, txd->cmd_paddr + IWX_FIRST_TB_SIZE,
        _ALIGN(sizeof(iwx_cmd_header) + txSize + 24 - IWX_FIRST_TB_SIZE, 4));
    for (int i = 0; i < count; ++i)
        set(i + 2, segs[i].location, (unsigned)segs[i].length);
    txd->m = m;
    txd->ic = &sc->sc_ic;
    txd->in = (iwx_node *)ieee80211_ref_node(sc->sc_ic.ic_bss);
    txd->type = b[0] & IEEE80211_FC0_TYPE_MASK;
    if (!data) {
        c.ack = in.token;
        c.ackSlot = idx;
    }
    hw->iwx_tx_update_byte_tbl(sc, ring, idx, n, count + 2);
    ring->cur = (ring->cur + 1) % hw->getTxQueueSize();
    ring->queued++;
    IWX_WRITE(sc, IWX_HBUS_TARG_WRPTR, q << 16 | ring->cur);
    return 0;
}

void ItlIwm::wfdAttach(IOPCIDevice *pci) { ItlDisplayRadio::publish(pci, getMainCommandGate(), nullptr, this); }
void ItlIwm::wfdDetach() { displayRadio->unpublish(); }
void ItlIwm::wfdReset() { displayRadio->invalidate(); }
int ItlIwm::wfdYield() { return displayRadio->yieldRadio(); }
bool ItlIwx::wfdReserved(const struct ieee80211com *awdl) const {
    return displayRadio && displayRadio->reserved(awdl);
}
bool ItlIwm::wfdCompletion(int q, int slot, bool ok) { return displayRadio->completion(q, slot, ok); }
bool ItlIwm::wfdReceive(const uint8_t *frame, size_t len, uint32_t status, uint8_t channel) {
    return displayRadio->receive(frame, len, status, channel);
}

void ItlIwx::wfdAttach(IOPCIDevice *pci) { ItlDisplayRadio::publish(pci, getMainCommandGate(), this, nullptr); }
void ItlIwx::wfdDetach() { displayRadio->unpublish(); }
void ItlIwx::wfdReset() { displayRadio->invalidate(); }
int ItlIwx::wfdYield() { return displayRadio->yieldRadio(); }
bool ItlIwm::wfdReserved(const struct ieee80211com *awdl) const {
    return displayRadio && displayRadio->reserved(awdl);
}
int ItlIwm::wfdMcs() const {
    if (!displayRadio) return -1;
    const auto &c = displayRadio->c;
    return c.keys && c.tx.negotiated(c.aid) && c.tx.supported ? c.tx.mcs : -1;
}
bool ItlIwx::wfdCompletion(int q, int slot, bool ok) { return displayRadio->completion(q, slot, ok); }
bool ItlIwx::wfdReceive(const uint8_t *frame, size_t len, uint32_t status, uint8_t channel) {
    return displayRadio->receive(frame, len, status, channel);
}

#include "../hal_iwm/ItlIwmWFD.inc"
#ifdef AIRPORT_WCL
#include "../hal_iwn/ItlIwnWFD.inc"
#endif
#endif
