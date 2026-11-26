#ifndef ItlAWDLPeerCounts_hpp
#define ItlAWDLPeerCounts_hpp

#include <stdint.h>
#include <string.h>

/*
 * IO80211AWDLPeerManager::monitorAWDLDataMode decides from two packet counters in the peer manager's state whether
 * AirDrop data is flowing, and only then calls setDataMode, which holds the availability windows open for the transfer.
 * The counters are bumped by IO80211PeerManager::inputPacket (receive) and preQueuePacket (transmit). Our awdl0 delivers
 * received frames and takes transmitted ones without going through either, so macOS reads zero on both: in 97 captures,
 * 2751 readings of "In AW: Tx:0 Rx:0 Prev Tx:0 Rx:0 ... indatamode 0 timeinmSecToStayInDataMode:512", none different,
 * also in the ones where a file arrived.
 *
 * The state sits behind the peer manager's +0x18 and the offsets move between builds: 25E246 (macOS 26.4) RX +0x79c and
 * TX +0x7b0, 24H241 (macOS 15.8.3) +0x78c and +0x7a0, each read from the disassembly of monitorAWDLDataMode and
 * of inputPacket ("incl 0x79c(%rcx)") and preQueuePacket. A table per build would go stale, so the offsets are read from
 * monitorAWDLDataMode's own code: it loads the state with "mov rcx, [rbx+0x18]" and, within a few instructions, the two
 * counters with "mov r32, [rcx+disp32]", the transmit one 0x14 above the receive one.
 */
namespace ItlAWDL {

static constexpr uint32_t kPeerCountsTxOverRx = 0x14;

// code: the first bytes of monitorAWDLDataMode. True and both offsets only when the pattern is found exactly once.
inline bool peerCountOffsets(const uint8_t *code, size_t size, uint32_t *rx, uint32_t *tx)
{
    bool found = false;
    for (size_t i = 0; i + 4 <= size; i++) {
        if (code[i] != 0x48 || code[i + 1] != 0x8B || code[i + 2] != 0x4B || code[i + 3] != 0x18)
            continue;                                   // mov rcx, [rbx+0x18]
        uint32_t first = 0;
        for (size_t j = i + 4; j + 6 <= size && j < i + 4 + 40; j++) {
            if (code[j] != 0x8B || (code[j + 1] & 0xC7) != 0x81)
                continue;                               // mov r32, [rcx+disp32]
            int32_t disp;
            memcpy(&disp, code + j + 2, sizeof(disp));
            if (disp < 0x600 || disp > 0xa00)
                continue;
            if (!first) {
                first = (uint32_t)disp;
            } else if ((uint32_t)disp == first + kPeerCountsTxOverRx) {
                if (found && (*rx != first))
                    return false;
                *rx = first;
                *tx = (uint32_t)disp;
                found = true;
                break;
            }
        }
    }
    return found;
}


// macOS 27 reads the counts through IO80211PeerManager::getUnicastPackets{Input,Output}Count, whose code ends in
// "mov eax, [rcx+disp32]" after a call to the driver (the interface's getTotalUnicast*PacketCount). Both are
// read from that one load; the function has exactly one.
inline bool getterCountOffset(const uint8_t *code, size_t size, uint32_t *offset)
{
    bool found = false;
    for (size_t i = 0; i + 6 <= size; i++) {
        if (code[i] != 0x8B || code[i + 1] != 0x81)
            continue;                                   // mov eax, [rcx+disp32]
        int32_t disp;
        memcpy(&disp, code + i + 2, sizeof(disp));
        if (disp < 0x600 || disp > 0xa00)
            continue;
        if (found && *offset != (uint32_t)disp)
            return false;
        *offset = (uint32_t)disp;
        found = true;
    }
    return found;
}

}

#endif
