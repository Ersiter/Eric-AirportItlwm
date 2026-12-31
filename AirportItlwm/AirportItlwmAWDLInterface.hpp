//
//  AirportItlwmAWDLInterface.hpp
//  AirportItlwm
//
//  awdl0 for macOS 14-27: the IO80211AWDLProtocol interface, a host-side availability-window timeline,
//  listen/transmit on Intel P2P Device dwells and a data path.
//  The contract was reverse-engineered from the macOS 26 IO80211Family and AppleBCMWLAN kexts.
//

#ifndef AirportItlwmAWDLInterface_hpp
#define AirportItlwmAWDLInterface_hpp

#ifdef ITL_AWDL_TARGET

#include <Airport/Apple80211.h>
#if __IO80211_TARGET == __MAC_15_2
#include <Airport/macOS15/IO80211VirtualInterface.h>
#include <Airport/macOS15/IO80211AWDLProtocol.h>
#include <Airport/macOS15/IO80211ManagementBuffer.h>
#elif __IO80211_TARGET == __MAC_14_4 || __IO80211_TARGET == __MAC_14_0
#include <Airport/macOS14/IO80211VirtualInterface.h>
#include <Airport/macOS14/IO80211AWDLProtocol.h>
#include <Airport/macOS14/IO80211ManagementBuffer.h>
#else
#include <Airport/macOS26/IO80211VirtualInterface.h>
#include <Airport/macOS26/IO80211AWDLProtocol.h>
#endif
#include <IOKit/IOTimerEventSource.h>
#include <HAL/ItlAWDLServiceMerge.hpp>
#include <HAL/ItlAWDLCoexGate.hpp>
#include <HAL/ItlAWDLBulkRx.hpp>
#include <HAL/AWDLChannelMix.hpp>
#include <HAL/ItlAWDLNativePlan.hpp>

class AirportItlwm;
class AirportItlwmAWDLPlane;
class AirportItlwmLowLatencyEthernetInterface;
struct ItlRangingKeys;
struct ItlRangingExchange;
struct ieee80211_rxinfo;
struct ieee80211com;

// IO80211Family buffer objects. On macOS 26 they are used only through their vtables and the
// interface's exports (slot offsets from the Tahoe kernel collection); on macOS 15 IO80211Buffer has
// no virtual methods and the pool comes from the controller (IO80211ManagementBuffer.h).
#if __IO80211_TARGET != __MAC_15_2 && __IO80211_TARGET != __MAC_14_4 && __IO80211_TARGET != __MAC_14_0
class AWDLBufferPoolABI;
class AWDLBufferABI;
extern "C" AWDLBufferPoolABI *IO80211VirtualInterface_getMgmtFramePool(IO80211VirtualInterface *)
    __asm__("__ZN23IO80211VirtualInterface16getMgmtFramePoolEv");
extern "C" void IO80211VirtualInterface_bpfTapInput(IO80211VirtualInterface *, AWDLBufferABI *,
                                                    unsigned int, void *, unsigned long)
    __asm__("__ZN23IO80211VirtualInterface11bpfTapInputEP13IO80211BufferjPvm");
#endif

// Role values used by IO80211 on Tahoe (apple80211_virtual_if_role).
enum : unsigned int {
    kAirportItlwmRoleAWDL = 6,
};

class AirportItlwmAWDLInterface : public IO80211AWDLProtocol {
    OSDeclareDefaultStructors(AirportItlwmAWDLInterface)

public:
    static AirportItlwmAWDLInterface *withController(AirportItlwm *controller, ether_addr *mac);
    // nullptr when Apple's IO80211AWDLProtocol table has the layout this class was built against,
    // otherwise the reason; awdl0 must not be created on any other table.
    static const char *nativeTableMismatch();
    int beginRangingKey(const uint8_t *address, const uint8_t *hex, bool authenticator, uint8_t channel);
    int rangingKeyStatus(const uint8_t *address, const uint8_t *material, uint16_t length) const;
    void clearRangingKeys();
    int8_t publishRangingSignal(const uint8_t *address, uint8_t channel);
    bool lookupRangingRssi(const uint8_t *address, int8_t &dbm, uint8_t &channel,
                           uint32_t &ageMs, uint64_t maxAgeUs = 5000000) const;
    void publishRangingSimSignal(const char *status, int8_t dbm, uint8_t channel,
                                 uint32_t ageMs, int8_t thresholdDbm, uint32_t distanceMm);
    bool recentTimingPeer(uint8_t (&peer)[6]) const;

    // IO80211VirtualInterface
    bool init(IO80211Controller *controller, ether_addr *mac, unsigned int role, char const *prefix) override;
    void free() override;
#if __IO80211_TARGET == __MAC_14_4 || __IO80211_TARGET == __MAC_14_0
    // Sonoma has no setMacAddress virtual anywhere in this chain.
    IOReturn setMacAddress(ether_addr &);
#else
    IOReturn setMacAddress(ether_addr &) override;
#endif
    // Chained so the framework's own start/stop still run; on Sonoma the data
    // plane is registered from start().
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    // Diagnostic tunables for the listen dwells, settable at run time via setProperties.
    IOReturn setProperties(OSObject *properties) override;

    // IO80211AWDLProtocol: getters
    IOReturn getSSID(apple80211_ssid_data *) override;
    IOReturn getCHANNEL(apple80211_channel_data *) override;
    IOReturn getBSSID(apple80211_bssid_data *) override;
    IOReturn getSTATE(apple80211_state_data *) override;
    IOReturn getAWDL_SYNC_PARAMS(apple80211_awdl_sync_params *) override;
    IOReturn getAWDL_SYNC_ENABLED(apple80211_awdl_sync_enabled *) override;
    IOReturn getAWDL_EXTENSION_STATE_MACHINE_PARAMETERS(apple80211_awdl_extension_state_machine_parameter *) override;
    IOReturn getAWDL_ELECTION_ID(apple80211_awdl_election_id *) override;
    IOReturn getAWDL_ELECTION_METRIC(apple80211_awdl_election_metric *) override;
    IOReturn getAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(apple80211_awdl_sync_channel_sequence *) override;
    IOReturn getPEER_CACHE_MAXIMUM_SIZE(apple80211_peer_cache_maximum_size *) override;
    IOReturn getAWDL_MASTER_CHANNEL(apple80211_awdl_master_channel *) override;
    IOReturn getAWDL_SYNC_STATE(apple80211_awdl_sync_state *) override;
    IOReturn getAWDL_ELECTION_RSSI_THRESHOLDS(apple80211_awdl_election_rssi_thresholds *) override;
    IOReturn getAWDL_PRESENCE_MODE(apple80211_awdl_presence_mode *) override;
    IOReturn getAWDL_ELECTION_PARAMS(apple80211_awdl_election_params *) override;
    IOReturn getAWDL_DEVICE_CAPABILITIES(apple80211_awdl_device_capabilities *) override;
    IOReturn getAWDL_SECONDARY_MASTER_CHANNEL(apple80211_awdl_secondary_master_channel *) override;
    IOReturn getAWDL_AF_TX_MODE(apple80211_awdl_af_tx_mode *) override;
    IOReturn getAWDL_MIN_RATE(apple80211_awdl_min_rate *) override;
    IOReturn getAWDL_ENCRYPTION_TYPE(apple80211_encrypt *) override;
    IOReturn getAWDL_TXCAL_PERIOD(apple80211_awdl_txcal_period *) override;
    IOReturn getAWDL_DEV_STATS(apple80211_awdl_dev_stats *) override;
    IOReturn getAWDL_DFSP_CONFIG(apple80211_awdl_dfsp_config *) override;
    IOReturn getAWDL_CCA(apple80211_awdl_cca *) override;
    IOReturn getAWDL_AF_SECONDARY_PAYLOAD_CAPABILITIES(apple80211_awdl_cap *) override;
    IOReturn getLLW_PARAMS(apple80211_llw_params *) override;

    // IO80211AWDLProtocol: setters
    IOReturn setSSID(apple80211_ssid_data *) override;
    IOReturn setCHANNEL(apple80211_channel_data *) override;
    IOReturn setAWDL_SYNC_PARAMS(apple80211_awdl_sync_params *) override;
    IOReturn setAWDL_SYNC_ENABLED(apple80211_awdl_sync_enabled *) override;
    IOReturn setAWDL_EXTENSION_STATE_MACHINE_PARAMETERS(apple80211_awdl_extension_state_machine_parameter *) override;
    IOReturn setAWDL_ELECTION_ID(apple80211_awdl_election_id *) override;
    IOReturn setAWDL_BSSID(apple80211_awdl_bssid *) override;
    IOReturn setAWDL_ELECTION_METRIC(apple80211_awdl_election_metric *) override;
    IOReturn setAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(apple80211_awdl_sync_channel_sequence *) override;
    IOReturn setAWDL_MASTER_CHANNEL(apple80211_awdl_master_channel *) override;
    IOReturn setAWDL_SYNC_STATE(apple80211_awdl_sync_state *) override;
    IOReturn setAWDL_ELECTION_RSSI_THRESHOLDS(apple80211_awdl_election_rssi_thresholds *) override;
    IOReturn setAWDL_PRESENCE_MODE(apple80211_awdl_presence_mode *) override;
    IOReturn setPEER_CACHE_CONTROL(apple80211_peer_cache_control *) override;
    IOReturn setAWDL_OOB_REQUEST(apple80211_awdl_oob_request *) override;
    IOReturn setAWDL_SYNC_FRAME_TEMPLATE(apple80211_awdl_sync_frame_template *) override;
    IOReturn setAWDL_ELECTION_PARAMS(apple80211_awdl_election_params *) override;
    IOReturn setAWDL_PEER_TRAFFIC_REGISTRATION(apple80211_awdl_peer_traffic_registration *) override;
    IOReturn setAWDL_SECONDARY_MASTER_CHANNEL(apple80211_awdl_secondary_master_channel *) override;
    IOReturn setAWDL_AF_TX_MODE(apple80211_awdl_af_tx_mode *) override;
    IOReturn setAWDL_MIN_RATE(apple80211_awdl_min_rate *) override;
    IOReturn setAWDL_ENCRYPTION_KEYS(apple80211_key *) override;
    IOReturn setAWDL_ENCRYPTION_TYPE(apple80211_encrypt *) override;
    IOReturn setAWDL_OOB_AUTO_REQUEST(apple80211_awdl_oob_request *) override;
    IOReturn setAWDL_TXCAL_PERIOD(apple80211_awdl_txcal_period *) override;
    IOReturn setAWDL_AWDL_ADVERTISERS(awdl_peer_advert_add *) override;
    IOReturn setAWDL_DFSP_CONFIG(apple80211_awdl_dfsp_config *) override;
    IOReturn setAWDL_DFSP_UCSA_CONFIG(apple80211_awdl_dfsp_ucsa_config *) override;
    IOReturn setCOMPANION_SKYWALK_IF_CREATE(apple80211_companion_skywalk_if_create *) override;
    IOReturn setAWDL_OOB_SEC_PAYLOAD_REQUEST(apple80211_awdl_af_sec_payload_request *) override;
    IOReturn setLLW_PARAMS(apple80211_llw_params *) override;
    IOReturn setTX_RATE(apple80211_tx_rate *) override;
    IOReturn setP2P_COEX_PROTECTION(apple80211_p2p_coex_protection *) override;
    IOReturn setPSF_DWELL(apple80211_awdl_psf_dwell_params *) override;
#if !(__IO80211_TARGET == __MAC_14_4 || __IO80211_TARGET == __MAC_14_0)
    IOReturn setAWDL_CONFIG(apple80211_awdl_config_request *) override;   // not on Sonoma
#endif
    IOReturn setAWDL_RTG_PEER_STATS_CONFIG(apple80211_rtg_peer_stats_cfg *) override;
#ifdef ITL_SEQUOIA_24D_ABI
    IOReturn setP2P_STEERING_POLICY(apple80211_6g_steering_config*) override { return kIOReturnUnsupported; }
#endif

    // Hand a received AWDL action frame (802.11 header included) to IO80211's
    // AWDL peer manager, packaged like AppleBCMWLANProximityInterface does.
    // Returns 1 when the frame was AWDL and has been consumed.
    int inputActionFrame(const uint8_t *frame, size_t len, const ieee80211_rxinfo *rxi);
    bool baTxReady(const uint8_t *peer, uint8_t channel) const;
    void confirmUnicastMI(const uint8_t *peer);
    // awdl0's own address, as this class stored it. Not IO80211SkywalkInterface::getSelfMacAddr(): see
    // AirportItlwm::createLowLatencyInterface.
    void copyAddress(ether_addr &out) const { memcpy(&out, &fMac, sizeof(out)); }
    // Stop and remove the AWDL timers; call before the interface is stopped.
    void teardownAW();
    void stopForPowerOff();
    void resumeAfterPowerOff();

private:
    // Host-side availability window timeline (what Broadcom firmware does with
    // its AW start/end events). One "slot" is one channel sequence entry:
    // presence_mode AWs of aw_period TU each; times are host microseconds.
    static void awTimerFired(OSObject *owner, IOTimerEventSource *sender);
    void startAWTimeline();
    void stopAWTimeline();
    void scheduleNextAW(uint64_t nowUs);
    void syncFromFrame(const uint8_t *af, size_t len, const uint8_t *src, uint64_t rxUs);
    void resyncMasterClock(uint64_t nowUs);
    void recordRxMIServiceTLVs(const uint8_t *af, size_t len, const uint8_t *src,
        uint8_t channel, uint64_t rxUs);
    void postAWEvents();
    // End the AW the peer manager still has open, at the end of the slot it was
    // scheduled for (see sanityCheckAWEnd).
    void closeAW();
    // The packet counts macOS's peer manager reads to decide that data is flowing (monitorAWDLDataMode).
    void syncPeerManagerCounts();
    uint64_t slotUs() const;
    uint16_t presenceMode() const;
    bool isSyncMaster() const;
    void publishSyncState();

    ItlRangingKeys *fRangingKeys = nullptr;
    void finishRangingKey(ItlRangingExchange &key, bool verified);
    void sendRangingKeys(ieee80211com *ic, uint64_t now, uint64_t &retryAt);
    bool receiveRangingKey(mbuf_t m, size_t offset, const uint8_t *source);
    IOTimerEventSource *fAWTimer;
    bool fAWRunning;
    bool fMasterResyncPending;
    int64_t fRefUs;            // a slot boundary on the current timeline
    uint16_t fRefSeq;          // AW sequence number at fRefUs
    bool fLastValid;
    int64_t fLastStartUs;
    uint64_t fLastStartWallUs;  // hostUs() when the last AW start was posted
    uint16_t fLastSeq;
    uint64_t fAWStarts;
    uint64_t fSyncUpdates;
    int64_t fLastSyncErrUs;
    ether_addr fSyncMaster;    // from setAWDL_SYNC_STATE; zero = none programmed
    ether_addr fSyncParent;    // from setAWDL_AWDL_ADVERTISERS; the node whose clock to follow
    uint32_t fSyncMode;
    uint32_t fPresenceMode;    // from setAWDL_PRESENCE_MODE, 0 = not set
    uint16_t fMasterPresenceMode;
    uint32_t fMasterSlotUs;
    bool fAwaitingMasterSync;
    bool fInAW;                // an AW start was posted without its end
    uint32_t fTsfOffset;       // host_us - rx TSF (mod 2^32), min-latency estimate
    bool fTsfValid;
    uint32_t fSyncOutliers;      // consecutive large sync errors ignored
    uint64_t fSyncOutliersTotal;
    void maybeListen(uint32_t slotChannel, uint16_t seq);
    uint32_t fListenSlot;
    uint64_t fListenStarted;
    uint64_t fListenBusy;
    uint64_t fListenSkippedHome;
    uint64_t fListenRecovered;
    uint64_t fListenAlignedAtUs;
    uint32_t fListenDwellTU;        // AWDLListenDwellTU
    uint32_t fListenEveryNth;       // AWDLListenEveryNth: 1 = every eligible slot
    // Peer timeline, so a listen can start when the peer is on the channel.
    static void listenTimerFired(OSObject *owner, IOTimerEventSource *sender);
    void trackPeer(const uint8_t *af, size_t len, const uint8_t *src, uint64_t rxUs, unsigned rxChan);
    struct PeerSchedule;
    static bool parsePeerChanSeq(PeerSchedule &peer, const uint8_t *v, size_t len, ieee80211com *ic,
        uint8_t observedPrimary);
    static unsigned peerChannelAt(const PeerSchedule &peer, uint64_t us);
    static ItlAWDL::PeerScheduleView toScheduleView(const PeerSchedule &peer);
    static bool peerScheduleFresh(const PeerSchedule &peer, uint64_t us);
    PeerSchedule &peerRecord(const uint8_t *address);
    enum : uint8_t { kAirDropLocal = 1, kAirDropRemote = 2, kAirDropData = 4, kAirDropIdle = 8 };
    static bool airDropDataActive(const PeerSchedule &peer, uint64_t now);
    void syncTransferPriority(uint64_t now);
    void noteAirDropRegistration(const uint8_t *address, const uint8_t *tlvs,
                                 size_t length, uint8_t role);
    const PeerSchedule *findPeerSchedule(const uint8_t *address, uint64_t us) const;
    uint8_t observedPeerChannel(uint64_t now, const uint8_t *address = nullptr) const;
    uint64_t dataTxTime(const uint8_t *address, uint8_t chan, uint64_t now, uint64_t end,
        bool shortFrame = false, ItlAWDL::SendGateReason *reasonOut = nullptr,
        uint64_t marginOverrideUs = 0) const;
    uint64_t dataStartUs(const uint8_t *destination, uint64_t now, uint64_t marginUs) const;
    void kickDataTx(uint64_t now, const uint8_t *destination, size_t minLen = 0,
                    bool lowLatency = false);
    const PeerSchedule *preferredPeerSchedule(uint64_t now) const;
    void clearNativePlan();
    void updatePeerChannels(ieee80211com *ic, uint64_t now) const;
    void scheduleAlignedListen(uint64_t afterUs, uint64_t requestAfterUs = 0);
    // -itlawdldata: dwell on our own channel sequence (what we advertise), as
    // Broadcom firmware does, instead of chasing the peer's sequence.
    bool scheduleOwnListen(uint64_t afterUs, uint64_t requestAfterUs = 0);
    unsigned channelSequenceIndex(uint16_t seq) const;
    const PeerSchedule *listenerTransfer(const ieee80211com *ic, uint64_t now) const;
    uint8_t ownChannelAt(uint16_t seq, uint64_t nowUs) const;
    uint8_t advertisedChannelAt(uint16_t seq, uint64_t nowUs) const;
    uint64_t fListenOwn;            // own-sequence dwells started
    uint64_t fListenHandover;       // shortened firmware windows submitted
    uint64_t fBssidSets;
    uint64_t fPeerCacheOps;
    // The family sleeps after setPEER_CACHE_CONTROL until event 51 comes back with the same 464-byte record and +4 set
    // to 1 (added) or 3 (deleted), as Broadcom's firmware completion does (ForbiddenItlwm PR #57, read on Sequoia
    // 24H232). A wakeup posted from inside the handler is lost, because the caller has not gone to sleep yet, so the
    // completion is queued and posted by a timer on the controller work loop after the handler has returned.
    static constexpr unsigned kPeerCacheBytes = 464, kPeerCacheQueueDepth = 8;
    using PeerCacheRecord = uint8_t[kPeerCacheBytes];
    PeerCacheRecord *fPeerCacheDone = nullptr;
    unsigned fPeerCacheDoneCount, fPeerCacheCompleted, fPeerCacheDropped;
    IOTimerEventSource *fPeerCacheTimer;
    bool fNativePeerCache = false;
    unsigned fNativePeerCacheAsked = 0, fNativePeerCacheAlready = 0;
    uint32_t fLastSyncRole = 0;
    uint64_t fPeerActivityRx = 0, fPeerActivityTx = 0;
    uint64_t fLastPubPeerActivityRx = 0, fLastPubPeerActivityTx = 0;
    // macOS waits up to 3 s after setAWDL_OOB_REQUEST for event 69.
    // A firmware TX completion that confirms the peer ACK supplies this event.
    static constexpr unsigned kUmiAckDepth = 8;
    uint8_t fUmiAckPeers[kUmiAckDepth][6];
    unsigned fUmiAckCount, fUmiAckPosted;
    IOTimerEventSource *fUmiAckTimer;
    static void umiAckTimerFired(OSObject *, IOTimerEventSource *);
    void postUmiAcks();
    static void peerCacheTimerFired(OSObject *, IOTimerEventSource *);
    void postPeerCacheCompletions();
    void notePeerCacheData(const uint8_t *address, uint64_t now);
    void notePeerData(const uint8_t *address, uint64_t now, size_t length, bool received,
                      uint8_t channel = 0, uint32_t rxTsf = 0, const uint8_t *packet = nullptr);
    void requestNativePeerCache(uint64_t now);
    void publishCoexGateState();
    uint32_t fEncryptionType;
    uint64_t fDataTxAmsdu;
    uint64_t fDataTxNotCommon;      // data held: peer not on our channel now
    uint64_t fDataTxHeard;          // queued data tried at once because the peer had just been heard
    uint64_t fCoexGateHolds;
    uint64_t fCoexGateAway;
    uint64_t fCoexGateDoze;
    uint64_t fCoexGateForcedResumes;
    uint64_t fPeerPauseForcedResumes;
    uint64_t fLastPubCoexGateHolds;
    uint64_t fLastPubCoexGateAway;
    uint64_t fLastPubCoexGateDoze;
    uint64_t fLastPubCoexGateForcedResumes;
    uint64_t fLastPubPeerPauseForcedResumes;
    int startListen(unsigned chan, uint32_t dwellTU, unsigned home, bool aligned);
    IOTimerEventSource *fListenTimer;
    uint32_t fListenAlign;          // AWDLListenAlign
    bool fListenAlignedActive;      // the listen timer drives the listens
    uint8_t fListenNextChan;
    uint32_t fListenNextDwellTU;
    uint64_t fListenNextTxStartUs, fListenNextEndUs, fListenNextResumeUs, fInfraNextRocUs;
    uint64_t fListenAligned;
    uint64_t fListenNoSlot;
    uint64_t fListenHunt;
    uint64_t fHuntStartUs;
    uint64_t fHuntNextUs;
    uint64_t fListenNextHuntGapUs;
    struct PeerSchedule {
        ether_addr mac;
        uint8_t socialMap;
        uint8_t airDropRoles;
        uint64_t seenUs;
        uint64_t observedUs;
        uint64_t cacheDataUs, cacheAskedUs;
        uint64_t lastDataRxUs, lastDataTxUs;
        uint64_t lastBulkTxUs;
        uint64_t cacheRxGivenUs, cacheTxGivenUs;
        ItlAWDL::PeerPauseState pauseState;
        ItlAWDL::PeerPauseState gateHoldState;
        int64_t refUs;
        uint16_t refSeq, pm;
        uint32_t slotUs;
        uint8_t channels[16];
        bool hasChannels;
        bool cacheConfirmed;
        uint8_t observedChannel;
        uint8_t lastDataRxChan;
        // Which of the 16 entries is current, learned from this peer's own frames.
        ItlAWDL::PeerCalibration calib;
        ItlAWDL::BulkRx bulkRx;
        ItlAWDL::TransferProgress transfer;
    };
    PeerSchedule fPeers[8];
    unsigned fListenPeer;
    ether_addr fTxPeer;
    uint64_t fTxPeerUs;
    uint64_t fPeerUpdates;
    uint64_t fPeerPredHit;
    uint64_t fPeerPredMiss;
    int64_t fPeerLastErrUs;
    uint64_t fPeerPhaseJumps;       // anchors that disagreed with the AW counter: the phase moved
    uint64_t fRxAFChan6;
    uint64_t fRxAFChan44;
    uint64_t fRxAFChan149;
    uint64_t fRxAFChanOther;
    uint64_t fListenPeerSlots;      // dwells scheduled on the peer's channel in our home/off slots
    // Per transmitter: when its last AWDL action frame arrived and the longest
    // gap so far. IO80211Family drops a peer from NDP after ~6 s without one
    // (shouldRemovePeerFromNDP, lastAF), which kills a running AirDrop.
    struct RxGap {
        uint8_t mac[6];
        int8_t dbm;
        uint8_t channel;
        uint64_t lastUs, maxGapUs;
        uint32_t count, over6s;
    };
    enum { kRxGapSlots = 8 };
    RxGap fRxGap[kRxGapSlots];
    void noteRxGap(const uint8_t *src, uint64_t nowUs, int dbm, uint8_t channel);
    uint64_t fRxAFChan161;          // also counted in Other
    uint64_t fListenOnChan[4];      // listens started on 6, 44, 149, 161
    void publishListenState();
    uint64_t hostRxUs(const ieee80211_rxinfo *rxi);
    // Stage 3: transmit PSF and MI payloads handed down by the peer manager.
    void recordOOB(const void *req, bool autoReq);
    uint8_t fSyncTmpl[512];         // PSF payload TLVs (SYNC_FRAME_TEMPLATE)
    uint16_t fSyncTmplLen;
    uint64_t fSyncTmplSets;
    uint8_t fMITmpl[1200];          // MI payload TLVs (OOB_AUTO_REQUEST)
    uint16_t fMITmplLen;
    bool fTrackBulkRx;
    uint64_t fRxMIServiceFrames = 0;
    ItlAWDL::ServiceMerge fServiceMerge{};
    struct PendingUnicastMI {
        uint64_t expiresUs;
        uint8_t peer[6];
        uint8_t channel;
        uint16_t length;
        uint8_t payload[sizeof(fMITmpl)];
    };
    PendingUnicastMI fPendingUnicastMI[kUmiAckDepth];
    uint64_t fTxUnicastMIUs;
    void sendPendingUnicastMI(uint64_t now);
    uint64_t fOOBSets;
    uint64_t fOOBAutoSets;
    uint32_t fAfTxMode;
    // Stage 3 step 1 (-itlawdltx): send a PSF and an MI in the peer's AW
    // during each aligned listen dwell.
    static void txTimerFired(OSObject *owner, IOTimerEventSource *sender);
    void scheduleTx(uint8_t chan, uint64_t slotStartUs, uint64_t windowEndUs);
    uint64_t nextMiTxUs(uint64_t now);
    void scheduleTxTimer();
    void setTxReclaimHook(bool enabled);
    uint64_t updatePeerPauses(ieee80211com *ic, uint64_t now);
    int sendAWDLFrame(bool mi, uint8_t chan, const uint8_t *destination,
        const uint8_t *payload, size_t payloadLen);
    size_t buildAWDLFrame(uint8_t *buf, size_t cap, bool mi, uint8_t chan, uint64_t nowUs,
        const uint8_t *destination, const uint8_t *payload, size_t payloadLen);
    void publishQueues(ieee80211com *ic);
    void publishTxState();
    void publishAWDLAddress();
    uint64_t fPmRxSent, fPmTxSent, fPmRxAdded, fPmTxAdded, fPmFlushes;
    uint32_t fPmRxOff, fPmTxOff;
    uint8_t fPmState;       // 0 not tried, 1 counting, 2 off
public:
#ifdef ITL_MACOS27
    // macOS 27's peer manager asks the interface for these when it reads its counts.
    UInt64 getTotalUnicastInputPacketCount() override { return fDataRxUnicast; }
    UInt64 getTotalUnicastOutputPacketCount() override { return fDataTxUnicast; }
#endif
    // Stage 4 datapath counters, updated by the AWDL protocol.
    uint64_t fDataRx;
    uint64_t fDataRxUnicast;
    uint64_t fDataTxUnicast;
    uint64_t fDataRxBad;
    uint64_t fDataRxDuplicate;
    uint64_t fDataRxAmsdu;
    uint64_t fDataRxNoBuf;
    uint32_t fDataRxLastLen;
    uint16_t fDataRxLastType;
    // Neighbour solicitations handed to the stack for a peer's first IPv6 frame (seeded), left out because the
    // peer was seeded recently (skipped), or that could not be built (failed).
    uint32_t fNdSeeded, fNdSeedSkipped, fNdSeedFailed;
    // The last IPv6 frames delivered to awdl0 (what the peer actually sends), newest overwrites oldest.
    enum { kRxIpRecords = 16 };
    struct RxIpRecord {
        uint64_t us;
        uint8_t dst[6], src[6], ip6Dst[16];
        uint16_t ethType, len;
        uint8_t nextHeader, type, flags, dnsQr;
        uint16_t srcPort, dstPort;
        volatile uint32_t sequence;
    };
    RxIpRecord fRxIp[kRxIpRecords];
    volatile uint32_t fRxIpCount;
    uint32_t fRxGroupData, fRxGroupUdp5353;
    struct NdPeer {
        uint8_t mac[6];
        uint8_t linkLocal[16];
        uint64_t us;
    };
    enum { kNdPeers = 8 };
    NdPeer fNdPeers[kNdPeers];
    void clearNeighborSeeds();
    void seedNeighbor(mbuf_t m);
    void refreshNeighbor(const uint8_t *mac);
    void seedNeighborAddress(const uint8_t *mac, const uint8_t *address, bool refresh);
    void recordRxIp(mbuf_t m);
    void publishDataState();
    void notePeerChannel(const uint8_t *address, uint8_t channel);
    void flushData(ieee80211com *ic, bool lowLatency, uint64_t now, uint64_t &retryAt);
    bool enqueueLowLatencyData(mbuf_t m);
    void clearLowLatencyData();
    // Skywalk data plane for awdl0.
    bool beginDataPlane(const ether_addr &mac);
    void endDataPlane();
    bool dataPlaneActive() const;
    class AirportItlwmAWDLPlane *dataPlane() const { return fDataPlane; }
    int receiveData(mbuf_t m, ieee80211com *ic, const ieee80211_rxinfo *rxi);
    enum { kLowLatencyQueueLen = 256 };
    uint16_t fDataSeq;
    uint64_t fDataTx;
    uint64_t fDataTxDeferred;
    uint64_t fDataTxErr;
    uint64_t fGroupInitial;
    uint64_t fGroupRepeated;
    uint64_t fGroupRepeatQueued;
    uint64_t fGroupExpired;
    uint64_t fGroupRepeatLastDueUs;
    mbuf_t fLowLatencyDataQ[kLowLatencyQueueLen];
    uint64_t fLowLatencyDataQUs[kLowLatencyQueueLen];
    unsigned fLowLatencyDataQHead;
    unsigned fLowLatencyDataQCount;
    uint16_t fLowLatencySeq;
    AirportItlwmAWDLPlane *fDataPlane;
private:
    bool drainDataNow(uint64_t now);
    void flushDataPass(ieee80211com *ic, uint64_t now);
    bool peerBulkTxActive(const uint8_t *destination, uint64_t now) const;
    uint64_t dataFrameGateMarginUs(const uint8_t *destination, size_t length,
        bool lowLatency, unsigned queueCount, uint64_t now) const;
    bool fInFlushData = false;
    IOTimerEventSource *fTxTimer;
    uint8_t fTxChan;
    uint64_t fTxEndUs, fTxDataUs, fTxPollUs, fPeerPauseUs, fTxBackoffUntilUs;
    uint64_t fLastBulkTxUs = 0;
    uint8_t fTxPending;              // Pending data and BA events
    bool fTxPeriodicSync = false;
    uint64_t fNextPsfUs = 0, fPsfRetryUs = 0;
    uint64_t fLastPsfUs = 0;
    uint64_t nextRoutinePsfUs(uint64_t now) const;
    int64_t fNextMiSlotK = 0;
    uint32_t fTxMIOffsetUs;
    uint32_t fTxMIBitmap;
    uint64_t fTxMIRetryUs = 0;
    uint64_t fMIChangedUs;          // pending native service announcement, zero once submitted
    uint64_t fTxMIFirst;            // changed MIs sent at the start of a window
    uint64_t fTxSlotUs;
    uint16_t fTxSeq;                // 802.11 sequence number
    uint32_t fMasterChannel;        // setAWDL_MASTER_CHANNEL
    uint32_t fSecondaryMasterChannel;
    uint64_t fTxPSF;
    uint64_t fTxMI;
    uint64_t fTxRefused;            // driver refused (not dwelling, ring full)
    uint64_t fTxSkipMode;           // AF tx mode said suppress
    uint32_t fTxLastErr;
    uint32_t fTxLastLen;
    uint8_t fChanSeq[400];     // raw apple80211_awdl_sync_channel_sequence
    bool fChanSeqValid;
    bool fHighDutyChanSeq;
    uint64_t fChanSeqGets;         // getAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE calls
    uint64_t fChannelGets;         // getCHANNEL calls on this interface
    uint64_t fReportedChannel;     // flags in the high word, channel in the low word
    // 44 MHz-80 slots the listen peer's schedule offered, last / lowest / highest seen.
    uint8_t fPeerSeq44Last, fPeerSeq44Min, fPeerSeq44Max;
    bool fPeerSeq44Seen;
    ItlAWDL::PlanMix fPlanMix;               // how often macOS's plan names two 5 GHz channels at once
    ItlAWDL::PeerChannelMix fPeerMix;        // nearby devices on 44 and on 149
    ItlAWDL::PlanSubstitution fPlanSubst;    // #122: macOS's unusable AirDrop channel run on the listener's

    uint64_t fRxAF;
    uint64_t fRxAFDropped;
    uint32_t fRxGroupSync;
    AirportItlwm *fController;
    ether_addr fMac;
    // Cached configuration, returned by the matching getters.
    apple80211_awdl_sync_params fSyncParams;
    apple80211_awdl_extension_state_machine_parameter fExtensionStateMachineParameters;
    apple80211_awdl_election_id fElectionId;
    apple80211_awdl_election_metric fElectionMetric;
    apple80211_awdl_election_rssi_thresholds fElectionRssiThresholds;
    apple80211_awdl_min_rate fMinRate;
    bool fExtensionStateMachineParametersValid;
    bool fElectionIdValid;
    bool fElectionMetricValid;
    bool fElectionRssiThresholdsValid;
    bool fMinRateValid;
    bool fSyncEnabled;
    bool fResumeSyncAfterPowerOff = false;
    bool fResumeTimelineAfterPowerOff = false;
    uint32_t fSyncState;
    enum {
        kAwdlTrafficAirDrop = 1U << 0,
        kAwdlTrafficSidecar = 1U << 1,
        kAwdlTrafficLLWParams = 1U << 2,
        kAwdlTrafficRTG = 1U << 3,
        kAwdlTrafficTransfer = 1U << 4
    };
    uint8_t fAwdlTrafficMask;
    IOReturn setAwdlTrafficReason(uint8_t reason, bool active);
    template <typename Arg>
    bool withAWDLGate(Arg *d, IOReturn (AirportItlwmAWDLInterface::*method)(Arg *), IOReturn *result);
    uint64_t fCallCount;
#ifdef DEBUG
    void sampleTxProgress(ieee80211com *ic, uint64_t now);
    struct {
        uint64_t second, sent;
        uint32_t acked, received, failed, next;
        bool staRun, suspended;
    } fTxProgress;
#endif
    ItlAWDL::RealTimePeers fRealTimePeers{};
};

#endif /* ITL_AWDL_TARGET */
#endif /* AirportItlwmAWDLInterface_hpp */
