//
//  WCL.hpp
//  AirportItlwm
//
//  Created by laobamac on 2026/10/1.
//  Copyright © 2026 laobamac. All rights reserved.
//

#ifndef AirportWCL_hpp
#define AirportWCL_hpp

#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace AirportWCL {

enum class ChannelBand : uint16_t { GHz2 = 0, GHz5 = 0xc000, GHz6 = 0x4000 };

inline bool validChannel(unsigned channel, ChannelBand band) {
    if (band == ChannelBand::GHz6)
        return channel >= 1 && channel <= 233 && (channel - 1) % 4 == 0;
    return channel >= 1 && channel <= (band == ChannelBand::GHz2 ? 14U : 196U) &&
        (band != ChannelBand::GHz5 || channel > 14);
}

inline uint16_t channelSpec20(unsigned channel, ChannelBand band) {
    return validChannel(channel, band) ? uint16_t(channel | 0x1000 | uint16_t(band)) : 0;
}

// D11AC chanspec: center channel, primary 20 MHz sideband, bandwidth, band.
inline uint16_t channelSpec(unsigned primary, unsigned center, unsigned width,
                            ChannelBand band) {
    if (width == 20)
        return channelSpec20(primary, band);
    if (!validChannel(primary, band) || center == 0 || center > 255 ||
        (width != 40 && width != 80 && width != 160))
        return 0;
    int sideband = int(primary) - int(center) + int(width / 10) - 2;
    if (sideband < 0 || sideband % 4 || unsigned(sideband / 4) >= width / 20)
        return 0;
    uint16_t bw = width == 40 ? 0x1800 : width == 80 ? 0x2000 : 0x2800;
    return uint16_t(center | (unsigned(sideband / 4) << 8) | bw | uint16_t(band));
}

inline bool decodeChannelSpec20(uint16_t spec, unsigned &channel, ChannelBand &band) {
    uint16_t bandBits = spec & 0xc000;
    band = bandBits == 0xc000 ? ChannelBand::GHz5 :
        bandBits == 0x4000 ? ChannelBand::GHz6 : ChannelBand::GHz2;
    unsigned number = spec & 0xff;
    if (channelSpec20(number, band) != spec)
        return false;
    channel = number;
    return true;
}

enum class MacUpdate { Invalid, Unchanged, Busy, Change };
inline MacUpdate planMacUpdate(const uint8_t *current, const uint8_t *requested,
                               size_t length, bool initializing) {
    if (!current || !requested || length != 6 || (requested[0] & 1))
        return MacUpdate::Invalid;
    uint8_t bits = 0;
    for (unsigned i = 0; i < 6; ++i) bits |= requested[i];
    if (!bits) return MacUpdate::Invalid;
    if (memcmp(current, requested, 6) == 0) return MacUpdate::Unchanged;
    return initializing ? MacUpdate::Busy : MacUpdate::Change;
}

// Returns true when this is an internal MAC operation, not an adapter reset.
inline bool consumeMacReconfiguration(bool &pending, bool ready) {
    if (!pending) return false;
    if (ready) pending = false;
    return true;
}

struct HardwareAddress {
    uint32_t version;
    uint8_t address[6];
    uint8_t padding[2];
};
static_assert(sizeof(HardwareAddress) == 12, "HW_ADDR native wire size");
static_assert(offsetof(HardwareAddress, address) == 4, "HW_ADDR native address offset");
inline bool copyHardwareAddress(const uint8_t *address, HardwareAddress &out) {
    out = {};
    if (planMacUpdate(address, address, 6, false) == MacUpdate::Invalid) return false;
    out.version = 1;
    memcpy(out.address, address, 6);
    return true;
}

enum BeaconFlags : uint32_t {
    SSIDPresent = 1U << 1,
    RSSIValid = 1U << 14
};

enum Message : uint32_t {
    LqmUpdate = 39,
    ResetInterface = 49,
    DriverAvailable = 55,
    Supplicant = 76,
    ScanResult = 201,
    Deauth = 203,
    AssocComplete = 211,
    FirstBeacon = 212,
    ConnectComplete = 213,
    JoinAbortComplete = 214,
    LinkStatus = 216,
    ScanDone = 237
};

struct SupplicantEvent {
    uint32_t version;
    uint32_t event;
    uint32_t status;
    uint32_t flags;
    uint8_t reserved[24];
};
static_assert(sizeof(SupplicantEvent) == 0x28, "Native supplicant event size");
static_assert(offsetof(SupplicantEvent, status) == 8, "Native supplicant result");

struct SequoiaLqmUpdate {
    uint8_t rssiValid;
    uint8_t reserved0[3];
    int32_t rssi;
    uint8_t reserved1[0x150 - 8];
};
static_assert(sizeof(SequoiaLqmUpdate) == 0x150, "Sequoia LQM size");
static_assert(offsetof(SequoiaLqmUpdate, rssi) == 4, "Sequoia LQM RSSI offset");

// WCLNetManager::handleLqmUpdate consumes this 0x1dc snapshot.
// Radio measurements (RSSI, noise, SNR) and beacon reception are reported.
struct __attribute__((packed)) LqmBeaconUpdate {
    uint8_t rssiValid;                          // 0x00
    uint8_t reserved0[3];                       // 0x01..0x03
    int32_t rssi;                               // 0x04..0x07
    uint8_t reservedCore;                       // 0x08
    int8_t core0Rssi;                           // 0x09
    int8_t core1Rssi;                           // 0x0a
    uint8_t snrValid;                           // 0x0b
    int16_t snr;                                // 0x0c..0x0d
    uint8_t noiseValid;                         // 0x0e
    uint8_t reservedPad;                        // 0x0f
    int16_t noise;                              // 0x10..0x11
    uint8_t ccaValid;                           // 0x12
    uint8_t cca;                                // 0x13
    uint8_t reserved1[20];                      // 0x14..0x27 (20 bytes)
    uint32_t receivedDelta;                     // 0x28..0x2b
    uint32_t scheduledDelta;                    // 0x2c..0x2f
    uint8_t beaconValid;                        // 0x30
    uint8_t reserved2[0x1d8 - 0x31];            // 0x31..0x1d7
    uint8_t snapshotValid;                      // 0x1d8
    uint8_t countersValid;                      // 0x1d9
    uint8_t tail[2];                            // 0x1da..0x1db
};
static_assert(sizeof(LqmBeaconUpdate) == 0x1dc, "WCL LQM update size");
static_assert(offsetof(LqmBeaconUpdate, rssiValid) == 0x00, "WCL rssiValid offset");
static_assert(offsetof(LqmBeaconUpdate, rssi) == 0x04, "WCL rssi offset");
static_assert(offsetof(LqmBeaconUpdate, core0Rssi) == 0x09, "WCL core0Rssi offset");
static_assert(offsetof(LqmBeaconUpdate, core1Rssi) == 0x0a, "WCL core1Rssi offset");
static_assert(offsetof(LqmBeaconUpdate, snrValid) == 0x0b, "WCL snrValid offset");
static_assert(offsetof(LqmBeaconUpdate, snr) == 0x0c, "WCL snr offset");
static_assert(offsetof(LqmBeaconUpdate, noiseValid) == 0x0e, "WCL noiseValid offset");
static_assert(offsetof(LqmBeaconUpdate, noise) == 0x10, "WCL noise offset");
static_assert(offsetof(LqmBeaconUpdate, ccaValid) == 0x12, "WCL ccaValid offset");
static_assert(offsetof(LqmBeaconUpdate, cca) == 0x13, "WCL cca offset");
static_assert(offsetof(LqmBeaconUpdate, receivedDelta) == 0x28, "WCL beacon delta offset");
static_assert(offsetof(LqmBeaconUpdate, scheduledDelta) == 0x2c, "WCL scheduled delta offset");
static_assert(offsetof(LqmBeaconUpdate, beaconValid) == 0x30, "WCL beacon valid offset");
static_assert(offsetof(LqmBeaconUpdate, snapshotValid) == 0x1d8, "WCL snapshot valid offset");
static_assert(offsetof(LqmBeaconUpdate, countersValid) == 0x1d9, "WCL counters valid offset");

inline bool makeBeaconUpdate(uint32_t receivedDelta, LqmBeaconUpdate &out,
                             int32_t rssi = 0, int16_t noise = 0)
{
    out = {};
    if (!receivedDelta)
        return false;
    out.receivedDelta = receivedDelta;
    out.scheduledDelta = receivedDelta;
    out.beaconValid = out.snapshotValid = out.countersValid = 1;
    if (rssi < 0) {
        out.rssiValid = 1;
        out.rssi = rssi;
        out.core0Rssi = (int8_t)(rssi < -128 ? -128 : rssi);
        out.core1Rssi = out.core0Rssi;
        if (noise < 0) {
            out.noiseValid = 1;
            out.noise = noise;
            out.snrValid = 1;
            out.snr = (int16_t)(rssi - noise);
        }
    }
    return true;
}

struct DriverAvailability {
    uint32_t version;
    uint32_t reserved0;
    uint32_t available;
    uint32_t reserved1;
    uint32_t reason;
    uint32_t subReason;
    uint8_t reserved2[0xf8 - 24];
};

static_assert(sizeof(DriverAvailability) == 0xf8, "DriverAvailability size");

struct BeaconMetadata {
    uint32_t ieLength;
    uint16_t channelSpec;
    uint8_t ssid[32];
    uint8_t ssidLength;
    uint8_t channel;
    uint8_t reserved0;
    uint8_t bssid[6];
    uint8_t reserved1;
    int32_t rssi;
    int16_t noise;
    int16_t snr;
    uint16_t interval;
    uint16_t capability;
#if !defined(__IO80211_TARGET) || __IO80211_TARGET != __MAC_15_2
    uint32_t reserved2;
#endif
    uint32_t flags;
};

struct AssociationEvent {
    uint16_t status;
    uint16_t reason;
    uint8_t mlo;
    uint8_t bssid[6];
    uint8_t reserved;
    uint32_t mloData[2];
    int32_t driverStatus;
    int32_t driverReason;
};

struct ConnectionPeer {
    uint8_t bssid[6];
    uint16_t reserved;
    int32_t driverStatus;
    int32_t driverReason;
};

struct FirstBeaconEvent {
    uint16_t status;
    uint16_t reason;
    ConnectionPeer peer;
};

struct ConnectionEvent {
    uint16_t status;
    uint16_t reason;
    ConnectionPeer peers[10];
};

struct LinkStatusEvent {
    uint8_t bssid[6];
    uint8_t up;
    uint8_t inSleep;
    uint32_t reason;
    uint32_t reserved;
};
static_assert(sizeof(LinkStatusEvent) == 16, "LinkStatusEvent size");
static_assert(offsetof(LinkStatusEvent, up) == 6, "LinkStatusEvent up offset");

struct DeauthEvent {
    int32_t driverStatus;
    int32_t driverReason;
    uint16_t reason;
    uint8_t bssid[6];
    uint8_t disassociation;
    uint8_t reserved[3];
};

struct __attribute__((packed)) ChannelEntry {
    uint16_t channelSpec;
    uint8_t reserved[4];
    uint8_t channel;
    uint8_t flags;
};

struct __attribute__((packed)) ChannelInfo {
    ChannelEntry channels[400];
    uint16_t count;
    uint8_t country[3];
    uint8_t supports6GHz;
};

#if defined(__IO80211_TARGET) && __IO80211_TARGET == __MAC_15_2
static_assert(sizeof(BeaconMetadata) == 0x40, "Sequoia BeaconMetadata size");
static_assert(offsetof(BeaconMetadata, flags) == 0x3c, "Sequoia BeaconMetadata flags");
#else
static_assert(sizeof(BeaconMetadata) == 0x44, "BeaconMetadata size");
static_assert(offsetof(BeaconMetadata, flags) == 0x40, "BeaconMetadata flags");
#endif
static_assert(offsetof(BeaconMetadata, bssid) == 0x29, "BeaconMetadata BSSID");
static_assert(offsetof(BeaconMetadata, rssi) == 0x30, "BeaconMetadata RSSI");
static_assert(sizeof(AssociationEvent) == 0x1c, "AssociationEvent size");
static_assert(sizeof(FirstBeaconEvent) == 0x14, "FirstBeaconEvent size");
static_assert(sizeof(ConnectionEvent) == 0xa4, "ConnectionEvent size");
static_assert(sizeof(DeauthEvent) == 0x14, "DeauthEvent size");
static_assert(sizeof(ChannelInfo) == 0xc86, "ChannelInfo size");

struct NativeChannelInfo {
    uint32_t version;
    uint32_t reserved0;
    uint8_t country[4];
    uint16_t count;
    uint16_t channelSpec[400];
    uint8_t channel[400];
    uint8_t indoor[400];
    uint8_t dfs[400];
    uint8_t passive[400];
    uint8_t supports40MHz[400];
    uint8_t supports80MHz[400];
    uint8_t reserved1[2];
    uint32_t firmwareChannelSpec[400];
    uint32_t channelBitmap[400];
    uint8_t reserved2[400];
    /*
     * IO80211 derives the per-channel band number itself and only consults
     * this array to override it: a zero entry yields 3 for any channel above
     * 14 and 0 otherwise, a non-zero one yields 1.  A 6 GHz channel is also
     * above 14, so without this byte every 6 GHz channel we publish is
     * advertised as 5 GHz and the interface never gains 6 GHz capability.
     */
    uint8_t sixGHz[400];
    uint8_t reserved3[0x2720 - 0x1c30];
};
static_assert(sizeof(NativeChannelInfo) == 0x2720, "CHANNELS_INFO native size");
static_assert(offsetof(NativeChannelInfo, country) == 8, "CHANNELS_INFO country");
static_assert(offsetof(NativeChannelInfo, count) == 0xc, "CHANNELS_INFO count");
static_assert(offsetof(NativeChannelInfo, channelSpec) == 0xe, "CHANNELS_INFO chanspec");
static_assert(offsetof(NativeChannelInfo, channel) == 0x32e, "CHANNELS_INFO channel");
static_assert(offsetof(NativeChannelInfo, indoor) == 0x4be, "CHANNELS_INFO indoor");
static_assert(offsetof(NativeChannelInfo, dfs) == 0x64e, "CHANNELS_INFO DFS");
static_assert(offsetof(NativeChannelInfo, passive) == 0x7de, "CHANNELS_INFO passive");
static_assert(offsetof(NativeChannelInfo, supports40MHz) == 0x96e, "CHANNELS_INFO 40 MHz");
static_assert(offsetof(NativeChannelInfo, supports80MHz) == 0xafe, "CHANNELS_INFO 80 MHz");
static_assert(offsetof(NativeChannelInfo, firmwareChannelSpec) == 0xc90, "CHANNELS_INFO firmware chanspec");
static_assert(offsetof(NativeChannelInfo, channelBitmap) == 0x12d0, "CHANNELS_INFO bitmap");
static_assert(offsetof(NativeChannelInfo, sixGHz) == 0x1aa0, "CHANNELS_INFO 6 GHz flag");

inline bool appendChannel(NativeChannelInfo &info, unsigned channel, ChannelBand band,
                          bool dfs, bool passive, bool supports40MHz, bool supports80MHz)
{
    uint16_t spec = channelSpec20(channel, band);
    if (!spec || info.count >= 400)
        return false;
    unsigned index = info.count++;
    info.channelSpec[index] = spec;
    info.firmwareChannelSpec[index] = spec;
    info.channel[index] = channel;
    info.dfs[index] = dfs;
    info.passive[index] = passive;
    info.supports40MHz[index] = supports40MHz;
    info.supports80MHz[index] = supports80MHz;
    info.sixGHz[index] = band == ChannelBand::GHz6;
    info.channelBitmap[index] = 3U | (band == ChannelBand::GHz5 ? 4U :
        (band == ChannelBand::GHz6 ? 0x200U : 0U)) |
        (dfs ? 8U : 0U) | (passive ? 32U : 0U);
    return true;
}

struct TrafficCounters {
    uint64_t realtimeInfraTx;
    uint64_t realtimeInfraRx;
    uint64_t infraTx;
    uint64_t infraRx;
    uint64_t realtimeAwdlTx;
    uint64_t realtimeNanTx;
    uint64_t timestampNanoseconds;
};
static_assert(sizeof(TrafficCounters) == 0x38, "WCL_TRAFFIC_COUNTERS native size");
static_assert(offsetof(TrafficCounters, timestampNanoseconds) == 0x30, "WCL traffic timestamp");

inline TrafficCounters makeTrafficCounters(const uint64_t *tx, const uint64_t *rx,
                                           uint64_t timestampNanoseconds)
{
    TrafficCounters out = {};
    out.realtimeInfraTx = tx[2] + tx[3];
    out.realtimeInfraRx = rx[2] + rx[3];
    for (unsigned ac = 0; ac < 4; ++ac) {
        out.infraTx += tx[ac];
        out.infraRx += rx[ac];
    }
    out.timestampNanoseconds = timestampNanoseconds;
    return out;
}

struct ScanTiming {
    uint32_t maxOutTU;
    bool fragmented;
    uint32_t suspendTU;
};

// Off-channel timing for scans while associated, after Linux iwlwifi's scan
// types: a 120 TU visit fits a whole passive dwell (110 TU), followed by 120 TU
// back on the home channel. Passive dwells are split into short fragments
// (44 TU out, 95 TU home) only when the caller asks for a short away time,
// i.e. low latency. A station scanning beside a different-channel P2P GO uses
// Linux's fast-balance split (37 TU out, 30 TU home); that branch is limited to
// the MLD path. Splitting by default made each passive channel cost ~0.8 s and
// full scans ~20 s, and the 30 TU quiet-link timing reset AX210 firmware.
inline ScanTiming scanTiming(uint32_t awayMilliseconds, bool associated,
                             bool supportsFragmentation, bool p2pGoConcurrent = false,
                             bool highTraffic = false)
{
    if (!associated)
        return {0, false, 0};
    // Use 44 TU maxOut (matching IWL_SCAN_DWELL_FRAGMENTED) and 60 TU suspend when
    // station and P2P GO use different chanctxs; 37 TU < 44 TU fragmented passive
    // dwell stalls 5 GHz DFS scans indefinitely on BE200 FW92.
    if (p2pGoConcurrent)
        return supportsFragmentation ? ScanTiming{44, true, 60} :
            ScanTiming{120, false, 120};
    uint64_t requested = uint64_t(awayMilliseconds) * 1000 / 1024;
    if (supportsFragmentation && (highTraffic || (awayMilliseconds && requested < 100)))
        return {awayMilliseconds && requested >= 44 && requested < 100 ? uint32_t(requested) : 44, true, 95};
    return {120, false, 120};
}

inline uint16_t read16(const uint8_t *p) {
    return uint16_t(p[0]) | uint16_t(p[1]) << 8;
}

inline uint32_t read32(const uint8_t *p) {
    return uint32_t(read16(p)) | uint32_t(read16(p + 2)) << 16;
}

inline bool scanUsesProbes(bool requested, bool activeRequest) {
    return requested ? activeRequest : true;
}

inline bool probeChannel(bool active, bool passiveOnly, bool dfs, bool firmwareDirected = false) {
    return active && !dfs && (!passiveOnly || firmwareDirected);
}

struct ScanRequest {
    uint32_t identifier;
    uint32_t type;
    uint8_t ssid[32];
    uint32_t ssidLength;
    uint8_t bssid[6];
    uint32_t channelCount;
    uint8_t channels[32];
    uint8_t channels6GHz[32];
};

// A caller may allow a bounded RX trailer after the complete IE chain.
inline size_t validIEPrefix(const uint8_t *data, size_t length, size_t tailAllowance = 8) {
    if (!data || length > 2048)
        return 0;
    size_t offset = 0;
    while (offset < length) {
        size_t remaining = length - offset;
        if (remaining <= tailAllowance)
            break;
        if (remaining < 2 || size_t(data[offset + 1]) + 2 > remaining)
            return 0;
        offset += size_t(data[offset + 1]) + 2;
    }
    return offset;
}

inline bool scanChannelSelected(const uint8_t *channels, bool restricted, unsigned channel) {
    return !restricted || (channel < 256 && (channels[channel / 8] & (1U << (channel % 8))));
}

inline bool scanChannelSelected(const uint8_t *channels, const uint8_t *channels6GHz,
                                bool is6GHz, bool restricted, unsigned channel) {
    return scanChannelSelected(is6GHz ? channels6GHz : channels, restricted, channel);
}

inline bool is6GHzPsc(unsigned channel) {
    return channel >= 5 && channel <= 229 && (channel - 5) % 16 == 0;
}

inline uint32_t shortSsid(const uint8_t *ssid, size_t length) {
    uint32_t crc = ~0U;
    for (size_t i = 0; i < length; ++i) {
        crc ^= ssid[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
    }
    return ~crc;
}

/*
 * What the SSID element of a frame says. Collapsing these into "no name" is
 * what hid the 6 GHz case: a set that speaks through profiles carries an empty
 * SSID element on purpose, and that is a different statement from a frame that
 * has no SSID element at all or one that was cut short.
 */
enum class SsidStatus : uint8_t {
    Ok,         /* visible name in out */
    Hidden,     /* element present, zero length */
    AllZero,    /* element present, every octet zero */
    TooLong,    /* longer than a name may be */
    NoElement,  /* no SSID element in the chain */
    Truncated   /* element runs past the buffer */
};

inline SsidStatus parseSsid(const uint8_t *ies, size_t length,
                            uint8_t *out, size_t outMax, uint8_t &outLength) {
    outLength = 0;
    if (!ies || !out)
        return SsidStatus::NoElement;
    size_t pos = 0;
    while (pos + 2 <= length) {
        const uint8_t id = ies[pos];
        const size_t elementLength = ies[pos + 1];
        if (pos + 2 + elementLength > length)
            return SsidStatus::Truncated;
        if (id == 0) {
            if (elementLength == 0)
                return SsidStatus::Hidden;
            if (elementLength > outMax || elementLength > 32)
                return SsidStatus::TooLong;
            bool visible = false;
            for (size_t i = 0; i < elementLength; ++i)
                if (ies[pos + 2 + i]) {
                    visible = true;
                    break;
                }
            if (!visible)
                return SsidStatus::AllZero;
            memcpy(out, ies + pos + 2, elementLength);
            outLength = uint8_t(elementLength);
            return SsidStatus::Ok;
        }
        pos += 2 + elementLength;
    }
    return SsidStatus::NoElement;
}

inline bool decodeScan(const void *buffer, size_t length, ScanRequest &out) {
    if (!buffer || length < 0x58)
        return false;
    const uint8_t *p = static_cast<const uint8_t *>(buffer);
    uint32_t count = read32(p + 0x54), ssidLength = read32(p + 0x1c);
    uint32_t type = read32(p + 0x40);
    if (count > 400 || ssidLength > 32 || type < 1 || type > 4 ||
        length < 0x58 + size_t(count) * 12)
        return false;
    out = {};
    out.identifier = read32(p);
    out.type = type;
    out.ssidLength = ssidLength;
    out.channelCount = count;
    memcpy(out.ssid, p + 0x20, ssidLength);
    memcpy(out.bssid, p + 0x14, 6);
    // Native entries are apple80211_channel: version, channel, flags (12 bytes).
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *entry = p + 0x58 + size_t(i) * 12;
        uint32_t channel = read32(entry + 4), flags = read32(entry + 8);
        uint32_t bands = flags & (0x8 | 0x10 | 0x2000);
        if (bands && (bands & (bands - 1)))
            continue;
        ChannelBand band = bands == 0x2000 ? ChannelBand::GHz6 :
            (bands == 0x10 || (!bands && channel > 14) ?
                ChannelBand::GHz5 : ChannelBand::GHz2);
        if (!validChannel(channel, band))
            continue;
        uint8_t *map = band == ChannelBand::GHz6 ? out.channels6GHz : out.channels;
        map[channel / 8] |= 1U << (channel % 8);
    }
    return true;
}

struct JoinRequest {
    uint32_t lowerAuth;
    uint32_t upperAuth;
    uint32_t ssidLength;
    uint8_t ssid[32];
    uint32_t keyLength;
    uint32_t keyCipher;
    uint16_t keyIndex;
    uint8_t key[64];
    uint8_t bssid[6];
    uint8_t peerIsMlo;
    uint8_t peerMldAddress[6];
    uint16_t channelSpec;
    uint16_t rsnLength;
    uint8_t rsn[257];
};

inline bool validCipherKey(uint32_t cipher, uint32_t length, uint16_t flags,
                           uint16_t index, uint32_t rscLength) {
    // Native WCL accepts PMK/MSK for enterprise, not legacy PTK/GTK.
    // Current WCL delivers a 32/48-byte PMK with cipher 9; the older
    // 64-byte MSK form is retained for compatibility.
    (void)flags; // PTK/GTK selectors do not apply to PMK material.
    (void)index;
    const bool pmk = cipher == 6 || cipher == 7;
    return ((pmk && (length == 32 || length == 48)) ||
        (cipher == 9 && (length == 32 || length == 48 || length == 64))) &&
        rscLength <= 8;
}

inline const uint8_t *enterprisePmk(uint32_t cipher, const uint8_t *key,
                                    uint32_t length, size_t expected,
                                    size_t &pmkLength) {
    pmkLength = 0;
    if (!key || (expected != 32 && expected != 48))
        return nullptr;
    if ((cipher == 6 || cipher == 7) && length == expected) {
        pmkLength = expected;
        return key;
    }
    if (cipher != 9 || (length != expected && length != 64))
        return nullptr;
    pmkLength = expected;
    return key;
}

inline bool validRSNOverride(const uint8_t *ie, size_t length) {
    if (!ie || length > 257) return false;
    if (!length) return true;
    if (length < 4 || size_t(ie[1]) + 2 != length) return false;
    if (ie[0] == 48) return ie[2] == 1 && ie[3] == 0;
    return length >= 8 && ie[0] == 221 && ie[2] == 0 && ie[3] == 0x50 &&
        ie[4] == 0xf2 && ie[5] == 1 && ie[6] == 1 && ie[7] == 0;
}

enum class LegacyAuth { Invalid, Open, Wep, Personal, PersonalSAE, Enterprise, EnhancedOpen };
enum class EnterpriseMode : uint8_t { None, Legacy, WPA3Transition, WPA3Only, SuiteB192 };

inline EnterpriseMode enterpriseMode(uint32_t upperAuth) {
    const uint32_t wpa = 1u << 0;
    const uint32_t wpa2 = 1u << 2;
    const uint32_t sha256Enterprise = 1u << 11;
    const uint32_t wpa3Enterprise = 1u << 14;
    if (!(upperAuth & wpa3Enterprise))
        return (upperAuth & (wpa | wpa2 | sha256Enterprise)) ?
            EnterpriseMode::Legacy : EnterpriseMode::None;
    if (upperAuth & wpa)
        return EnterpriseMode::None;
    return (upperAuth & (wpa2 | sha256Enterprise)) ?
        EnterpriseMode::WPA3Transition : EnterpriseMode::WPA3Only;
}

inline bool rsnHasAkm(const uint8_t *ie, size_t length, uint8_t selector) {
    if (!validRSNOverride(ie, length) || length < 8 || ie[0] != 48)
        return false;
    size_t offset = 4;
    if (offset + 4 > length)
        return false;
    offset += 4;
    if (offset + 2 > length)
        return false;
    unsigned pairs = read16(ie + offset);
    offset += 2;
    if (pairs > (length - offset) / 4)
        return false;
    offset += size_t(pairs) * 4;
    if (offset + 2 > length)
        return false;
    unsigned akms = read16(ie + offset);
    offset += 2;
    if (akms > (length - offset) / 4)
        return false;
    for (unsigned i = 0; i < akms; ++i, offset += 4)
        if (ie[offset] == 0 && ie[offset + 1] == 0x0f &&
            ie[offset + 2] == 0xac && ie[offset + 3] == selector)
            return true;
    return false;
}

inline bool rsnHasPairwiseCipher(const uint8_t *ie, size_t length,
                                 uint8_t selector) {
    if (!validRSNOverride(ie, length) || length < 8 || ie[0] != 48)
        return false;
    size_t offset = 8;
    if (offset + 2 > length)
        return false;
    unsigned pairs = read16(ie + offset);
    offset += 2;
    if (pairs > (length - offset) / 4)
        return false;
    for (unsigned i = 0; i < pairs; ++i, offset += 4)
        if (ie[offset] == 0 && ie[offset + 1] == 0x0f &&
            ie[offset + 2] == 0xac && ie[offset + 3] == selector)
            return true;
    return false;
}

inline bool rsnHasGroupMgmtCipher(const uint8_t *ie, size_t length,
                                  uint8_t selector) {
    if (!validRSNOverride(ie, length) || length < 8 || ie[0] != 48)
        return false;
    size_t offset = 4 + 4;
    if (offset + 2 > length)
        return false;
    unsigned pairs = read16(ie + offset);
    offset += 2;
    if (pairs > (length - offset) / 4)
        return false;
    offset += size_t(pairs) * 4;
    if (offset + 2 > length)
        return false;
    unsigned akms = read16(ie + offset);
    offset += 2;
    if (akms > (length - offset) / 4)
        return false;
    offset += size_t(akms) * 4;
    if (offset + 2 + 2 > length)
        return false;
    offset += 2;
    unsigned pmkids = read16(ie + offset);
    offset += 2;
    if (pmkids > (length - offset) / 16 || offset + 4 > length)
        return false;
    offset += size_t(pmkids) * 16;
    return offset + 4 <= length && ie[offset] == 0 &&
        ie[offset + 1] == 0x0f && ie[offset + 2] == 0xac &&
        ie[offset + 3] == selector;
}

inline EnterpriseMode enterpriseMode(const JoinRequest &join) {
    EnterpriseMode mode = enterpriseMode(join.upperAuth);
    if (mode == EnterpriseMode::WPA3Only &&
        rsnHasAkm(join.rsn, join.rsnLength, 12) &&
        rsnHasPairwiseCipher(join.rsn, join.rsnLength, 9))
        return EnterpriseMode::SuiteB192;
    return mode;
}

enum class DerivedCredentialKind : uint8_t { Personal, SAE };
struct DerivedCredentialCache {
    uint8_t valid;
    DerivedCredentialKind kind;
    uint8_t ssidLength;
    uint8_t credentialLength;
    uint8_t resultLength;
    uint8_t ssid[32];
    uint8_t credential[64];
    uint8_t result[64];
};

inline bool matchesDerivedCredential(const DerivedCredentialCache &cache,
                                     DerivedCredentialKind kind,
                                     const uint8_t *ssid, size_t ssidLength,
                                     const uint8_t *credential, size_t credentialLength) {
    return cache.valid && cache.kind == kind && ssid && ssidLength && ssidLength <= 32 &&
        credential && credentialLength && credentialLength <= 63 &&
        cache.resultLength == (kind == DerivedCredentialKind::Personal ? 32 : 64) &&
        cache.ssidLength == ssidLength && cache.credentialLength == credentialLength &&
        memcmp(cache.ssid, ssid, ssidLength) == 0 &&
        memcmp(cache.credential, credential, credentialLength) == 0;
}

inline void rememberDerivedCredential(DerivedCredentialCache &cache,
                                      DerivedCredentialKind kind,
                                      const uint8_t *ssid, size_t ssidLength,
                                      const uint8_t *credential, size_t credentialLength,
                                      const uint8_t *result, size_t resultLength) {
    cache.valid = 1;
    cache.kind = kind;
    cache.ssidLength = uint8_t(ssidLength);
    cache.credentialLength = uint8_t(credentialLength);
    cache.resultLength = uint8_t(resultLength);
    memcpy(cache.ssid, ssid, ssidLength);
    memcpy(cache.credential, credential, credentialLength);
    memcpy(cache.result, result, resultLength);
}

inline bool rsnIsOWE(const uint8_t *ie, size_t length) {

    if (!validRSNOverride(ie, length) || length < 20 || ie[0] != 48)
        return false;
    const uint8_t ccmp[] = {0, 0x0f, 0xac, 4};
    const uint8_t owe[] = {0, 0x0f, 0xac, 18};
    if (memcmp(ie + 4, ccmp, 4) != 0)
        return false;
    size_t offset = 8;
    unsigned pairs = read16(ie + offset);
    offset += 2;
    if (pairs != 1 || offset + 4 + 2 > length || memcmp(ie + offset, ccmp, 4))
        return false;
    offset += 4;
    unsigned akms = read16(ie + offset);
    offset += 2;
    return akms == 1 && offset + 4 <= length && memcmp(ie + offset, owe, 4) == 0;
}

inline LegacyAuth classifyLegacyAuth(const JoinRequest &j) {
    // Values from apple80211_authtype/cipher_type, used by the WCL association request.
    if (!validRSNOverride(j.rsn, j.rsnLength)) return LegacyAuth::Invalid;
    if (j.lowerAuth != 1) return LegacyAuth::Invalid;
    if (rsnIsOWE(j.rsn, j.rsnLength))
        return !j.upperAuth && !j.keyLength ? LegacyAuth::EnhancedOpen : LegacyAuth::Invalid;
    if (!j.upperAuth) {
        if (j.rsnLength) return LegacyAuth::Invalid;
        if (!j.keyLength) return LegacyAuth::Open;
        if (j.keyIndex < 4 && ((j.keyLength == 5 && j.keyCipher == 1) ||
                              (j.keyLength == 13 && j.keyCipher == 2)))
            return LegacyAuth::Wep;
        return LegacyAuth::Invalid;
    }
    const uint32_t personal = (1u << 1) | (1u << 3) | (1u << 10);
    const uint32_t enterprise = (1u << 0) | (1u << 2) | (1u << 11);
    const uint32_t wpa3Enterprise = 1u << 14;
    const uint32_t wpa3FtEnterprise = 1u << 15;
    const uint32_t sae = 1u << 12;
    if (j.upperAuth & ~(personal | enterprise | sae | wpa3Enterprise |
                       wpa3FtEnterprise))
        return LegacyAuth::Invalid;
    if (j.upperAuth & wpa3FtEnterprise) return LegacyAuth::Invalid;
    if ((j.upperAuth & sae) && j.upperAuth != sae) return LegacyAuth::Invalid;
    if ((j.upperAuth & wpa3Enterprise) && (j.upperAuth & (personal | sae)))
        return LegacyAuth::Invalid;
    if ((j.upperAuth & wpa3Enterprise) && (j.upperAuth & (1u << 0)))
        return LegacyAuth::Invalid;
    if ((j.upperAuth & personal) && (j.upperAuth & enterprise)) return LegacyAuth::Invalid;
    if (j.upperAuth & personal) {
        if (j.keyLength == 32 && (j.keyCipher == 6 || j.keyCipher == 7))
            return LegacyAuth::Personal;
        if (j.keyCipher == 10 && j.keyLength >= 8 && j.keyLength <= 63 &&
            !memchr(j.key, 0, j.keyLength))
            return LegacyAuth::Personal;
        return LegacyAuth::Invalid;
    }
    // Native WCL carries the raw SAE password (cipher 10), not a PMK.
    if (j.upperAuth == sae) {
        if (j.keyLength < 1 || j.keyLength > 63 || j.keyCipher != 10)
            return LegacyAuth::Invalid;
        if (j.rsnLength >= 8 &&
            (j.rsn[4] != 0 || j.rsn[5] != 0x0f || j.rsn[6] != 0xac ||
             j.rsn[7] != 4))
            return LegacyAuth::Invalid;
        return LegacyAuth::PersonalSAE;
    }
    if ((j.upperAuth & enterprise) || (j.upperAuth & wpa3Enterprise))
        return (!j.keyLength || (j.keyLength == 32 && (j.keyCipher == 6 || j.keyCipher == 7)) ||
                (j.keyLength == 48 && (j.keyCipher == 6 || j.keyCipher == 7))) ?
            LegacyAuth::Enterprise : LegacyAuth::Invalid;
    return LegacyAuth::Invalid;
}

inline bool decodeJoin(const void *buffer, size_t length, JoinRequest &out) {
    if (!buffer || length < 0x218)
        return false;
    const uint8_t *p = static_cast<const uint8_t *>(buffer);
    uint32_t count = read32(p + 0x214), ssidLength = read32(p + 0x1c);
    uint32_t keyLength = read32(p + 0x44);
    uint16_t rsnLength = read16(p + 0xd4);
    if (!count || count > 10 || !ssidLength || ssidLength > 32 ||
        keyLength > 64 || rsnLength > 257 || length < 0x218 + size_t(count) * 18)
        return false;
    if (p[0x21c] & 1)
        return false;
    uint8_t addressBits = 0;
    for (unsigned i = 0; i < 6; ++i)
        addressBits |= p[0x21c + i];
    if (!addressBits)
        return false;
    out = {};
    out.lowerAuth = read32(p + 0x10);
    out.upperAuth = read32(p + 0x14);
    out.ssidLength = ssidLength;
    memcpy(out.ssid, p + 0x20, ssidLength);
    out.keyLength = keyLength;
    out.keyCipher = read32(p + 0x48);
    out.keyIndex = read16(p + 0x4e);
    memcpy(out.key, p + 0x50, keyLength);
    memcpy(out.bssid, p + 0x21c, 6);
    out.peerIsMlo = (p[0x1e0] & 0x80) != 0;
    if (out.peerIsMlo) {
        uint8_t mldAddressBits = 0;
        for (unsigned i = 0; i < 6; ++i)
            mldAddressBits |= p[0x1d7 + i];
        if (!mldAddressBits || (p[0x1d7] & 1))
            return false;
        memcpy(out.peerMldAddress, p + 0x1d7, 6);
    }
    out.channelSpec = read16(p + 0x228);
    out.rsnLength = rsnLength;
    memcpy(out.rsn, p + 0xd6, rsnLength);
    return true;
}

}
#endif
