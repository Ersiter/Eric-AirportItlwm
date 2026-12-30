// The existing Intel PAN transport schedules only on the infrastructure
// channel. Never retune that PHY or change the command queue layout.
void ItlIwn::wfdAttach(IOPCIDevice *pci) {
    ItlDisplayRadio::publish(pci, getMainCommandGate(), nullptr, nullptr, this);
}
void ItlIwn::wfdDetach() { displayRadio->unpublish(); }
void ItlIwn::wfdReset() { displayRadio->invalidate(); }
int ItlIwn::wfdYield() { return displayRadio->yieldRadio(); }
bool ItlIwn::wfdReserved(const struct ieee80211com *awdl) const {
    return displayRadio && displayRadio->reserved(awdl);
}
bool ItlIwn::wfdCompletion(int q, int slot, bool ok) { return displayRadio->completion(q, slot, ok); }
bool ItlIwn::wfdReceive(const uint8_t *b, size_t n, uint8_t channel) {
    return displayRadio->receive(b, n, 0, channel);
}

int ItlDisplayRadio::panPhy(uint8_t ch) {
    auto &sc = pan->com;
    auto &ic = sc.sc_ic;
    if ((ch != 1 && ch != 6 && ch != 11) || ch != sc.rxon.chan ||
        ic.ic_state != IEEE80211_S_RUN || ic.ic_opmode != IEEE80211_M_STA ||
        ic.ic_wcl_join_requested || ic.ic_awdl_transfer_busy || ic.ic_awdl_airdrop_active ||
        ic.ic_awdl_want_data || ic.ic_awdl_tx_pending || !ic.ic_bss ||
        ((ic.ic_flags & IEEE80211_F_RSNON) && !ic.ic_bss->ni_port_valid) ||
        sc.pan_requested || sc.pan_task_pending || sc.pan_configured || sc.pan_infra_pending ||
        sc.pan_deactivation_pending || sc.pan_cleanup_failed ||
        !ItlSapPreferredChannel(&ic, ch, false, 0))
        return -1;
    return 0;
}

int ItlDisplayRadio::panTune(uint8_t ch, const uint8_t *owner) {
    auto &sc = pan->com;
    if (panPhy(ch) < 0 || (sc.sc_flags & (IWN_FLAG_SCANNING | IWN_FLAG_BGSCAN)))
        return EBUSY;
    int err = releaseContext();
    if (err || revoked || panPhy(ch) < 0)
        return err ?: EBUSY;
    c.channel = ch;
    c.mgmt = c.data = IWN_PAN_DATA_QUEUE;
    memcpy(c.owner, owner, 6);
    err = check(pan->panStart(local, unicast(owner) ? owner : broadcast));
    if (err || revoked) {
        revoked = true;
        releaseContext();
        return err ?: ENXIO;
    }
    c.active = c.sta = true;
    return 0;
}

int ItlDisplayRadio::panKey(int index, const uint8_t *bytes) {
    auto &key = panKeys[index];
    auto &ic = pan->com.sc_ic;
    if (!bytes) {
        ieee80211_ccmp_delete_key(&ic, &key);
        explicit_bzero(&key, sizeof(key));
        c.keys &= ~(1u << index);
        return 0;
    }
    key.k_id = index;
    key.k_cipher = IEEE80211_CIPHER_CCMP;
    key.k_flags = IEEE80211_KEY_SWCRYPTO | (index ? IEEE80211_KEY_GROUP : 0);
    key.k_len = 16;
    memcpy(key.k_key, bytes, 16);
    uint64_t seq = 0;
    memcpy(&seq, bytes + 16, 6);
    for (int i = 0; i < IEEE80211_NUM_TID; ++i)
        key.k_rsc[i] = seq;
    int err = ieee80211_ccmp_set_key(&ic, &key);
    if (err)
        explicit_bzero(&key, sizeof(key));
    else
        c.keys |= 1u << index;
    return err;
}

int ItlDisplayRadio::panRelease() {
    c.active = false;
    for (int i = 0; i < 4; ++i)
        if (c.keys & (1u << i)) panKey(i, nullptr);
    int err = check(pan->panStop());
    if (!err) {
        pan->displayPAN = false;
        c = {};
    }
    return err;
}

static mbuf_t panCopy(const uint8_t *b, size_t n) {
    mbuf_t m = nullptr;
    unsigned segments = 1;
    if (mbuf_allocpacket(MBUF_DONTWAIT, n, &segments, &m) || !m)
        return nullptr;
    if (mbuf_copyback(m, 0, n, b, MBUF_DONTWAIT)) {
        mbuf_freem(m);
        return nullptr;
    }
    return m;
}

bool ItlDisplayRadio::panData(const uint8_t *b, size_t n, unsigned hdr, bool ours) {
    if (n < hdr + 24 || n > sizeof(events->bytes) || count == depth) return ours;
    const unsigned id = b[hdr + 3] >> 6;
    if (!(c.keys & (1u << id)) || ours != (id == 0)) return ours;
    mbuf_t m = panCopy(b, n);
    if (!m) return true;
    m = ieee80211_ccmp_decrypt(&pan->com.sc_ic, m, &panKeys[id]);
    if (!m) return true;
    // Match the hardware RX ABI: original header and IV, authenticated
    // plaintext payload, no MIC. Do not expose unverified frames.
    auto &ev = events[(head + count) % depth];
    const size_t body = mbuf_pkthdr_len(m) - hdr;
    if (body >= 8 && body <= sizeof(ev.bytes) - hdr - 8) {
        memset(&ev, 0, sizeof(ev));
        memcpy(ev.bytes, b, hdr + 8);
        auto llc = ev.bytes + hdr + 8;
        if (!mbuf_copydata(m, hdr, body, llc) && !memcmp(llc, "\xaa\xaa\x03\0\0\0", 6)) {
            const unsigned type = (llc[6] << 8) | llc[7];
            if ((ours && type == 0x888e) || type == 0x800 || type == 0x806) {
                ev.version = WFD_ABI;
                ev.op = WFD_FRAME;
                ev.channel = c.channel;
                ev.size = hdr + 8 + body;
                ++count;
            }
        }
    }
    mbuf_freem(m);
    return true;
}

int ItlDisplayRadio::panSend(const wfd_packet &in, bool data, bool secure) {
    auto &sc = pan->com;
    auto &ic = sc.sc_ic;
    auto &ring = sc.txq[IWN_PAN_DATA_QUEUE];
    if (panPhy(c.channel) < 0 || (!data && ring.queued) || ring.queued >= IWN_TX_RING_HIMARK ||
        (sc.sc_flags & (IWN_FLAG_SCANNING | IWN_FLAG_BGSCAN)))
        return EBUSY;
    mbuf_t m = panCopy(in.bytes, in.size);
    if (!m) return ENOMEM;
    auto b = (uint8_t *)mbuf_data(m);
    b[1] = data ? (secure ? 0x41 : 1) : 0;
    b[2] = b[3] = 0;
    uint16_t seq = htole16((c.seq++ & 0xfff) << 4);
    memcpy(b + 22, &seq, 2);
    if (secure) {
        m = ieee80211_ccmp_encrypt(&ic, m, &panKeys[0]);
        if (!m) return EIO;
    }
    auto ni = ieee80211_ref_node(ic.ic_bss);
    int slot = ring.cur;
    int err = pan->iwn_tx(&sc, m, ni, true);
    if (err)
        ieee80211_release_node(&ic, ni);
    else if (!data) {
        c.ack = in.token;
        c.ackSlot = slot;
    }
    return err;
}
