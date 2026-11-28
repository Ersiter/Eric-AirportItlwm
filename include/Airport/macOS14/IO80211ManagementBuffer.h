//
//  IO80211ManagementBuffer.h  (macOS 14, Sonoma 23J631)
//  AirportItlwm
//
//  IO80211's management frame buffers as the AWDL path uses them on Sonoma.
//  As on Sequoia, IO80211Buffer has no virtual methods: returnBuffer,
//  getCapacity, setLength and getBytesNoCopy are ordinary exports. The pool is
//  the virtual interface's, not the controller's.
//
#pragma once
#include <libkern/c++/OSObject.h>

class IO80211Buffer : public OSObject {
    IO80211Buffer();
public:
    void returnBuffer();                                 // __ZN13IO80211Buffer12returnBufferEv
    size_t getCapacity() const;                          // __ZNK13IO80211Buffer11getCapacityEv
    void setLength(size_t);                              // __ZN13IO80211Buffer9setLengthEm
    void *getBytesNoCopy();                              // __ZN13IO80211Buffer14getBytesNoCopyEv
};

class IO80211BufferPool : public OSObject {
    IO80211BufferPool();
public:
    IO80211Buffer *getBuffer();                          // __ZN17IO80211BufferPool9getBufferEv
};

class IO80211VirtualInterface;
extern "C" IO80211BufferPool *itlGetMgmtFramePool(IO80211VirtualInterface *)
    __asm__("__ZN23IO80211VirtualInterface16getMgmtFramePoolEv");
// Consumes the pool-buffer lease on every path: it returns the buffer itself or
// hands it to the peer manager. Do not return it twice.
extern "C" void itlSubmitMgmtFrame(IO80211VirtualInterface *, IO80211Buffer *, unsigned int, void *, unsigned long)
    __asm__("__ZN23IO80211VirtualInterface11bpfTapInputEP13IO80211BufferjPvm");
