#pragma once

#include <stdint.h>

struct ieee80211com;

namespace IwmAwdlAgg {
// Called on the AWDL timer workloop after its queue and slot checks.
bool wake(ieee80211com *ic, unsigned channel, uint64_t slot, bool stalled);
void beginPass(ieee80211com *ic, uint64_t slot);
void endPass(ieee80211com *ic);
void activityChanged(ieee80211com *ic);
void cancel(ieee80211com *ic);
}
