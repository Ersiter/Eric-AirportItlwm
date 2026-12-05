//
//  ItlWow.hpp
//  AirportItlwm
//
//  Shared Wake-on-WLAN policy between the airport interface and Intel HAL.
//

#ifndef ItlWow_hpp
#define ItlWow_hpp

#include <IOKit/IOLib.h>

enum {
    ItlWowMaxPatterns = 20,
    ItlWowMaxPatternLength = 128,
    ItlWowWakeConditionMagicPacket = 0,
    ItlWowWakeConditionNetPattern = 1,
    ItlWowWakeConditionDisassociated = 2,
    ItlWowWakeConditionDeauthenticated = 3,
    ItlWowWakeConditionRetrogradeTsf = 4,
    ItlWowWakeConditionBeaconLoss = 5,
};

struct ItlWowRekeyMaterial {
    uint8_t kck[32];
    uint8_t kek[32];
    uint8_t kckLength;
    uint8_t kekLength;
    uint64_t replayCounter;
    uint32_t akm;
    uint32_t gtkCipher;
    uint32_t igtkCipher;
    uint32_t bigtkCipher;
    bool valid;
};

struct ItlWowConfig {
    bool enabled;
    bool magicPacket;
    uint8_t wakeConditions;
    uint32_t beaconLossTime;
    uint32_t patternCount;
    uint8_t patternLengths[ItlWowMaxPatterns];
    uint8_t patterns[ItlWowMaxPatterns][ItlWowMaxPatternLength];
    ItlWowRekeyMaterial rekey;
};

#endif /* ItlWow_hpp */
