#pragma once
#include "ItlFtm.hpp"

// Pairwise RSN on the AWDL addresses. Only the ranging engine receives this TK.
// The STA/SoftAP node and its replay counters belong to a different association.
struct ItlRangingExchange {
    enum class State : uint8_t { Empty, WaitM1, WaitM2, WaitM3, WaitM4, SendM4, Ready, Failed };
    State state;
    uint8_t local[6], peer[6], pmk[32], anonce[32], snonce[32];
    ieee80211_ptk ptk;
    uint64_t replay, deadline, nextTx;
    uint8_t channel;
    bool authenticator, repeatM4, transmitted;

    static constexpr unsigned MaxData = 256;
    static constexpr unsigned Header = sizeof(ieee80211_eapol_key);
    static_assert(Header == 99, "EAPOL-Key header");
    static constexpr uint16_t Pair = EAPOL_KEY_PAIRWISE | EAPOL_KEY_DESC_V2;
    static constexpr uint16_t M1 = Pair | EAPOL_KEY_KEYACK;
    static constexpr uint16_t M2 = Pair | EAPOL_KEY_KEYMIC;
    static constexpr uint16_t M3 = M1 | EAPOL_KEY_INSTALL | EAPOL_KEY_KEYMIC |
                                    EAPOL_KEY_SECURE | EAPOL_KEY_ENCRYPTED;
    static constexpr uint16_t M4 = M2 | EAPOL_KEY_SECURE;

    static const uint8_t *rsn()
    {
        // IEEE 802.11 RSNE: CCMP-128 group/pairwise, pre-shared PMK.
        static const uint8_t ie[] = {48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
        return ie;
    }

    static uint8_t digit(uint8_t c)
    {
        return c <= '9' ? c - '0' : (c | 32) - 'a' + 10;
    }

    void start(const uint8_t *source, const uint8_t *address, const uint8_t *hex,
               bool auth, uint64_t now)
    {
        ItlFtm::erase(this, sizeof(*this));
        memcpy(local, source, 6);
        memcpy(peer, address, 6);
        for (unsigned i = 0; i < sizeof(pmk); ++i)
            pmk[i] = (digit(hex[2*i]) << 4) | digit(hex[2*i+1]);
        authenticator = auth;
        deadline = now + 5000000;
        if (auth) {
            arc4random_buf(anonce, sizeof(anonce));
            arc4random_buf(&replay, sizeof(replay));
            replay >>= 1;
            state = State::WaitM2;
        } else {
            arc4random_buf(snonce, sizeof(snonce));
            state = State::WaitM1;
        }
    }

    bool pending() const
    {
        return state != State::Empty && state != State::Ready && state != State::Failed;
    }

    bool wantsTx(uint64_t now) const
    {
        return now < deadline && now >= nextTx &&
            (state == State::WaitM2 || state == State::WaitM3 || state == State::WaitM4 ||
             state == State::SendM4 || repeatM4);
    }

    // Called only for a live TX opportunity. A failed queue submission can retry.
    size_t compose(ieee80211com *ic, uint8_t *out)
    {
        const uint16_t info = state == State::WaitM2 ? M1 : state == State::WaitM3 ? M2 :
                              state == State::WaitM4 ? M3 : M4;
        auto *k = reinterpret_cast<ieee80211_eapol_key *>(out);
        memset(out, 0, Header + 32);
        k->version = 2;
        k->type = EAPOL_KEY;
        k->desc = EAPOL_KEY_DESC_IEEE80211;
        BE_WRITE_2(k->info, info);
        if (authenticator) {
            ++replay;
            BE_WRITE_2(k->keylen, 16);
            memcpy(k->nonce, anonce, sizeof(anonce));
        } else if (info == M2) {
            memcpy(k->nonce, snonce, sizeof(snonce));
        }
        BE_WRITE_8(k->replaycnt, replay);
        if (info == M2 || info == M3) {
            memcpy(out + Header, rsn(), 22);
            BE_WRITE_2(k->paylen, 22);
        }
        BE_WRITE_2(k->len, Header - 4 + BE_READ_2(k->paylen));
        if (info == M3)
            ieee80211_eapol_key_encrypt(ic, k, ptk.kek, 16, EAPOL_KEY_MIC_LEN);
        if (info != M1)
            ieee80211_eapol_key_mic(k, ptk.kck, IEEE80211_AKM_PSK);
        return 4 + BE_READ_2(k->len);
    }

    void sent(uint64_t now)
    {
        transmitted = true;
        nextTx = authenticator ? now + 250000 : deadline;
        repeatM4 = false;
    }

    // Validate the complete outer and key-data lengths before net80211 reads them.
    bool receive(uint8_t *frame, size_t size, uint64_t now)
    {
        if (size < Header || size > Header + MaxData || now >= deadline)
            return false;
        auto *k = reinterpret_cast<ieee80211_eapol_key *>(frame);
        if ((k->version != 1 && k->version != 2) || k->type != EAPOL_KEY ||
            k->desc != EAPOL_KEY_DESC_IEEE80211 || BE_READ_2(k->len) != size - 4 ||
            BE_READ_2(k->paylen) != size - Header)
            return false;
        const uint16_t info = BE_READ_2(k->info);
        const uint16_t keylen = BE_READ_2(k->keylen);
        if (info != M1 && !transmitted)
            return false;
        const uint64_t counter = BE_READ_8(k->replaycnt);
        static const uint8_t zero[32] = {};
        if ((state == State::WaitM1 || state == State::WaitM3) && info == M1) {
            if (keylen != 16 || !memcmp(k->nonce, zero, 32) ||
                (state == State::WaitM3 && (counter <= replay || memcmp(anonce, k->nonce, 32))))
                return false;
            replay = counter;
            memcpy(anonce, k->nonce, 32);
            ieee80211_derive_ptk(IEEE80211_AKM_PSK, pmk, sizeof(pmk), peer, local, anonce, snonce, &ptk);
            state = State::WaitM3;
        } else if (state == State::WaitM2 && info == M2) {
            if (counter != replay || (keylen && keylen != 16) || !memcmp(k->nonce, zero, 32) ||
                !memcmp(k->nonce, anonce, 32) || size != Header + 22 || memcmp(frame + Header, rsn(), 22))
                return false;
            ieee80211_derive_ptk(IEEE80211_AKM_PSK, pmk, sizeof(pmk), local, peer, anonce, k->nonce, &ptk);
            if (ieee80211_eapol_key_check_mic(k, ptk.kck, IEEE80211_AKM_PSK)) {
                ItlFtm::erase(&ptk, sizeof(ptk));
                return false;
            }
            state = State::WaitM4;
        } else if ((state == State::WaitM3 || (state == State::Ready && !authenticator)) && info == M3) {
            if (counter <= replay || keylen != 16 || memcmp(k->nonce, anonce, 32) ||
                size < Header + 32 || ieee80211_eapol_key_check_mic(k, ptk.kck, IEEE80211_AKM_PSK) ||
                ieee80211_eapol_key_decrypt(k, ptk.kek, 16, EAPOL_KEY_MIC_LEN) ||
                memcmp(frame + Header, rsn(), 22))
                return false;
            replay = counter;
            if (state == State::Ready)
                repeatM4 = true; // A lost M4 must not reinstall the temporal key.
            else
                state = State::SendM4;
        } else if (state == State::WaitM4 && info == M4) {
            if (counter != replay || size != Header || (keylen && keylen != 16) ||
                memcmp(k->nonce, zero, 32) || ieee80211_eapol_key_check_mic(k, ptk.kck, IEEE80211_AKM_PSK))
                return false;
            state = State::Ready;
        } else {
            return false;
        }
        transmitted = false;
        nextTx = 0;
        return true;
    }
};
