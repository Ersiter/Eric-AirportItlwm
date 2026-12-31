//
//  AirportItlwmV2.cpp
//  AirportItlwm-Sonoma
//
//  Created by qcwap on 2023/6/27.
//  Copyright © 2023 钟先耀. All rights reserved.
//

#include <HAL/ItlSapChannel.hpp>
#include <HAL/ItlChannelPolicy.hpp>
#include "AirportItlwmV2.hpp"
#include "HAL/ItlCountryLocalePolicy.hpp"
#include "AirportItlwmAWDLInterface.hpp"
#include "AirportItlwmSapInterface.hpp"
#ifdef AIRPORT_WCL
#include <IOKit/pwr_mgt/RootDomain.h>
#endif
#include <HAL/ItlAWDLBootArg.hpp>
#include <sys/_netstat.h>
#include <crypto/sha1.h>
#include <net80211/ieee80211_priv.h>
#include <net80211/ieee80211_var.h>

#include "AirportItlwmSkywalkInterface.hpp"
#include "IOPCIEDeviceWrapper.hpp"

#if defined(AIRPORT_WCL) && __IO80211_TARGET != __MAC_15_2
// Check the actual Apple classes once, where registration uses both expansion pointers.
static_assert(__offsetof(IOSkywalkNetworkInterface, mExpansionData) == 0xc0, "WCL ABI offset");
static_assert(__offsetof(IOSkywalkEthernetInterface, mExpansionData2) == 0x118, "WCL ABI offset");
#endif

#define super IO80211Controller
OSDefineMetaClassAndStructors(AirportItlwm, IO80211Controller);
OSDefineMetaClassAndStructors(CTimeout, OSObject)

IO80211WorkQueue *_fWorkloop;
IOCommandGate *_fCommandGate;

// A torn-down HAL must never be handed to the next controller candidate: the wrapper drops its reference so
// probe() rejects the retry instead of attaching a HAL whose rings and 802.11 state are already gone.
static void dropWrapperHAL(IOService *provider)
{
    IOPCIEDeviceWrapper *wrapper = OSDynamicCast(IOPCIEDeviceWrapper, provider);
    if (wrapper)
        wrapper->dropHAL();
}

void AirportItlwm::releaseAll()
{
    if (fWatchdogWorkLoop) {
        if (watchdogTimer) {
            watchdogTimer->cancelTimeout();
            fWatchdogWorkLoop->removeEventSource(watchdogTimer);
            watchdogTimer->release();
            watchdogTimer = NULL;
        }
        fWatchdogWorkLoop->release();
        fWatchdogWorkLoop = NULL;
    }
#ifdef AIRPORT_WCL
    if (fNetIf)
        static_cast<AirportItlwmSkywalkInterface *>(fNetIf)->stopWCL();
    OSSafeReleaseNULL(driverFaultReporter);
    OSSafeReleaseNULL(driverCoreFaultReporter);
    OSSafeReleaseNULL(driverFaultStream);
    OSSafeReleaseNULL(driverLogger);
    // Stop only successfully started pipes, while their owner workloop exists.
    if (driverSnapshotsPipeStarted) {
        driverSnapshotsPipe->CCPipe::stopPipe();
        driverSnapshotsPipeStarted = false;
    }
    if (driverDataPathPipeStarted) {
        driverDataPathPipe->CCPipe::stopPipe();
        driverDataPathPipeStarted = false;
    }
    if (driverLogPipeStarted) {
        driverLogPipe->CCPipe::stopPipe();
        driverLogPipeStarted = false;
    }
#endif
    OSSafeReleaseNULL(driverLogPipe);
    OSSafeReleaseNULL(driverDataPathPipe);
    OSSafeReleaseNULL(driverSnapshotsPipe);
#ifndef AIRPORT_WCL
    OSSafeReleaseNULL(driverFaultReporter);
#endif
    if (fHalService) {
        fHalService->release();
        fHalService = NULL;
    }
    if (_fWorkloop) {
        if (_fCommandGate) {
//            _fCommandGate->disable();
            _fWorkloop->removeEventSource(_fCommandGate);
            _fCommandGate->release();
            _fCommandGate = NULL;
        }
        if (scanSource) {
            scanSource->cancelTimeout();
            scanSource->disable();
            _fWorkloop->removeEventSource(scanSource);
            scanSource->release();
            scanSource = NULL;
        }
    }
    unregistPM();
}

void AirportItlwm::
eventHandler(struct ieee80211com *ic, int msgCode, void *data)
{
    AirportItlwm *that = OSDynamicCast(AirportItlwm, ic->ic_ac.ac_if.controller);
#ifdef AIRPORT_WCL
    if (!that)
        return;
#endif
    IO80211SkywalkInterface *interface = that->fNetIf;
    if (!interface)
        return;
#ifdef AIRPORT_WCL
    static_cast<AirportItlwmSkywalkInterface *>(interface)->handleWCLEvent(msgCode, data);
#else
    switch (msgCode) {
        case IEEE80211_EVT_COUNTRY_CODE_UPDATE:
            if (data)
                ItlCountryLocale::copyCountryCode(that->geo_location_cc, static_cast<const char *>(data));
            interface->postMessage(APPLE80211_M_COUNTRY_CODE_CHANGED, NULL, 0, 0);
            break;
        case IEEE80211_EVT_STA_ASSOC_DONE:
            interface->postMessage(APPLE80211_M_ASSOC_DONE, NULL, 0, 0);
            break;
        case IEEE80211_EVT_STA_DEAUTH:
            interface->postMessage(APPLE80211_M_DEAUTH_RECEIVED, NULL, 0, 0);
            break;
        default:
            break;
    }
#endif
}

#include "HAL/ItlRadioCapabilitiesAdapter.hpp"

#if defined(AIRPORT_WCL) && __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
static void publishRadioCapabilities(IOService *owner, ItlHalService *hal, bool awdlEnabled,
                                     bool magicSupported, bool magicEnabled)
{
    char summary[128];
    const auto caps = ItlRadio::snapshot(hal, awdlEnabled, magicSupported, magicEnabled);
    ItlRadio::format(caps, summary, sizeof(summary), snprintf);
    OSObject *previous = owner->copyProperty("RadioCapabilities");
    auto *value = OSDynamicCast(OSString, previous);
    if (!value || !value->isEqualTo(summary))
        owner->setProperty("RadioCapabilities", summary);
    if (previous) previous->release();
}
#endif

void AirportItlwm::watchdogAction(IOTimerEventSource *timer)
{
    struct _ifnet *ifp = &fHalService->get80211Controller()->ic_ac.ac_if;
    (*ifp->if_watchdog)(ifp);
#if defined(AIRPORT_WCL) && __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
    if (fHalAttached)
        publishRadioCapabilities(this, fHalService, fAWDLEnabled,
                                 magicPacketSupported, magicPacketEnabled);
#endif

    watchdogTimer->setTimeoutMS(kWatchDogTimerPeriod);
}

void AirportItlwm::fakeScanDone(OSObject *owner, IOTimerEventSource *sender)
{
#ifndef AIRPORT_WCL
    UInt32 msg = 0;
#endif
    AirportItlwm *that = (AirportItlwm *)owner;
#ifdef AIRPORT_WCL
    if (that->fNetIf)
        static_cast<AirportItlwmSkywalkInterface *>(that->fNetIf)->completeWCLScan();
#else
    that->fNetIf->postMessage(APPLE80211_M_SCAN_DONE, &msg, 4, 0);
#endif
}

bool AirportItlwm::init(OSDictionary *properties)
{
    XYLog("%s\n", __PRETTY_FUNCTION__);
    bool ret = super::init(properties);
    awdlSyncEnable = true;
    fHalAttached = false;
    fAWDLEnabled = false;
#ifdef AIRPORT_WCL
    fAWDLIf = nullptr;
    fSapIf = nullptr;
    fLLWIf = nullptr;
    fLLWBsdIf = nullptr;
    fCreatingLLW = false;
    fLLWAttached = false;
    fLLWStarted = false;
    memset(&fLLWMac, 0, sizeof(fLLWMac));
    fLLWNetInfo = fLLWEthInfo = fAWDLNetInfo = fAWDLEthInfo = nullptr;
    fSapNetInfo = fSapEthInfo = nullptr;
#endif
    power_state = 0;
    pmPolicyMaker = nullptr;
    magicPacketSupported = false;
    magicPacketEnabled = false;
    wowSession = false;
    enableAwaitingPowerOn = false;
    enableDeferrals = 0;
#ifdef AIRPORT_WCL
    lidRadioWasUp = false;
    lidFirmwareReady = false;
    lidWakeWaiting = false;
    radioOffGeneration = 0;
    sleepRadioGeneration = 0;
#endif
    memset(geo_location_cc, 0, sizeof(geo_location_cc));
    return ret;
}

IOService* AirportItlwm::probe(IOService *provider, SInt32 *score)
{
    XYLog("%s\n", __PRETTY_FUNCTION__);
    IOPCIEDeviceWrapper *wrapper = OSDynamicCast(IOPCIEDeviceWrapper, provider);
    if (!wrapper) {
        XYLog("%s Not a IOPCIEDeviceWrapper instance\n", __FUNCTION__);
        return NULL;
    }
    pciNub = wrapper->pciNub;
    OSSafeReleaseNULL(fHalService);
    fHalService = wrapper->fHalService;
    if (fHalService)
        fHalService->retain();
    if (!pciNub || !fHalService) {
        XYLog("%s Not a valid IOPCIEDeviceWrapper instance\n", __FUNCTION__);
        return NULL;
    }
    return super::probe(provider, score);
}

#define LOWER32(x)  ((uint64_t)(x) & 0xffffffff)
#define HIGHER32(x) ((uint64_t)(x) >> 32)

bool AirportItlwm::
initCCLogs()
{
    CCPipeOptions driverLogOptions = { 0 };
    driverLogOptions.pipe_type = 0;
    driverLogOptions.log_data_type = 1;
    driverLogOptions.pipe_size = 0x200000;
    driverLogOptions.min_log_size_notify = 0xccccc;
    driverLogOptions.notify_threshold = 1000;
    strlcpy(driverLogOptions.file_name, "Itlwm_Logs", sizeof(driverLogOptions.file_name));
    snprintf(driverLogOptions.name, sizeof(driverLogOptions.name), "wlan%d", 0);
    strlcpy(driverLogOptions.directory_name, "WiFi", sizeof(driverLogOptions.directory_name));
    driverLogOptions.pad9 = 0x1000000;
    driverLogOptions.pad10 = 2;
    driverLogOptions.file_options = 0;
    driverLogOptions.log_policy = 0;
    driverLogPipe = CCPipe::withOwnerNameCapacity(this, "com.zxystd.AirportItlwm", "DriverLogs", &driverLogOptions);
    XYLog("%s driverLogPipeRet %d\n", __FUNCTION__, driverLogPipe != NULL);
#ifdef AIRPORT_WCL
    if (!driverLogPipe || !getWorkLoop())
        return false;
    // The factory only initializes the pipe. startPipe creates its event sources.
    // Qualify the native method: do not dispatch through the legacy CCPipe header.
    driverLogPipeStarted = driverLogPipe->CCPipe::startPipe();
    if (!driverLogPipeStarted)
        return false;
    CCStreamOptions loggerOptions = {};
    CCStream *logger = CCStream::withPipeAndName(driverLogPipe, "AirportItlwm", &loggerOptions);
    driverLogger = OSDynamicCast(CCLogStream, logger);
    if (!driverLogger) {
        OSSafeReleaseNULL(logger);
        return false;
    }
#endif

    memset(&driverLogOptions, 0, sizeof(driverLogOptions));
    driverLogOptions.pipe_type = 0;
    driverLogOptions.log_data_type = 0;
    driverLogOptions.pipe_size = 0x200000;
    driverLogOptions.min_log_size_notify = 0xccccc;
    driverLogOptions.notify_threshold = 1000;
    strlcpy(driverLogOptions.file_name, "AppleBCMWLAN_Datapath", sizeof(driverLogOptions.file_name));
    strlcpy(driverLogOptions.directory_name, "WiFi", sizeof(driverLogOptions.directory_name));
    driverLogOptions.pad9 = HIGHER32(0x202800000);
    driverLogOptions.pad10 = LOWER32(0x202800000);
    driverLogOptions.file_options = 0;
    driverLogOptions.log_policy = 0;
    driverDataPathPipe = CCPipe::withOwnerNameCapacity(this, "com.zxystd.AirportItlwm", "DatapathEvents", &driverLogOptions);
    XYLog("%s driverDataPathPipeRet %d\n", __FUNCTION__, driverDataPathPipe != NULL);
#ifdef AIRPORT_WCL
    if (!driverDataPathPipe)
        return false;
    driverDataPathPipeStarted = driverDataPathPipe->CCPipe::startPipe();
    if (!driverDataPathPipeStarted)
        return false;
#endif

    memset(&driverLogOptions, 0, sizeof(driverLogOptions));
    driverLogOptions.pipe_type = 0x200000001;
    driverLogOptions.log_data_type = 2;
    strlcpy(driverLogOptions.file_name, "StateSnapshots", sizeof(driverLogOptions.file_name));
    strlcpy(driverLogOptions.name, "0", sizeof(driverLogOptions.name));
    strlcpy(driverLogOptions.directory_name, "WiFi", sizeof(driverLogOptions.directory_name));
    driverLogOptions.pipe_size = 128;
    driverSnapshotsPipe = CCPipe::withOwnerNameCapacity(this, "com.zxystd.AirportItlwm", "StateSnapshots", &driverLogOptions);
    XYLog("%s driverSnapshotsPipeRet %d\n", __FUNCTION__, driverSnapshotsPipe != NULL);
#ifdef AIRPORT_WCL
    if (!driverSnapshotsPipe)
        return false;
    driverSnapshotsPipeStarted = driverSnapshotsPipe->CCPipe::startPipe();
    if (!driverSnapshotsPipeStarted)
        return false;
#endif

    CCStreamOptions faultReportOptions = { 0 };
    faultReportOptions.stream_type = 1;
    faultReportOptions.console_level = 0xFFFFFFFFFFFFFFFF;
#ifdef AIRPORT_WCL
    driverFaultStream = CCStream::withPipeAndName(driverSnapshotsPipe, "FaultReporter", &faultReportOptions);
    CCDataStream *dataStream = OSDynamicCast(CCDataStream, driverFaultStream);
    if (!dataStream || !_fWorkloop) {
        return false;
    }
    driverCoreFaultReporter = CCFaultReporter::withStreamWorkloop(dataStream, _fWorkloop);
    if (!driverCoreFaultReporter) {
        return false;
    }
    driverFaultReporter = IO80211FaultReporter::allocWithParams(driverCoreFaultReporter);
    if (!OSDynamicCast(CommonFaultReporter, driverFaultReporter)) {
        return false;
    }
#else
    driverFaultReporter = CCStream::withPipeAndName(driverSnapshotsPipe, "FaultReporter", &faultReportOptions);
#endif
    XYLog("%s driverFaultReporterRet %d\n", __FUNCTION__, driverFaultReporter != NULL);
    return driverLogPipe && driverDataPathPipe && driverSnapshotsPipe && driverFaultReporter;
}

extern const char *hexdump(uint8_t *buf, size_t len);

bool AirportItlwm::start(IOService *provider)
{
    // The IO80211 / Skywalk vtables these builds subclass differ in every macOS generation (macOS 27 added five
    // IOSkywalkNetworkInterface virtuals at slot 323), so an unmatched kernel would dispatch to the wrong methods.
#if __IO80211_TARGET == __MAC_15_2
#ifdef ITL_SEQUOIA_24D_ABI
    if (version_major != 24 || version_minor < 2 || version_minor > 3) {
        XYLogF("macOS 15.2-15.3 ABI required; found Darwin %d.%d\n", version_major, version_minor);
        return false;
    }
#else
    if (version_major != 24 || version_minor < 4) {
        XYLogF("macOS 15.4 or later within macOS 15 required; found Darwin %d.%d\n", version_major, version_minor);
        return false;
    }
#endif
#elif defined(ITL_MACOS27)
    if (version_major != 27) {
        XYLogF("this kext is for macOS 27, not starting on Darwin %d.%d\n", version_major, version_minor);
        return false;
    }
#elif __IO80211_TARGET == __MAC_14_4
    // IO80211FamilyV2 changed at 14.4 (Darwin 23.4); the 14.0 target is for 14.0 to 14.3.
    if (version_major != 23 || version_minor < 4) {
        XYLogF("this kext is for macOS 14.4 to 14, not starting on Darwin %d.%d\n", version_major, version_minor);
        return false;
    }
#elif __IO80211_TARGET == __MAC_14_0
    if (version_major != 23 || version_minor >= 4) {
        XYLogF("this kext is for macOS 14.0 to 14.3, not starting on Darwin %d.%d\n", version_major, version_minor);
        return false;
    }
#elif __IO80211_TARGET == __MAC_26_0
#ifdef ITL_TAHOE_25D2140
    if (version_major != 25 || version_minor > 3) {
        XYLogF("macOS 26.0-26.3 ABI required; found Darwin %d.%d\n", version_major, version_minor);
        return false;
    }
#else
    if (version_major != 25 || version_minor < 4) {
        XYLogF("macOS 26.4 or later within macOS 26 required; found Darwin %d.%d\n", version_major, version_minor);
        return false;
    }
#endif
#endif
    XYLog("%s\n", __PRETTY_FUNCTION__);
    struct IOSkywalkEthernetInterface::RegistrationInfo registInfo;
    int boot_value = 0;

    UInt8 builtIn = 0;
    setProperty("built-in", OSData::withBytes(&builtIn, sizeof(builtIn)));
    setProperty("DriverKitDriver", kOSBooleanFalse);
#ifdef AIRPORT_WCL
    if (!initCCLogs()) {
        releaseAll();
        return false;
    }
#endif
    if (!super::start(provider)) {
#ifdef AIRPORT_WCL
        releaseAll();
#endif
        return false;
    }
    pciNub->setBusMasterEnable(true);
    pciNub->setIOEnable(true);
    pciNub->setMemoryEnable(true);
    pciNub->configWrite8(0x41, 0);
    if (pciNub->requestPowerDomainState(kIOPMPowerOn,
                                        (IOPowerConnection *) getParentEntry(gIOPowerPlane), IOPMLowestState) != IOPMNoErr) {
        super::stop(provider);
        return false;
    }
    if (initPCIPowerManagment(pciNub) == false) {
        super::stop(pciNub);
        return false;
    }
    if (_fWorkloop == NULL) {
        XYLog("No _fWorkloop!!\n");
        super::stop(pciNub);
        releaseAll();
        return false;
    }
    _fCommandGate = IOCommandGate::commandGate(this, (IOCommandGate::Action)AirportItlwm::tsleepHandler);
    if (_fCommandGate == 0) {
        XYLog("No command gate!!\n");
        super::stop(pciNub);
        releaseAll();
        return false;
    }
    _fWorkloop->addEventSource(_fCommandGate);
    const IONetworkMedium *primaryMedium;
    if (!createMediumTables(&primaryMedium) ||
        !setCurrentMedium(primaryMedium) || !setSelectedMedium(primaryMedium)) {
        XYLogF("setup medium fail\n");
        releaseAll();
        return false;
    }
    fHalService->initWithController(this, _fWorkloop, _fCommandGate);
    fHalService->get80211Controller()->ic_event_handler = eventHandler;

    if (PE_parse_boot_argn("-novht", &boot_value, sizeof(boot_value)))
        fHalService->get80211Controller()->ic_userflags |= IEEE80211_F_NOVHT;
    if (PE_parse_boot_argn("-noht40", &boot_value, sizeof(boot_value)))
        fHalService->get80211Controller()->ic_userflags |= IEEE80211_F_NOHT40;

#ifdef AIRPORT_WCL
    // HE/EHT is on for every card whose firmware can do it; itlwm_he=0 turns it off.
    int he_enabled = -1;
    if (PE_parse_boot_argn("itlwm_he", &he_enabled, sizeof(he_enabled)))
        fHalService->get80211Controller()->ic_he_boot = he_enabled == 0 ? 2 : 1;
    if (he_enabled != 0)
        fHalService->get80211Controller()->ic_userflags |= IEEE80211_F_HEON;
#endif
#ifdef ITL_AWDL_TARGET
    fAWDLEnabled = itlAWDLEnabled();
    if (fAWDLEnabled) {
        // A macOS update that moves Apple's AWDL table would make awdl0 panic: plain Wi-Fi instead.
        const char *blocked = AirportItlwmAWDLInterface::nativeTableMismatch();
        setProperty("AWDLBuildCheck", blocked ? blocked : "verified");
        if (blocked) {
            XYLogF("AWDL disabled: %s\n", blocked);
            fAWDLEnabled = false;
        }
    }
    if (fAWDLEnabled) {
        XYLogF("experimental AWDL enabled\n");
        fHalService->get80211Controller()->ic_awdl_action_handler = awdlActionFrameHandler;
        fHalService->get80211Controller()->ic_awdl_data_handler = awdlDataFrameHandler;
        fHalService->get80211Controller()->ic_awdl_umi_ack = awdlUnicastMIAck;
        fHalService->get80211Controller()->ic_awdl_ba_tx_ready = awdlBaTxReady;
        fHalService->get80211Controller()->ic_awdl_ba_accept =
            itlAWDLBootFlag("-itlawdlbaaccept") ? 1 : 0;
    }
#endif

#if __IO80211_TARGET >= __MAC_14_0
    int wfdArg = 0;
    fHalService->get80211Controller()->ic_wfd_source =
        !PE_parse_boot_argn("-noitlwfd", &wfdArg, sizeof(wfdArg));
#endif
    if (!fHalService->attach(pciNub)) {
        XYLogF("attach fail\n");
        super::stop(pciNub);
        dropWrapperHAL(provider);
        releaseAll();
        return false;
    }
    fHalAttached = true;
#if __IO80211_TARGET >= __MAC_14_0
    if (fHalService->get80211Controller()->ic_wfd_source)
        pciNub->setProperty("AirportItlwm-WFDSource", true);
#endif
#ifdef ITL_AWDL_TARGET
    if (fAWDLEnabled && !ItlRadio::hasListener(fHalService->get80211Controller())) {
        // Register awdl0 only when this firmware and HAL installed a listener.
        XYLogF("AWDL off: no AirDrop support for this card\n");
        setProperty("AWDLBuildCheck", "blocked: no AirDrop support for this card");
        fAWDLEnabled = false;
        fHalService->get80211Controller()->ic_awdl_action_handler = NULL;
        fHalService->get80211Controller()->ic_awdl_data_handler = NULL;
        fHalService->get80211Controller()->ic_awdl_umi_ack = NULL;
        fHalService->get80211Controller()->ic_awdl_ba_accept = 0;
    }
#endif
    bool netIfServiceAttached = false;
    bool netIfInterfaceAttached = false;
    bool netIfStarted = false;
    void *ownNetReg = nullptr;
    void *ownEthReg = nullptr;
    auto failStart = [&]() -> bool {
        if (fNetIf) {
            if (fNetIf->mExpansionData && ownNetReg &&
                fNetIf->mExpansionData->fRegistrationInfo == ownNetReg)
                fNetIf->mExpansionData->fRegistrationInfo = nullptr;
            if (fNetIf->mExpansionData2 && ownEthReg &&
                fNetIf->mExpansionData2->fRegistrationInfo == ownEthReg)
                fNetIf->mExpansionData2->fRegistrationInfo = nullptr;
            if (netIfInterfaceAttached)
                detachInterface(fNetIf, true);
            if (!netIfInterfaceAttached && netIfStarted)
                fNetIf->stop(this);
            if (!netIfInterfaceAttached && netIfServiceAttached)
                fNetIf->detach(this);
            OSSafeReleaseNULL(fNetIf);
        }
        if (ownNetReg)
            IOFree(ownNetReg, sizeof(struct IOSkywalkNetworkInterface::RegistrationInfo));
        if (ownEthReg)
            IOFree(ownEthReg, sizeof(struct IOSkywalkEthernetInterface::RegistrationInfo));
        if (bsdInterface) {
            detachInterface(bsdInterface, true);
            bsdInterface = nullptr;
        }
        if (fHalAttached) {
            fHalAttached = false;
            fHalService->detach(pciNub);
            dropWrapperHAL(provider);
        }
        super::stop(provider);
        releaseAll();
        return false;
    };

    fWatchdogWorkLoop = _fWorkloop;
    if (fWatchdogWorkLoop == NULL) {
        XYLogF("init watchdog workloop fail\n");
        return failStart();
    }
    fWatchdogWorkLoop->retain();
    watchdogTimer = IOTimerEventSource::timerEventSource(this, OSMemberFunctionCast(IOTimerEventSource::Action, this, &AirportItlwm::watchdogAction));
    if (!watchdogTimer) {
        XYLogF("init watchdog fail\n");
        return failStart();
    }
    fWatchdogWorkLoop->addEventSource(watchdogTimer);
    scanSource = IOTimerEventSource::timerEventSource(this, &fakeScanDone);
#ifdef AIRPORT_WCL
    if (!scanSource || _fWorkloop->addEventSource(scanSource) != kIOReturnSuccess)
        return failStart();
#else
    if (!scanSource || _fWorkloop->addEventSource(scanSource) != kIOReturnSuccess)
        return failStart();
#endif
    scanSource->enable();

    fNetIf = new AirportItlwmSkywalkInterface;
#ifdef AIRPORT_WCL
    if (!fNetIf || !static_cast<AirportItlwmSkywalkInterface *>(fNetIf)->init(this)) {
#else
    if (!fNetIf || !fNetIf->init(this)) {
#endif
        XYLogF("Skywalk interface init fail\n");
        return failStart();
    }
    fNetIf->setInterfaceRole(1);
    fNetIf->setInterfaceId(1);

#ifndef AIRPORT_WCL
    if (!initCCLogs()) {
        XYLogF("CCLog init fail\n");
        return failStart();
    }
#endif
    if (!fNetIf->attach(this)) {
        XYLogF("attach to service fail\n");
        return failStart();
    }
    netIfServiceAttached = true;
    if (!attachInterface(fNetIf, this)) {
        XYLogF("attach to interface fail\n");
        return failStart();
    }
    netIfInterfaceAttached = true;
    if (!IONetworkController::attachInterface((IONetworkInterface **)&bsdInterface,
#ifdef AIRPORT_WCL
                                             false
#else
                                             true
#endif
                                             )) {
        XYLogF("attach to IONetworkController interface fail\n");
        return failStart();
    }
    memset(&registInfo, 0, sizeof(registInfo));
    if (!fNetIf->initRegistrationInfo(&registInfo, 1, sizeof(registInfo))) {
        XYLogF("initRegistrationInfo fail\n");
        return failStart();
    }
    ownNetReg = IOMalloc(sizeof(struct IOSkywalkNetworkInterface::RegistrationInfo));
    ownEthReg = IOMalloc(sizeof(struct IOSkywalkEthernetInterface::RegistrationInfo));
    if (!ownNetReg || !ownEthReg)
        return failStart();
    fNetIf->mExpansionData->fRegistrationInfo = (struct IOSkywalkNetworkInterface::RegistrationInfo *)ownNetReg;
    fNetIf->mExpansionData2->fRegistrationInfo = (struct IOSkywalkEthernetInterface::RegistrationInfo *)ownEthReg;
    memcpy(fNetIf->mExpansionData->fRegistrationInfo, &registInfo, sizeof(registInfo));
    memcpy(fNetIf->mExpansionData2->fRegistrationInfo, &registInfo, sizeof(registInfo));
    if (fNetIf->getInterfaceRole() == 1)
        fNetIf->deferBSDAttach(true);
    if (!fNetIf->start(this))
        return failStart();
    netIfStarted = true;
    setLinkStatus(kIONetworkLinkValid);
    if (TAILQ_EMPTY(&fHalService->get80211Controller()->ic_ess))
        fHalService->get80211Controller()->ic_flags |= IEEE80211_F_AUTO_JOIN;
#ifdef AIRPORT_WCL
#if __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
    // InternetSharingPreference resolves the AP role before asking for host mode.
    // Without a published role 7, CoreWLAN returns the station interface instead.
    if (fHalService->supportsSoftAP()) {
        apple80211_virt_if_create_data request = {};
        request.version = APPLE80211_VERSION;
        request.role = APPLE80211_VIF_SOFT_AP;
        const IOReturn result = createSapInterface(&request);
        if (result != kIOReturnSuccess)
            IOLog("itlwm: SoftAP registration failed: 0x%x\n", result);
    }
#endif
    bsdInterface->registerService();
#endif
    registerService();
    return true;
}

int AirportItlwm::awdlActionFrameHandler(struct ieee80211com *ic, mbuf_t m, struct ieee80211_rxinfo *rxi)
{
#ifdef ITL_AWDL_TARGET
    AirportItlwm *that = OSDynamicCast(AirportItlwm, ic->ic_ac.ac_if.controller);
    if (!that || !that->fAWDLIf)
        return 0;
    return that->fAWDLIf->inputActionFrame(mtod(m, const uint8_t *), mbuf_len(m), rxi);
#else
    return 0;
#endif
}

#ifdef ITL_AWDL_TARGET
int AirportItlwm::awdlBaTxReady(struct ieee80211com *ic, const uint8_t *peer, uint8_t channel)
{
    auto *that = OSDynamicCast(AirportItlwm, ic->ic_ac.ac_if.controller);
    return that && that->fAWDLIf && that->fAWDLIf->baTxReady(peer, channel);
}

void AirportItlwm::awdlUnicastMIAck(struct ieee80211com *ic, const uint8_t *peer)
{
    auto *that = OSDynamicCast(AirportItlwm, ic->ic_ac.ac_if.controller);
    if (that && that->fAWDLIf)
        that->fAWDLIf->confirmUnicastMI(peer);
}
#endif

// AWDL data frame for awdl0 (stage 4): 802.11 data header, LLC/SNAP with
// Apple OUI 00:17:f2 protocol 0x0800, then the 8-byte AWDL data header
// (0x0403, sequence, pad, ethertype). Rebuilt as an Ethernet frame and given
// to awdl0's Skywalk receive queue.
int AirportItlwm::awdlDataFrameHandler(struct ieee80211com *ic, mbuf_t m, struct ieee80211_rxinfo *rxi)
{
#ifdef ITL_AWDL_TARGET
    AirportItlwm *that = OSDynamicCast(AirportItlwm, ic->ic_ac.ac_if.controller);
    if (!that || !that->fAWDLIf)
        return 0;
    return that->fAWDLIf->receiveData(m, ic, rxi);
#else
    return 0;
#endif
}

#if defined(ITL_AWDL_TARGET) && !defined(AIRPORT_WCL)
IO80211VirtualInterface *AirportItlwm::
createVirtualInterface(ether_addr *address, UInt role)
{
    if (role == APPLE80211_VIF_AWDL) {
        if (!fAWDLEnabled || !address)
            return nullptr;
        AirportItlwmAWDLInterface *awdl = AirportItlwmAWDLInterface::withController(this, address);
        if (!awdl)
            return nullptr;
        fAWDLIf = awdl;
        return awdl;
    }
#if __IO80211_TARGET >= __MAC_26_0
    if (role == APPLE80211_VIF_SOFT_AP && address) {
        apple80211_virt_if_create_data data = {};
        memcpy(data.mac, address->octet, sizeof(data.mac));
        data.role = role;
        if (createSapInterface(&data) != kIOReturnSuccess)
            return nullptr;
        return fSapIf;
    }
#endif
    return IO80211Controller::createVirtualInterface(address, role);
}
#endif

bool
AirportItlwm::attachVirtualInterface(IO80211VirtualInterface **interface,
                                     ether_addr *address, UInt role, bool attach)
{
    const bool attached = super::attachVirtualInterface(interface, address, role, attach);
    XYLog("%s role=%u attached=%d interface=%p\n", __FUNCTION__, role, attached,
        interface ? *interface : nullptr);
    return attached;
}

bool
AirportItlwm::detachVirtualInterface(IO80211VirtualInterface *interface, bool forced)
{
#if __IO80211_TARGET >= __MAC_26_0
    if (interface && interface == reinterpret_cast<IO80211VirtualInterface *>(fSapIf))
        stopSoftAP();
#endif
    const bool detached = super::detachVirtualInterface(interface, forced);
    XYLog("%s forced=%d detached=%d interface=%p\n", __FUNCTION__, forced,
        detached, interface);
    return detached;
}

#if __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
static void
takeOutSapRegistrationInfo(IOSkywalkNetworkInterface *netIf,
                           IOSkywalkEthernetInterface *ethIf,
                           void *ownNet, void *ownEth)
{
    if (netIf && netIf->mExpansionData && ownNet &&
        netIf->mExpansionData->fRegistrationInfo == ownNet)
        netIf->mExpansionData->fRegistrationInfo = nullptr;
    if (ethIf && ethIf->mExpansionData2 && ownEth &&
        ethIf->mExpansionData2->fRegistrationInfo == ownEth)
        ethIf->mExpansionData2->fRegistrationInfo = nullptr;
}

static void
freeSapRegistrationInfo(void *&ownNet, void *&ownEth)
{
    if (ownNet)
        IOFree(ownNet, sizeof(IOSkywalkNetworkInterface::RegistrationInfo));
    if (ownEth)
        IOFree(ownEth, sizeof(IOSkywalkEthernetInterface::RegistrationInfo));
    ownNet = ownEth = nullptr;
}
#endif

IOReturn
AirportItlwm::createSapInterface(apple80211_virt_if_create_data *data)
{
#if __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
    if (!data || data->role != APPLE80211_VIF_SOFT_AP)
        return kIOReturnBadArgument;
    if (!fHalService || !fHalService->supportsSoftAP())
        return kIOReturnUnsupported;
    if (fSapIf) {
        ether_addr address;
        fSapIf->copyAddress(address);
        memcpy(data->mac, address.octet, sizeof(data->mac));
        const char *bsdName = fSapIf->getBSDName();
        strlcpy((char *)data->bsd_name, (bsdName && bsdName[0]) ? bsdName : "ap1",
            sizeof(data->bsd_name));
        return kIOReturnSuccess;
    }

    ether_addr address;
    memcpy(address.octet, data->mac, sizeof(address.octet));
    const auto *mainIc = fHalService->get80211Controller();
    ether_addr awdlAddress = {};
    if (fAWDLIf)
        fAWDLIf->copyAddress(awdlAddress);
    bool duplicate = mainIc && IEEE80211_ADDR_EQ(address.octet, mainIc->ic_myaddr);
    duplicate |= fAWDLIf && IEEE80211_ADDR_EQ(address.octet, awdlAddress.octet);
    if (!address.octet[0] || (address.octet[0] & 1) || duplicate) {
        address = {};
        if (mainIc)
            memcpy(address.octet, mainIc->ic_myaddr, sizeof(address.octet));
        address.octet[0] |= 0x02;
        for (uint16_t attempt = 1; attempt <= 254; attempt++) {
            address.octet[5]++;
            duplicate = mainIc && IEEE80211_ADDR_EQ(address.octet, mainIc->ic_myaddr);
            duplicate |= fAWDLIf && IEEE80211_ADDR_EQ(address.octet, awdlAddress.octet);
            if (!duplicate)
                break;
        }
        memcpy(data->mac, address.octet, sizeof(data->mac));
    }

    auto *sap = AirportItlwmSapInterface::withController(this, &address);
    if (!sap) {
        setProperty("SoftAPCreateStatus", "alloc failed");
        return kIOReturnNoMemory;
    }
    if (!sap->attach(this)) {
        sap->release();
        setProperty("SoftAPCreateStatus", "attach failed");
        return kIOReturnError;
    }

    // Mirror createAWDLInterface() and AppleBCMWLANCore::setVIRTUAL_IF_CREATE:
    // populate Skywalk registration records before start(), then register the
    // Ethernet data plane as ap1 (unit 1, MTU 1500).
    IOSkywalkEthernetInterface::RegistrationInfo info;
    memset(&info, 0, sizeof(info));
    if (!sap->initRegistrationInfo(&info, 1, sizeof(info))) {
        sap->detach(this);
        sap->release();
        setProperty("SoftAPCreateStatus", "initRegistrationInfo failed");
        return kIOReturnError;
    }
    auto *netInfo = (IOSkywalkNetworkInterface::RegistrationInfo *)IOMalloc(
        sizeof(IOSkywalkNetworkInterface::RegistrationInfo));
    auto *ethInfo = (IOSkywalkEthernetInterface::RegistrationInfo *)IOMalloc(
        sizeof(IOSkywalkEthernetInterface::RegistrationInfo));
    if (!netInfo || !ethInfo) {
        if (netInfo)
            IOFree(netInfo, sizeof(*netInfo));
        if (ethInfo)
            IOFree(ethInfo, sizeof(*ethInfo));
        sap->detach(this);
        sap->release();
        setProperty("SoftAPCreateStatus", "regInfo nomem");
        return kIOReturnNoMemory;
    }
    memcpy(netInfo, &info, sizeof(info));
    memcpy(ethInfo, &info, sizeof(info));
    sap->mExpansionData->fRegistrationInfo = netInfo;
    sap->mExpansionData2->fRegistrationInfo = ethInfo;
    fSapNetInfo = netInfo;
    fSapEthInfo = ethInfo;

    if (!sap->start(this)) {
        takeOutSapRegistrationInfo(sap, sap, fSapNetInfo, fSapEthInfo);
        sap->detach(this);
        sap->release();
        freeSapRegistrationInfo(fSapNetInfo, fSapEthInfo);
        setProperty("SoftAPCreateStatus", "start failed");
        return kIOReturnError;
    }
    fSapIf = sap;

    if (!sap->beginDataPlane()) {
        setProperty("SoftAPCreateStatus", "plane failed");
        destroySapInterface();
        return kIOReturnError;
    }

    const char *bsdName = sap->getBSDName();
    strlcpy((char *)data->bsd_name, (bsdName && bsdName[0]) ? bsdName : "ap1",
        sizeof(data->bsd_name));
    setProperty("SoftAPAddress", data->mac, sizeof(data->mac));
    setProperty("SoftAPBSDName", (const char *)data->bsd_name);
    setProperty("SoftAPCreateStatus", "created");
    IOLog("itlwm: SoftAP created %s\n", (const char *)data->bsd_name);
    return kIOReturnSuccess;
#else
    return kIOReturnNotReady;
#endif
}

void
AirportItlwm::destroySapInterface()
{
#if __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
    if (fSapIf) {
        stopSoftAP();
        fSapIf->endDataPlane();
        takeOutSapRegistrationInfo(fSapIf, fSapIf, fSapNetInfo, fSapEthInfo);
        fSapIf->stop(this);
        fSapIf->detach(this);
        fSapIf->release();
        fSapIf = nullptr;
    }
    freeSapRegistrationInfo(fSapNetInfo, fSapEthInfo);
#endif
}

IOReturn
AirportItlwm::startSoftAP(AirportItlwmSapInterface *interface,
                          apple80211_network_data *data, ItlSapSecurityMode security)
{
#if __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
    if (!fHalService || !interface || !data)
        return kIOReturnBadArgument;
    ItlSapConfig config = {};
    config.receiveTarget = interface;
    config.receiveFrame = [](OSObject *target, mbuf_t packet) -> bool {
        auto *sap = OSDynamicCast(AirportItlwmSapInterface, target);
        return sap && sap->receiveEthernet(packet);
    };
    config.linkChanged = [](OSObject *target, bool up) {
        auto *sap = OSDynamicCast(AirportItlwmSapInterface, target);
        if (sap)
            sap->notifyLink(up);
    };
    config.stationChanged = [](OSObject *target, const uint8_t *address, bool added) {
        auto *sap = OSDynamicCast(AirportItlwmSapInterface, target);
        if (sap) {
            sap->setProperty("SoftAPStationEvent",
                const_cast<uint8_t *>(address), 6);
            sap->setProperty("SoftAPStationAdded", added);
            sap->postMessage(added ? APPLE80211_M_STA_ARRIVE :
                APPLE80211_M_STA_LEAVE, const_cast<uint8_t *>(address), 6, false);
        }
    };
    ether_addr sapAddress;
    interface->copyAddress(sapAddress);
    memcpy(config.address, sapAddress.octet, sizeof(config.address));
    config.channel = data->nd_channel.channel;
    config.flags = data->nd_channel.flags;
    config.bandwidth = ItlSapBandwidth(config.flags);
    config.ssidLength = MIN(data->nd_ssid_len, (uint32_t)sizeof(config.ssid));
    memcpy(config.ssid, data->nd_ssid, config.ssidLength);
    config.hidden = interface->hidden();
    config.beaconInterval = (uint16_t)interface->beaconInterval();
    config.maxStations = (uint16_t)interface->maxPeers();
    config.key.cipher = data->nd_key.key_cipher_type;
    config.key.flags = data->nd_key.key_flags;
    config.key.index = data->nd_key.key_index;
    config.credentialLength = data->nd_key.key_len;
    static_assert(sizeof(config.credential) == sizeof(data->nd_key.key), "AP credential storage");
    memcpy(config.credential, data->nd_key.key, config.credentialLength);
    config.security = security;
    config.wpa2 = config.security != ItlSapSecurityMode::Open;
    config.wpa3 = config.security == ItlSapSecurityMode::Wpa3Sae ||
        config.security == ItlSapSecurityMode::Wpa3Transition;
    config.rsnIeLength = ItlSapBuildRsnIe(config.security, config.rsnIe,
        sizeof(config.rsnIe));
    config.ieLength = MIN(interface->ieLength(), (uint32_t)sizeof(config.ie));
    if (config.ieLength)
        memcpy(config.ie, interface->ieBytes(), config.ieLength);
    if (data->nd_ie_len) {
        const uint32_t space = sizeof(config.ie) - config.ieLength;
        const uint32_t length = MIN(data->nd_ie_len, space);
        memcpy(config.ie + config.ieLength, data->nd_ie_data, length);
        config.ieLength += length;
    }
    const IOReturn result = fHalService->startSoftAP(config);
    explicit_bzero(config.credential, sizeof(config.credential));
    if (result == kIOReturnSuccess) {
        interface->setProperty("SoftAPMac", config.address, sizeof(config.address));
    }
    return result;
#else
    return kIOReturnUnsupported;
#endif
}

IOReturn
AirportItlwm::stopSoftAP()
{
    return fHalService ? fHalService->stopSoftAP() : kIOReturnNotReady;
}

IOReturn
AirportItlwm::configureSoftAP(ItlSapAction action, const void *data)
{
    return fHalService ? fHalService->configureSoftAP(action, data) :
        kIOReturnNotReady;
}

IOReturn
AirportItlwm::configureSoftAPMulticast(const ether_addr *addresses,
                                       uint32_t count, bool allMulti)
{
    return fHalService ?
        fHalService->configureSoftAPMulticast(addresses, count, allMulti) :
        kIOReturnNotReady;
}

IOReturn
AirportItlwm::installSoftAPKey(const ItlSapKey &key, bool remove)
{
    return fHalService ? fHalService->installSoftAPKey(key, remove) :
        kIOReturnNotReady;
}

IOReturn
AirportItlwm::addSoftAPStation(const uint8_t *address, uint16_t aid)
{
    return fHalService ? fHalService->addSoftAPStation(address, aid) :
        kIOReturnNotReady;
}

IOReturn
AirportItlwm::removeSoftAPStation(const uint8_t *address, uint16_t reason)
{
    return fHalService ? fHalService->removeSoftAPStation(address, reason) :
        kIOReturnNotReady;
}

IOReturn
AirportItlwm::transmitSoftAP(mbuf_t packet)
{
    if (!fHalService) {
        if (packet)
            mbuf_freem(packet);
        return kIOReturnNotReady;
    }
    return fHalService->transmitSoftAP(packet);
}

IOReturn
AirportItlwm::kickSoftAPStation(const uint8_t *address, uint16_t reason)
{
    return fHalService ? fHalService->kickSoftAPStation(address, reason) :
        kIOReturnNotReady;
}

struct ieee80211com *
AirportItlwm::getSoftAPController() const
{
    return fHalService ? fHalService->getSoftAPController() : nullptr;
}

// #130: tell the router we are leaving before macOS reboots or powers off.
void AirportItlwm::systemWillShutdown(IOOptionBits specifier)
{
    if (fHalService && (specifier == kIOMessageSystemWillRestart || specifier == kIOMessageSystemWillPowerOff))
        fHalService->leaveNetwork();
    super::systemWillShutdown(specifier);
}

void AirportItlwm::stop(IOService *provider)
{
    XYLog("%s\n", __PRETTY_FUNCTION__);
    if (!fHalService) {
        super::stop(provider);
        OSSafeReleaseNULL(fNetIf);
        releaseAll();
        return;
    }
    struct _ifnet *ifp = &fHalService->get80211Controller()->ic_ac.ac_if;
#if __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
    destroySapInterface();
#endif
#ifdef ITL_AWDL_TARGET
    destroyAWDLInterface();
#endif
    if (fNetIf) {
        auto *skywalkIf = static_cast<AirportItlwmSkywalkInterface *>(fNetIf);
        skywalkIf->stopRanging();
#ifdef AIRPORT_WCL
        skywalkIf->stopWCL();
#endif
    }
    disableAdapter(bsdInterface);
    setLinkStatus(kIONetworkLinkValid);
    if (fHalAttached) {
        fHalAttached = false;
        if (pciNub)
            fHalService->detach(pciNub);
        dropWrapperHAL(provider);
    }
    ether_ifdetach(ifp);
    if (bsdInterface) {
        detachInterface(bsdInterface, true);
        bsdInterface = nullptr;
    }
    if (fNetIf)
        detachInterface(fNetIf, true);
    OSSafeReleaseNULL(fNetIf);
    super::stop(provider);
    releaseAll();
}

void AirportItlwm::free()
{
    XYLog("%s\n", __PRETTY_FUNCTION__);
    if (fHalService != NULL) {
        fHalService->release();
        fHalService = NULL;
    }
    if (syncFrameTemplate != NULL && syncFrameTemplateLength > 0) {
        IOFree(syncFrameTemplate, syncFrameTemplateLength);
        syncFrameTemplateLength = 0;
        syncFrameTemplate = NULL;
    }
    if (roamProfile != NULL) {
        IOFree(roamProfile, sizeof(struct apple80211_roam_profile_band_data));
        roamProfile = NULL;
    }
    if (btcProfile != NULL) {
        IOFree(btcProfile, sizeof(struct apple80211_btc_profiles_data));
        btcProfile = NULL;
    }
    super::free();
}

bool AirportItlwm::createWorkQueue()
{
    XYLog("%s %d\n", __FUNCTION__, _fWorkloop != 0);
    return _fWorkloop != 0;
}

#ifdef AIRPORT_WCL
IOWorkLoop *AirportItlwm::getWorkLoop() const
{
    return _fWorkloop;
}
#endif

IO80211WorkQueue *AirportItlwm::getWorkQueue()
#ifdef AIRPORT_WCL
const
#endif
{
    return _fWorkloop;
}

#ifdef AIRPORT_WCL
CommonFaultReporter *AirportItlwm::getFaultReporterFromDriver()
#else
void *AirportItlwm::getFaultReporterFromDriver()
#endif
{
    return driverFaultReporter;
}

IOReturn AirportItlwm::enable(IO80211SkywalkInterface *netif)
{
    XYLog("%s\n", __PRETTY_FUNCTION__);
    IOReturn ret = super::enable(netif);
    if (ret != kIOReturnSuccess)
        return ret;
    _fCommandGate->enable();
    if (power_state) {
        return enableAdapterWhenPowered();
    }
    return kIOReturnSuccess;
}

IOReturn AirportItlwm::disable(IO80211SkywalkInterface *netif)
{
    XYLog("%s\n", __PRETTY_FUNCTION__);
    IOReturn ret = super::disable(netif);
    disableAdapter(bsdInterface);
    setLinkStatus(kIONetworkLinkValid);
    return ret;
}

bool AirportItlwm::configureInterface(IONetworkInterface *netif)
{
    IONetworkData *nd;
    struct _ifnet *ifp = &fHalService->get80211Controller()->ic_ac.ac_if;

    if (super::configureInterface(netif) == false) {
        XYLogE("super failed\n");
        return false;
    }
#ifdef AIRPORT_WCL
    // llw0 uses the P2P peer path; awdl0 keeps its TID 0 AWDL data queue.
    if (AirportItlwmLowLatencyEthernetInterface *llw =
            OSDynamicCast(AirportItlwmLowLatencyEthernetInterface, netif))
        return llw->registerOutputHandler(llw,
            (IOOutputAction)&AirportItlwmLowLatencyEthernetInterface::outputLowLatency);
#endif

    nd = netif->getParameter(kIONetworkStatsKey);
    if (!nd || !(fpNetStats = (IONetworkStats *)nd->getBuffer())) {
        XYLog("network statistics buffer unavailable?\n");
        return false;
    }
    ifp->netStat = fpNetStats;
    ether_ifattach(ifp, OSDynamicCast(IOEthernetInterface, netif));
    fpNetStats->collisions = 0;
#ifdef __PRIVATE_SPI__
#ifdef AIRPORT_WCL
    if (netif->configureOutputPullModel(fHalService->getDriverInfo()->getTxQueueSize(),
        kIONetworkWorkLoopSynchronous, 0,
        IOEthernetInterface::kOutputPacketSchedulingModelNormal, 0) != kIOReturnSuccess)
        return false;
#else
    if (netif->configureOutputPullModel(fHalService->getDriverInfo()->getTxQueueSize(), 0, 0, IOEthernetInterface::kOutputPacketSchedulingModelNormal, 0) != kIOReturnSuccess)
        return false;
#endif
#endif

    return true;
}

IONetworkInterface *AirportItlwm::createInterface()
{
#ifdef AIRPORT_WCL
    if (fCreatingLLW) {
        auto *llw = new AirportItlwmLowLatencyEthernetInterface;
        if (llw)
            llw->setLowLatencyAddress(fLLWMac);
        if (llw && !llw->initWithSkywalkInterfaceAndProvider(this, fLLWIf)) {
            llw->release();
            llw = nullptr;
        }
        return llw;
    }
#endif
    AirportItlwmEthernetInterface *netif = new AirportItlwmEthernetInterface;
    if (!netif)
        return NULL;
    if (!netif->initWithSkywalkInterfaceAndProvider(this, fNetIf)) {
        netif->release();
        return NULL;
    }
    return netif;
}

bool AirportItlwm::createMediumTables(const IONetworkMedium **primary)
{
    IONetworkMedium    *medium;

    OSDictionary *mediumDict = OSDictionary::withCapacity(2);
    if (mediumDict == NULL) {
        XYLogE("Cannot allocate OSDictionary\n");
        return false;
    }

    medium = IONetworkMedium::medium(kIOMediumIEEE80211, 54000000);
    IONetworkMedium::addMedium(mediumDict, medium);
    medium->release();
    if (primary) {
        *primary = medium;
    }
    medium = IONetworkMedium::medium(kIOMediumIEEE80211None, 0);
    IONetworkMedium::addMedium(mediumDict, medium);
    medium->release();

    bool result = publishMediumDictionary(mediumDict);
    if (!result) {
        XYLogE("Cannot publish medium dictionary!\n");
    }

    mediumDict->release();
    return result;
}

IOReturn AirportItlwm::selectMedium(const IONetworkMedium *medium) {
    setSelectedMedium(medium);
    return kIOReturnSuccess;
}

bool AirportItlwm::
setLinkStatus(UInt32 status, const IONetworkMedium * activeMedium, UInt64 speed, OSData * data)
{
    struct _ifnet *ifq = &fHalService->get80211Controller()->ic_ac.ac_if;
    if (status == currentStatus) {
        return true;
    }
    bool ret = super::setLinkStatus(status, activeMedium, speed, data);
    currentStatus = status;
    if (fNetIf) {
        if (status & kIONetworkLinkActive) {
#ifdef __PRIVATE_SPI__
            bsdInterface->startOutputThread();
#endif
            if (getCommandGate()->runAction(setLinkStateGated, (void *)kIO80211NetworkLinkUp, (void *)0) != kIOReturnSuccess)
                XYLogE("%s: setLinkStateGated(Up) failed\n", __FUNCTION__);
//            fNetIf->setLinkQualityMetric(100);
        } else if (!(status & kIONetworkLinkNoNetworkChange)) {
#ifdef __PRIVATE_SPI__
            bsdInterface->stopOutputThread();
            bsdInterface->flushOutputQueue();
#endif
            ifq_flush(&ifq->if_snd);
            mq_purge(&fHalService->get80211Controller()->ic_mgtq);
            if (getCommandGate()->runAction(setLinkStateGated, (void *)kIO80211NetworkLinkDown, reinterpret_cast<void *>(uintptr_t(fHalService->get80211Controller()->ic_deauth_reason))) != kIOReturnSuccess)
                XYLogE("%s: setLinkStateGated(Down) failed\n", __FUNCTION__);
        }
    }
    return ret;
}

IOReturn AirportItlwm::
setLinkStateGated(OSObject *target, void *arg0, void *arg1, void *arg2, void *arg3)
{
    AirportItlwm *that = OSDynamicCast(AirportItlwm, target);
#ifdef AIRPORT_WCL
    const auto state = (IO80211LinkState)(uint64_t)arg0;
    const bool up = state == kIO80211NetworkLinkUp;
    that->bsdInterface->setLinkState(state);
    static_cast<AirportItlwmSkywalkInterface *>(that->fNetIf)->handleWCLLink(up);
    auto *llw = that->fLLWBsdIf;
    if (that->fLLWIf && llw && llw->bsdRegistrationComplete() &&
        llw->bsdRegistrationResult() == kIOReturnSuccess && llw->getIfnet()) {
        const bool llwUp = up && (ifnet_flags(llw->getIfnet()) & IFF_UP);
        llw->setLinkState(llwUp ? kIO80211NetworkLinkUp : kIO80211NetworkLinkDown);
        that->fLLWIf->setRunningState(llwUp);
        that->fLLWIf->reportLinkStatus(llwUp ? 3 : 1, llwUp ? 0x80 : 0);
    }
    return kIOReturnSuccess;
#else
    IOReturn ret = that->fNetIf->setLinkState((IO80211LinkState)(uint64_t)arg0, (unsigned int)(uint64_t)arg1);
    that->fNetIf->setRunningState((IO80211LinkState)(uint64_t)arg0 == kIO80211NetworkLinkUp);
    that->fNetIf->postMessage(APPLE80211_M_LINK_CHANGED, NULL, 0, false);
    that->fNetIf->postMessage(APPLE80211_M_BSSID_CHANGED, NULL, 0, false);
    that->fNetIf->postMessage(APPLE80211_M_SSID_CHANGED, NULL, 0, false);
    if ((IO80211LinkState)(uint64_t)arg0 == kIO80211NetworkLinkUp) {
        that->fNetIf->reportLinkStatus(3, 0x80);
    } else {
        that->fNetIf->reportLinkStatus(1, 0);
    }
    that->bsdInterface->setLinkState((IO80211LinkState)(uint64_t)arg0);
    return ret;
#endif
}

#ifdef __PRIVATE_SPI__
IOReturn AirportItlwm::outputStart(IONetworkInterface *interface, IOOptionBits options)
{
    auto *ic = fHalService->get80211Controller();
    struct _ifnet *ifp = &ic->ic_ac.ac_if;
    // Leave ordinary packets with BSD. In-flight TX and the separate
    // management/EAPOL paths must be able to drain and complete.
    if ((ieee80211_awdl_priority(ic) || ic->ic_awdl_sta_link_suspended) &&
        ic->ic_state == IEEE80211_S_RUN && ic->ic_bss &&
        (!(ic->ic_flags & IEEE80211_F_RSNON) || ic->ic_bss->ni_port_valid))
        return kIOReturnNoResources;
    mbuf_t m = NULL;
#ifdef AIRPORT_WCL
    if (!ifp->if_snd.queue)
        return kIOReturnNoResources;
    if (!ifq_empty(&ifp->if_snd))
        (*ifp->if_start)(ifp);
    const uint32_t capacity = ifp->if_snd.queue->getCapacity();
    uint32_t queued = ifq_len(&ifp->if_snd);
    if (ifq_is_oactive(&ifp->if_snd) || queued >= capacity) {
        if (queued >= capacity && !ifq_is_oactive(&ifp->if_snd))
            ifq_set_oactive(&ifp->if_snd);
        (*ifp->if_start)(ifp);
        queued = ifq_len(&ifp->if_snd);
        if (ifq_is_oactive(&ifp->if_snd) || queued >= capacity) {
            if (!ifq_is_oactive(&ifp->if_snd) && queued < capacity)
                return kIOReturnSuccess;
            return kIOReturnNoResources;
        }
    }
    const uint32_t count = MIN(32U, capacity - queued);
    if (interface->dequeueOutputPackets(count, &m) != kIOReturnSuccess || !m)
        return kIOReturnSuccess;
    IOReturn ret = kIOReturnSuccess;
    while (m) {
        mbuf_t next = mbuf_nextpkt(m);
        mbuf_setnextpkt(m, NULL);
        if (enqueuePacket(m) != kIOReturnOutputSuccess) {
            XYLogE("%s: enqueuePacket dropped\n", __FUNCTION__);
            ret = kIOReturnNoResources;
        }
        m = next;
    }
    (*ifp->if_start)(ifp);
    if (ifq_is_oactive(&ifp->if_snd))
        return kIOReturnNoResources;
    if (ret != kIOReturnSuccess && !ifq_is_oactive(&ifp->if_snd) && ifq_len(&ifp->if_snd) < capacity)
        return kIOReturnSuccess;
    return ret;
#else
    if (ifq_is_oactive(&ifp->if_snd))
        return kIOReturnNoResources;
    while (kIOReturnSuccess == interface->dequeueOutputPackets(1, &m)) {
        if (outputPacket(m, NULL)!= kIOReturnOutputSuccess ||
            ifq_is_oactive(&ifp->if_snd))
            return kIOReturnNoResources;
    }
    return kIOReturnSuccess;
#endif
}

IOReturn AirportItlwm::networkInterfaceNotification(
                    IONetworkInterface * interface,
                    uint32_t              type,
                    void *                  argument )
{
    XYLog("%s\n", __FUNCTION__);
    return kIOReturnSuccess;
}
#endif

#ifdef AIRPORT_WCL
int AirportItlwm::
bpfOutputPacket(OSObject *object, UInt dltType, mbuf_t m)
{
    if (dltType == DLT_EN10MB)
        return outputPacket(m, object);
    return super::bpfOutputPacket(object, dltType, m);
}

UInt32 AirportItlwm::outputPacket(mbuf_t m, void *param)
{
    UInt32 status = enqueuePacket(m);
    if (status == kIOReturnOutputSuccess) {
        auto ifp = &fHalService->get80211Controller()->ic_ac.ac_if;
        (*ifp->if_start)(ifp);
    }
    return status;
}

extern IOReturn airportRecordOutputPacket(IO80211SkywalkInterface *, int, int, int)
    __asm__("__ZN23IO80211SkywalkInterface18recordOutputPacketE17apple80211_wme_acii");

UInt32 AirportItlwm::enqueuePacket(mbuf_t m)
{
    auto ic = fHalService->get80211Controller();
    auto ifp = &ic->ic_ac.ac_if;
    if (ic->ic_state == IEEE80211_S_RUN && ifp->if_snd.queue &&
        m && mbuf_type(m) != MBUF_TYPE_FREE && (mbuf_flags(m) & MBUF_PKTHDR)) {
        const size_t length = mbuf_pkthdr_len(m);
        uint8_t destination = 1;
        const bool unicast = length >= sizeof(ether_header_t) &&
            mbuf_copydata(m, 0, sizeof(destination), &destination) == 0 && !(destination & 1);
        const unsigned trafficClass = mbuf_get_traffic_class(m);
        if (ifp->if_snd.queue->lockEnqueue(m)) {
            // BSD output bypasses Skywalk's normal interface-monitor accounting.
            if (unicast && length <= INT_MAX)
                airportRecordOutputPacket(fNetIf,
                    trafficClass <= 3 ? trafficClass : 0, 1, int(length));
            return kIOReturnOutputSuccess;
        }
    }
    if (ifp->netStat)
        ++ifp->netStat->outputErrors;
    if (m && mbuf_type(m) != MBUF_TYPE_FREE)
        freePacket(m);
    return kIOReturnOutputDropped;
}
#else
UInt32 AirportItlwm::outputPacket(mbuf_t m, void *param)
{
//    XYLog("%s\n", __FUNCTION__);
    IOReturn ret = kIOReturnOutputSuccess;
    struct _ifnet *ifp = &fHalService->get80211Controller()->ic_ac.ac_if;
    
    auto dropPacket = [&](bool shouldFree) -> UInt32 {
        if (ifp->netStat)
            ifp->netStat->outputErrors++;
        if (shouldFree && m && mbuf_type(m) != MBUF_TYPE_FREE)
            freePacket(m);
        return kIOReturnOutputDropped;
    };

    if (fHalService->get80211Controller()->ic_state != IEEE80211_S_RUN || ifp->if_snd.queue == NULL)
        return dropPacket(true);
    if (m == NULL) {
        XYLog("%s m==NULL!!\n", __FUNCTION__);
        return dropPacket(false);
    }
    if (!(mbuf_flags(m) & MBUF_PKTHDR)) {
        XYLog("%s pkthdr is NULL!!\n", __FUNCTION__);
        return dropPacket(true);
    }
    if (mbuf_type(m) == MBUF_TYPE_FREE) {
        XYLog("%s mbuf is FREE!!\n", __FUNCTION__);
        return dropPacket(false);
    }
    size_t len = mbuf_len(m);
    ether_header_t *eh = (ether_header_t *)mbuf_data(m);
    if (len >= sizeof(ether_header_t) && eh->ether_type == htons(ETHERTYPE_PAE)) { // EAPOL packet
        const char* dump = hexdump((uint8_t*)mbuf_data(m), len);
        XYLog("output EAPOL packet, len: %zu, data: %s\n", len, dump ? dump : "Failed to allocate memory");
        if (dump)
            IOFree((void*)dump, 3 * len + 1);
    }
    if (!ifp->if_snd.queue->lockEnqueue(m))
        ret = dropPacket(true);
    (*ifp->if_start)(ifp);
    return ret;
}
#endif

const OSString * AirportItlwm::newVendorString() const
{
    return OSString::withCString("Apple");
}

const OSString * AirportItlwm::newModelString() const
{
    return OSString::withCString(fHalService->getDriverInfo()->getFirmwareName());
}

IOReturn AirportItlwm::getHardwareAddress(IOEthernetAddress *addrP)
{
    if (IEEE80211_ADDR_EQ(etheranyaddr, fHalService->get80211Controller()->ic_myaddr))
        return kIOReturnError;
    else {
        IEEE80211_ADDR_COPY(addrP, fHalService->get80211Controller()->ic_myaddr);
        return kIOReturnSuccess;
    }
}

#ifdef AIRPORT_WCL
IOReturn AirportItlwm::setMloHardwareAddresses(const void *addresses)
{
    if (!addresses)
        return kIOReturnBadArgument;

    uint8_t localAddresses[4][IEEE80211_ADDR_LEN];
    memcpy(localAddresses, addresses, sizeof(localAddresses));

    IOReturn result = setHardwareAddress(localAddresses[0], IEEE80211_ADDR_LEN);
    if (result != kIOReturnSuccess)
        return result;

    auto ic = fHalService->get80211Controller();
    memcpy(ic->ic_wcl_local_mlo_addrs, localAddresses, sizeof(localAddresses));
    ic->ic_wcl_local_mlo_addrs_valid = true;
    return kIOReturnSuccess;
}
#endif

IOReturn AirportItlwm::setHardwareAddress(const void *addrP, UInt32 addrBytes)
{
    if (!fNetIf || !addrP)
        return kIOReturnError;
#ifdef AIRPORT_WCL
    const UInt8 *address = static_cast<const UInt8 *>(addrP);
    auto ic = fHalService->get80211Controller();
    bool initializing = (ic->ic_if.if_flags & IFF_UP) && !(ic->ic_if.if_flags & IFF_RUNNING);
    auto update = AirportWCL::planMacUpdate(ic->ic_myaddr, address, addrBytes, initializing);
    if (pciNub && addrBytes == 6) {
        char requested[18], current[18];
        snprintf(requested, sizeof(requested), "%02x:%02x:%02x:%02x:%02x:%02x",
                 address[0], address[1], address[2], address[3], address[4], address[5]);
        snprintf(current, sizeof(current), "%02x:%02x:%02x:%02x:%02x:%02x",
                 ic->ic_myaddr[0], ic->ic_myaddr[1], ic->ic_myaddr[2],
                 ic->ic_myaddr[3], ic->ic_myaddr[4], ic->ic_myaddr[5]);
    }
    if (update == AirportWCL::MacUpdate::Invalid)
        return kIOReturnBadArgument;
    if (update == AirportWCL::MacUpdate::Busy) {
        return kIOReturnBusy;
    }
    if (!bsdInterface || !bsdInterface->getIfnet())
        return kIOReturnNotReady;
    // WCL calls this directly, bypassing IOEthernetInterface's normal MAC ioctl.
    // Update the BSD address used by DHCP/ARP as well as the firmware address.
    errno_t error = ifnet_set_lladdr(bsdInterface->getIfnet(), address, addrBytes);
    if (error)
        return kIOReturnError;
    bsdInterface->setProperty(kIOMACAddress, const_cast<UInt8 *>(address), addrBytes);
    // WCL replays the current address after every driver-available notification.
    // Keep BSD synchronized, but do not restart firmware for a replay.
    if (update == AirportWCL::MacUpdate::Unchanged) {
        return kIOReturnSuccess;
    }
#endif
    if_setlladdr(&fHalService->get80211Controller()->ic_ac.ac_if, (const UInt8 *)addrP);
#ifdef AIRPORT_WCL
    // if_setlladdr only refreshes ac_enaddr; applyMacAddress() updates ic_myaddr
    // and any legacy scan config without restarting the firmware while disconnected.
    bool restartForMac = false;
    if (ic->ic_if.if_flags & IFF_RUNNING) {
        const IOReturn applied = fHalService->applyMacAddress();
        if (applied != kIOReturnSuccess) {
            /*
             * The BSD address is already updated. Do not set
             * ic_wcl_mac_reconfig here: on a HAL without a live update it
             * has no consumer before the next init, and WCL would defer
             * every join for 30 s. iwm implements the live path.
             */
            IEEE80211_ADDR_COPY(ic->ic_myaddr, address);
            if (applied != kIOReturnUnsupported)
                restartForMac = true;
        }
    }
#else
    const bool restartForMac = fHalService->get80211Controller()->ic_state > IEEE80211_S_INIT;
#endif
    if (restartForMac) {
        IOReturn disRet = fHalService->disable(bsdInterface);
        if (disRet != kIOReturnSuccess)
            XYLogE("%s: disable failed ret=0x%x\n", __FUNCTION__, disRet);
        IOReturn enRet = fHalService->enable(bsdInterface);
        if (enRet != kIOReturnSuccess) {
            XYLogE("%s: enable failed ret=0x%x\n", __FUNCTION__, enRet);
            return enRet;
        }
    }
    return kIOReturnSuccess;
}

UInt32 AirportItlwm::getFeatures() const
{
    return fHalService->getDriverInfo()->supportedFeatures();
}

IOReturn AirportItlwm::setPromiscuousMode(IOEnetPromiscuousMode mode)
{
    return kIOReturnSuccess;
}

IOReturn AirportItlwm::setMulticastMode(IOEnetMulticastMode mode)
{
    return kIOReturnSuccess;
}

IOReturn AirportItlwm::setMulticastList(IOEthernetAddress* addr, UInt32 len)
{
#ifdef AIRPORT_WCL
    OSObject *client = getCommandClient();
    if (OSDynamicCast(AirportItlwmLowLatencyEthernetInterface, client)) {
        // llw0 memberships must not replace the station's MAC filter.
        return kIOReturnSuccess;
    }
#endif
    return fHalService->getDriverController()->setMulticastList(addr, len);
}

IOReturn AirportItlwm::getPacketFilters(const OSSymbol *group, UInt32 *filters) const
{
    IOReturn    rtn = kIOReturnSuccess;
    if (group == gIOEthernetWakeOnLANFilterGroup && magicPacketSupported &&
        fHalService && fHalService->supportsWowlan())
        *filters = kIOEthernetWakeOnMagicPacket;
    else if (group == gIONetworkFilterGroup)
        *filters = kIOPacketFilterMulticast | kIOPacketFilterPromiscuous;
    else
        rtn = IOEthernetController::getPacketFilters(group, filters);
    return rtn;
}

SInt32 AirportItlwm::
enableFeature(IO80211FeatureCode code, void *data)
{
    if (code == kIO80211Feature80211n) {
        return 0;
    }
    return 102;
}

bool AirportItlwm::getLogPipes(CCPipe**logPipe, CCPipe**eventPipe, CCPipe**snapshotsPipe)
{
    bool ret = false;
    if (logPipe) {
        *logPipe = driverLogPipe;
        ret = true;
    }
    if (eventPipe) {
        *eventPipe = driverDataPathPipe;
        ret = true;
    }
    if (snapshotsPipe) {
        *snapshotsPipe = driverSnapshotsPipe;
        ret = true;
    }
    return ret;
}

#define APPLE80211_CAPA_AWDL_FEATURE_AUTO_UNLOCK    0x00000004
#define APPLE80211_CAPA_AWDL_FEATURE_WOW            0x00000080

IOReturn AirportItlwm::
getCARD_CAPABILITIES(OSObject *object,
                                     struct apple80211_capability_data *cd)
{
    auto ic = fHalService->get80211Controller();
    uint32_t caps = ic->ic_caps;
    memset(cd, 0, sizeof(struct apple80211_capability_data));

    if (caps & IEEE80211_C_WEP)
        cd->capabilities[0] |= 1 << APPLE80211_CAP_WEP;
    if (caps & IEEE80211_C_RSN)
        cd->capabilities[0] |= 1 << APPLE80211_CAP_TKIP | 1 << APPLE80211_CAP_AES_CCM;
    // Disable not implemented capabilities
    // if (caps & IEEE80211_C_PMGT)
    //     cd->capabilities[0] |= 1 << APPLE80211_CAP_PMGT;
    // if (caps & IEEE80211_C_IBSS)
    //     cd->capabilities[0] |= 1 << APPLE80211_CAP_IBSS;
    // AES not enabled, like on Apple cards

    if (caps & IEEE80211_C_SHSLOT)
        cd->capabilities[1] |= 1 << (APPLE80211_CAP_SHSLOT - 8);
    if (caps & IEEE80211_C_SHPREAMBLE)
        cd->capabilities[1] |= 1 << (APPLE80211_CAP_SHPREAMBLE - 8);
    if (caps & IEEE80211_C_RSN)
        cd->capabilities[1] |= 1 << (APPLE80211_CAP_WPA1 - 8) | 1 << (APPLE80211_CAP_WPA2 - 8) | 1 << (APPLE80211_CAP_TKIPMIC - 8);
    // Disable not implemented capabilities
    // if (caps & IEEE80211_C_TXPMGT)
    //     cd->capabilities[1] |= 1 << (APPLE80211_CAP_TXPMGT - 8);
    // if (caps & IEEE80211_C_MONITOR)
    //     cd->capabilities[1] |= 1 << (APPLE80211_CAP_MONITOR - 8);
    // WPA not enabled, like on Apple cards

    cd->version = APPLE80211_VERSION;
#ifdef AIRPORT_WCL
    // WPA2 can use TKIP for group traffic even when unicast uses CCMP.
    // net80211 handles TKIP/MIC in software; hiding it makes Apple80211
    // reject these networks before it submits an association request.
    cd->capabilities[0] = (caps & IEEE80211_C_RSN) ?
        (1 << APPLE80211_CAP_AES_CCM) | (1 << APPLE80211_CAP_TKIP) : 0;
    cd->capabilities[5] = 0x40; // Scan completion events.
    cd->capabilities[2] = (1 << (APPLE80211_CAP_WME - 16)) |
        (1 << (APPLE80211_CAP_SHORT_GI_40MHZ - 16)) |
        (1 << (APPLE80211_CAP_SHORT_GI_20MHZ - 16));
    if (magicPacketSupported && fHalService &&
        fHalService->supportsWowlan())
        cd->capabilities[2] |= 1 << (APPLE80211_CAP_WOW - 16);
    // Apple80211Scan/ScanAsync reject native scan requests without capability 22.
    cd->capabilities[2] |= 0x40;
    // Capability 73 (byte 9, 0x02): Apple80211Scan/ScanAsync use SCAN_REQ_MULTIPLE (type 86) for a
    // directed scan (the Personal Hotspot join) unless it is set, and Tahoe's IO80211Family
    // answers type 86 with an unconditional error, so airportd's scan failed with 102 nine times
    // and gave up. With it set they send the ordinary SCAN_REQ (type 10, len 5528) that every
    // other scan already uses. Sequoia 15.4.1 also times out on type 86.
    cd->capabilities[9] |= 0x02;
    // Apple80211Associate2 filters SAE using both MFP and SAE capabilities.
    if (caps & IEEE80211_C_MFP)
        cd->capabilities[6] |= 0x01;
    if ((caps & IEEE80211_C_MFP) && ic->ic_sae_defer_join)
        cd->capabilities[9] |= 0x08;
    // Tahoe WCLDeviceConfiguration::isHeSupported reads byte 17, bit 7.
    // WCL uses this capability together with the BSS HE IE for PHY reporting.
    if (caps & IEEE80211_C_HE)
        cd->capabilities[17] |= 0x80;
    // Tahoe WCLDeviceConfiguration::isEhtSupported reads byte 17, bit 4.
    if (ic->ic_eht_cap_valid)
        cd->capabilities[17] |= 0x10;
    // Tahoe WCLDeviceConfiguration::isOWESupport reads byte 12, bit 0.
    if ((caps & IEEE80211_C_RSN) && (caps & IEEE80211_C_MFP))
        cd->capabilities[12] |= 0x01;
    // Native WCL is6GSupported reads capability byte 11, bit 6.
    for (unsigned i = 1; i <= IEEE80211_CHAN_MAX; ++i)
        if (isset(ic->ic_chan_active, i) &&
            IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[i])) {
            cd->capabilities[11] |= 0x40;
            break;
        }
    // wifip2pd only asks for an AWDL (role 6) virtual interface when capabilities[4]
    // bit 0 is set; AppleBCMWLANCore sets the same bit when its firmware supports AWDL.
    if (fAWDLEnabled) {
        cd->capabilities[4] |= 1;
        // Capability 29 (byte 3, 0x20): IO80211AWDLPeerManager::configureValidAWDLChannels
        // tests it and otherwise logs "Dual band not supported" and keeps AWDL on
        // 2.4 GHz only (social 6, no 5 GHz channels), so its channel sequence never
        // overlaps a peer on 5 GHz. AppleBCMWLANCore::getCARD_CAPABILITIES sets it
        // from a firmware capability (feature flag 28). Only with -itlawdl.
        if (fHalService->get80211Controller()->ic_modecaps & (1 << IEEE80211_MODE_11A))
            cd->capabilities[3] |= 0x20;
    }
#if __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
    if (fSapIf) {
        // Match AppleBCMWLANCore::getCARD_CAPABILITIES:
        // byte 0 bit 7 (0x80) = APPLE80211_CAP_HOSTAP,
        // byte 7 bit 5 (0x20) = AP-STA SoftAP concurrency (feature flag 0x0c).
        cd->capabilities[0] |= 1 << APPLE80211_CAP_HOSTAP;
        cd->capabilities[7] |= 0x20;
        // CoreWLAN maps capability 80 to the WPA3 options in CWHostAPDialog.
        constexpr unsigned hostApWpa3 = 80;
        if ((caps & IEEE80211_C_RSN) && (caps & IEEE80211_C_MFP))
            setbit(cd->capabilities, hostApWpa3);
    }
#endif
#else
    // Keep the capability byte stable while reporting WOW only for a HAL
    // that can keep the firmware and PCI function alive in D3.
    cd->capabilities[2] = (magicPacketSupported && fHalService &&
        fHalService->supportsWowlan()) ? 0xFF : 0xEF;
    cd->capabilities[3] = 0x2B;
    cd->capabilities[5] = 0x40;
    cd->capabilities[6] = (
//                           1 |    //MFP capable
                           0x8 |
                           0x4 |
                           0x80
                           );
    *(uint16_t *)&cd->capabilities[8] = 0x201;
//
//    cd->capabilities[2] |= 0x10;
//    cd->capabilities[5] |= 0x1;
//
//    cd->capabilities[2] |= 0x2;
//
//    cd->capabilities[3] |= 0x20;
//
//    cd->capabilities[0] |= 0x80;
//
//    cd->capabilities[3] |= 0x80;
//    cd->capabilities[4] |= 0x4;
//
//    cd->capabilities[4] |= 0x1;
//    cd->capabilities[3] |= 0x1;
//    cd->capabilities[6] |= 0x8;
//
//    cd->capabilities[3] |= 3;
//    cd->capabilities[4] |= 2;
//    cd->capabilities[6] |= 0x10;
//    cd->capabilities[5] |= 0x20;
//    cd->capabilities[5] |= 0x80;
//
//    if (cd->capabilities[6] & 0x20) {
//        cd->capabilities[2] |= 8;
//    }
//    cd->capabilities[5] |= 8;
//    cd->capabilities[8] |= 2;
//
//    cd->capabilities[11] |= (2 | 4 | 8 | 0x10 | 0x20 | 0x40 | 0x80);

#endif
#if defined(ITL_AWDL_TARGET) && !defined(AIRPORT_WCL)
    // Sonoma (no WCL): wifip2pd checks raw byte 4 bit 0, and the native
    // configureValidAWDLChannels tests byte 3 bit 5 for 5 GHz.
    if (fAWDLEnabled) {
        cd->capabilities[4] |= 0x01;
        if (fHalService->get80211Controller()->ic_modecaps & (1 << IEEE80211_MODE_11A))
            cd->capabilities[3] |= 0x20;
    }
#endif
    return kIOReturnSuccess;
}

IOReturn AirportItlwm::
getDRIVER_VERSION(OSObject *object,
                                  struct apple80211_version_data *hv)
{
    if (!hv)
        return kIOReturnError;
    hv->version = APPLE80211_VERSION;
    snprintf(hv->string, sizeof(hv->string), "itlwm: %s%s fw: %s", ITLWM_VERSION, AIRPORTITLWM_BUILD, fHalService->getDriverInfo()->getFirmwareVersion());
    hv->string_len = strlen(hv->string);
    return kIOReturnSuccess;
}

IOReturn AirportItlwm::
getHARDWARE_VERSION(OSObject *object,
                                    struct apple80211_version_data *hv)
{
    if (!hv)
        return kIOReturnError;
    hv->version = APPLE80211_VERSION;
    strncpy(hv->string, fHalService->getDriverInfo()->getFirmwareVersion(), sizeof(hv->string));
    hv->string_len = strlen(fHalService->getDriverInfo()->getFirmwareVersion());
    return kIOReturnSuccess;
}

IOReturn AirportItlwm::
getCOUNTRY_CODE(OSObject *object,
                                struct apple80211_country_code_data *cd)
{
    if (!cd)
        return kIOReturnError;
    cd->version = APPLE80211_VERSION;
    /*
     * Report what the firmware applied. Upstream treats the wiphy as
     * self-managed: the firmware owns the regulatory domain and the driver only
     * passes it up, so neither the boot argument nor the framework's own value
     * may win over it. Fall back to the framework's value only while the
     * firmware has not answered, which is what lets it start resolving.
     */
    auto *info = fHalService ? fHalService->getDriverInfo() : nullptr;
    const char *cc_fw = info ? info->getFirmwareCountryCode() : nullptr;
    ItlCountryLocale::copyCountryCode(cd->cc,
        ItlCountryLocale::selectEffectiveCountryCode(cc_fw, geo_location_cc));
    return kIOReturnSuccess;
}

IOReturn AirportItlwm::
setCOUNTRY_CODE(OSObject *object, struct apple80211_country_code_data *data)
{
    if (!data)
        return kIOReturnBadArgument;
    const char *cc = reinterpret_cast<const char *>(data->cc);
    if (!ItlCountryLocale::isValidGeoCountryCode(cc))
        return kIOReturnSuccess;
#ifdef AIRPORT_WCL
    /*
     * Keep the framework's value as the fallback reported above, and hand the
     * change to the WCL side exactly as upstream does: that event is what makes
     * the framework re-read the country at all.
     *
     * Upstream stops there. One case needs more: a firmware that still reports
     * "ZZ"/"00" has only ever answered the cold-boot request with the world
     * domain, which carries no 6 GHz, and nothing asks it again on its own. So
     * that case - and only that case - is handed the framework's country, and
     * only while nothing is up, because pushing it underneath a live
     * association is what flipped the channel profile out from under the link.
     */
    bool changed = memcmp(geo_location_cc, data->cc, 2) != 0;
    ItlCountryLocale::copyCountryCode(geo_location_cc, cc);
    if (changed && fNetIf)
        static_cast<AirportItlwmSkywalkInterface *>(fNetIf)->handleWCLEvent(
            IEEE80211_EVT_COUNTRY_CODE_UPDATE, nullptr);
    auto *info = fHalService ? fHalService->getDriverInfo() : nullptr;
    auto *ic = fHalService ? fHalService->get80211Controller() : nullptr;
    auto *controller = fHalService ? fHalService->getDriverController() : nullptr;
    if (info && ic && controller && ItlCountryLocale::shouldForwardGeoToFirmware(
            info->getFirmwareCountryCode(), ic->ic_state == IEEE80211_S_RUN))
        controller->setCountryCode(cc);
#else
    XYLog("%s cc=%.2s\n", __FUNCTION__, cc);
    ItlCountryLocale::copyCountryCode(geo_location_cc, cc);
    if (fNetIf)
        fNetIf->postMessage(APPLE80211_M_COUNTRY_CODE_CHANGED, NULL, 0, 0);
#endif
    return kIOReturnSuccess;
}

IOReturn AirportItlwm::
getPOWER(OSObject *object,
                         struct apple80211_power_data *pd)
{
    if (!pd)
        return kIOReturnError;
    pd->version = APPLE80211_VERSION;
    pd->num_radios = 4;
    pd->power_state[0] = power_state;
    pd->power_state[1] = power_state;
    pd->power_state[2] = power_state;
    pd->power_state[3] = power_state;
    return kIOReturnSuccess;
}

IOReturn AirportItlwm::
setPOWER(OSObject *object,
         struct apple80211_power_data *pd)
{
    if (!pd)
        return kIOReturnError;
    IOLog("itlwm: setPOWER: num_radios[%d]  power_state(0:%u  1:%u  2:%u  3:%u)\n", pd->num_radios, pd->power_state[0], pd->power_state[1], pd->power_state[2], pd->power_state[3]);
    IOReturn ret = kIOReturnSuccess;
    if (pd->num_radios > 0) {
        struct ieee80211com *ic = fHalService->get80211Controller();
#ifdef AIRPORT_WCL
        bool isRunning = (ic->ic_ac.ac_if.if_flags & IFF_RUNNING) != 0;
        const unsigned long offState = kPowerStateOff;
        const unsigned long onState = kPowerStateOn;
#else
        bool isRunning = (ic->ic_ac.ac_if.if_flags & (IFF_UP | IFF_RUNNING)) != 0;
        const unsigned long offState = 1;
        const unsigned long onState = 2;
#endif
        if (pd->power_state[0] == 0) {
#ifdef AIRPORT_WCL
            power_state = 0;
            __atomic_add_fetch(&radioOffGeneration, 1U, __ATOMIC_RELEASE);
            if (fAWDLIf)
                fAWDLIf->stopForPowerOff();
            ic->ic_wcl_mac_reconfig = false;
#endif
            enableAwaitingPowerOn = false;
            IOReturn pmRet = changePowerStateToPriv(offState);
            if (pmRet != kIOReturnSuccess) {
#ifdef AIRPORT_WCL
                XYLogE("%s: changePowerStateToPriv(Off) returned 0x%x\n", __FUNCTION__, pmRet);
#else
                (void)pmRet;
#endif
            }
#ifdef AIRPORT_WCL
            if (ic->ic_ac.ac_if.if_flags & (IFF_UP | IFF_RUNNING)) {
                net80211_ifstats(ic);
                disableAdapter(bsdInterface);
            }
#else
            if (isRunning) {
                net80211_ifstats(ic);
                disableAdapter(bsdInterface);
            }
#endif
        } else {
            IOReturn pmRet = changePowerStateToPriv(onState);
            if (pmRet != kIOReturnSuccess) {
#ifdef AIRPORT_WCL
                XYLogE("%s: changePowerStateToPriv(On) returned 0x%x\n", __FUNCTION__, pmRet);
#else
                (void)pmRet;
#endif
            }
            if (!isRunning) {
                IOReturn enRet = enableAdapterWhenPowered();
                if (enRet != kIOReturnSuccess)
                    ret = enRet;
            }
        }
        power_state = (pd->power_state[0]);
    }

    return ret;
}

SInt32 AirportItlwm::apple80211_ioctl(IO80211SkywalkInterface *interface,unsigned long cmd,void *data, bool b1, bool b2)
{
    if (!ml_at_interrupt_context())
        XYLog("%s cmd: %s b1: %d b2: %d\n", __FUNCTION__, convertApple80211IOCTLToString((unsigned int)cmd), b1, b2);
#ifdef AIRPORT_WCL
    if (data) {
        const uint8_t *raw = static_cast<const uint8_t *>(data);
        auto wcl = OSDynamicCast(AirportItlwmSkywalkInterface, interface);
        if (wcl) {
            bool requestForm = raw[0] == 'e' && raw[1] == 'n';
            if (requestForm) {
                auto req = static_cast<struct apple80211req *>(data);
                if (req->req_type == APPLE80211_IOC_SCAN_REQ && req->req_data)
                    return wcl->setSCAN_REQ(static_cast<struct apple80211_scan_data *>(req->req_data));
                if (req->req_type == APPLE80211_IOC_SCAN_RESULT && req->req_data)
                    return wcl->getSCAN_RESULT(static_cast<struct apple80211_scan_result *>(req->req_data));
            } else if ((uint32_t)cmd == APPLE80211_IOC_SCAN_REQ) {
                return wcl->setSCAN_REQ(static_cast<struct apple80211_scan_data *>(data));
            } else if ((uint32_t)cmd == APPLE80211_IOC_SCAN_RESULT) {
                return wcl->getSCAN_RESULT(static_cast<struct apple80211_scan_result *>(data));
            }
        }
    }
    return kIOReturnUnsupported;
#else
    return super::apple80211_ioctl(interface, cmd, data, b1, b2);
#endif
}

SInt32 AirportItlwm::apple80211SkywalkRequest(UInt request,int cmd,IO80211SkywalkInterface *interface,void *data)
{
    if (!ml_at_interrupt_context())
        XYLog("%s 1 cmd: %s request: %d\n", __FUNCTION__, convertApple80211IOCTLToString(cmd), request);
    return kIOReturnUnsupported;
}

SInt32 AirportItlwm::apple80211SkywalkRequest(UInt request,int cmd,IO80211SkywalkInterface *interface,void *data,void *)
{
    if (!ml_at_interrupt_context())
        XYLog("%s 2 cmd: %s request: %d\n", __FUNCTION__, convertApple80211IOCTLToString(cmd), request);
    return kIOReturnUnsupported;
}

IOReturn AirportItlwm::enableAdapter(IONetworkInterface *netif)
{
    IOReturn status = fHalService->enable(netif);
    if (status != kIOReturnSuccess) {
        return status;
    }
    watchdogTimer->setTimeoutMS(kWatchDogTimerPeriod);
    watchdogTimer->enable();
    return kIOReturnSuccess;
}

void AirportItlwm::disableAdapter(IONetworkInterface *netif)
{
    if (watchdogTimer) {
        watchdogTimer->cancelTimeout();
        watchdogTimer->disable();
    }
#if defined(AIRPORT_WCL) && __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
    removeProperty("RadioCapabilities");
#endif
    if (fHalService) {
        IOReturn status = fHalService->disable(netif);
        if (status != kIOReturnSuccess)
            XYLogE("%s: fHalService->disable failed=0x%x\n", __FUNCTION__, status);
    }
}

IOReturn AirportItlwm::
tsleepHandler(OSObject* owner, void* arg0, void* arg1, void* arg2, void* arg3)
{
    AirportItlwm* dev = OSDynamicCast(AirportItlwm, owner);
    if (dev == 0)
        return kIOReturnError;

    if (arg1 == 0) {
        if (_fCommandGate->commandSleep(arg0, THREAD_INTERRUPTIBLE) == THREAD_AWAKENED)
            return kIOReturnSuccess;
        else
            return kIOReturnTimeout;
    } else {
        AbsoluteTime deadline;
        uint64_t absDelta = 0;
        nanoseconds_to_absolutetime(*(uint64_t *)arg1, &absDelta);
        clock_absolutetime_interval_to_deadline(absDelta, reinterpret_cast<uint64_t *>(&deadline));
        if (_fCommandGate->commandSleep(arg0, deadline, THREAD_INTERRUPTIBLE) == THREAD_AWAKENED)
            return kIOReturnSuccess;
        else
            return kIOReturnTimeout;
    }
}

bool AirportItlwm::initPCIPowerManagment(IOPCIDevice *provider)
{
    UInt16 reg16;

    reg16 = provider->configRead16(kIOPCIConfigCommand);

    reg16 |= ( kIOPCICommandBusMaster       |
               kIOPCICommandMemorySpace     |
               kIOPCICommandMemWrInvalidate );

    reg16 &= ~kIOPCICommandIOSpace;  // disable I/O space

    provider->configWrite16( kIOPCIConfigCommand, reg16 );
    provider->findPCICapability(kIOPCIPowerManagementCapability,
                                &pmPCICapPtr);
    if (pmPCICapPtr) {
        UInt16 pciPMCReg = provider->configRead32(pmPCICapPtr) >> 16;
        if (pciPMCReg & (kPCIPMCPMESupportFromD3Hot |
                kPCIPMCPMESupportFromD3Cold))
            magicPacketSupported = true;
        provider->configWrite16(pmPCICapPtr + 4, kPCIPMCSPMEStatus);
        IOSleep(10);
    }
    return true;
}

static IOPMPowerState powerStateArray[kPowerStateCount] =
{
    {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {1, kIOPMDeviceUsable, kIOPMPowerOn, kIOPMPowerOn, 0, 0, 0, 0, 0, 0, 0, 0}
};

void AirportItlwm::unregistPM()
{
    if (powerOffThreadCall) {
        thread_call_free(powerOffThreadCall);
        powerOffThreadCall = NULL;
    }
    if (powerOnThreadCall) {
        thread_call_free(powerOnThreadCall);
        powerOnThreadCall = NULL;
    }
}

IOReturn AirportItlwm::setPowerState(unsigned long powerStateOrdinal, IOService *policyMaker)
{
    IOReturn result = IOPMAckImplied;

    if (pmPowerState == powerStateOrdinal)
        return result;
    switch (powerStateOrdinal) {
        case kPowerStateOff:
            if (powerOffThreadCall) {
                retain();
                if (thread_call_enter(powerOffThreadCall))
                    release();
                result = 5000000;
            } else {
                result = kIOReturnNotReady;
            }
            break;
        case kPowerStateOn:
            if (powerOnThreadCall) {
                retain();
                if (thread_call_enter(powerOnThreadCall))
                    release();
                result = 5000000;
            } else {
                result = kIOReturnNotReady;
            }
            break;

        default:
            break;
    }
    return result;
}

IOReturn AirportItlwm::setWakeOnMagicPacket(bool active)
{
    magicPacketEnabled = active;
    setProperty("ItlwmMagicPacketEnabled", active);
    if (fHalService && fHalService->setMagicPacketEnabled(active) !=
        kIOReturnSuccess)
        return kIOReturnError;
    return kIOReturnSuccess;
}

static IOReturn setPowerStateOffGated(OSObject *owner, void *, void *, void *, void *)
{
    AirportItlwm *self = OSDynamicCast(AirportItlwm, owner);
    if (!self)
        return kIOReturnBadArgument;
    self->setPowerStateOff();
    return kIOReturnSuccess;
}

static IOReturn setPowerStateOnGated(OSObject *owner, void *, void *, void *, void *)
{
    AirportItlwm *self = OSDynamicCast(AirportItlwm, owner);
    if (!self)
        return kIOReturnBadArgument;
    self->setPowerStateOn();
    return kIOReturnSuccess;
}

static void handleSetPowerStateOff(thread_call_param_t param0,
                             thread_call_param_t param1)
{
    AirportItlwm *self = (AirportItlwm *)param0;
    if (!self)
        return;

    IOCommandGate *gate = self->getCommandGate();
    if (!gate || gate->runAction(setPowerStateOffGated) != kIOReturnSuccess)
        XYLogE("%s: runAction failed\n", __FUNCTION__);
    self->release();
}

static void handleSetPowerStateOn(thread_call_param_t param0,
                            thread_call_param_t param1)
{
    AirportItlwm *self = (AirportItlwm *)param0;
    if (!self)
        return;

    IOCommandGate *gate = self->getCommandGate();
    if (!gate || gate->runAction(setPowerStateOnGated) != kIOReturnSuccess)
        XYLogE("%s: runAction failed\n", __FUNCTION__);
    self->release();
}

IOReturn AirportItlwm::registerWithPolicyMaker(IOService *policyMaker)
{
    IOReturn ret;

    pmPowerState = kPowerStateOn;
    pmPolicyMaker = policyMaker;

    powerOffThreadCall = thread_call_allocate(
                                            (thread_call_func_t)handleSetPowerStateOff,
                                            (thread_call_param_t)this);
    powerOnThreadCall  = thread_call_allocate(
                                            (thread_call_func_t)handleSetPowerStateOn,
                                              (thread_call_param_t)this);
    ret = pmPolicyMaker->registerPowerDriver(this,
                                             powerStateArray,
                                             kPowerStateCount);
    return ret;
}


void AirportItlwm::suspendSecondaryInterfacesForPowerOff()
{
#ifdef ITL_AWDL_TARGET
#if __IO80211_TARGET >= __MAC_26_0
    if (fSapIf)
        fSapIf->suspendForPowerOff();
#endif
    if (fAWDLIf)
        fAWDLIf->stopForPowerOff();
#endif
}

void AirportItlwm::resumeSecondaryInterfacesAfterPowerOn()
{
#ifdef ITL_AWDL_TARGET
#if __IO80211_TARGET >= __MAC_26_0
    if (fSapIf)
        fSapIf->resumeAfterPowerOff();
#endif
    if (fAWDLIf)
        fAWDLIf->resumeAfterPowerOff();
#endif
}

bool AirportItlwm::prepareWowlan()
{
    if (!fHalService || !magicPacketSupported ||
        !fHalService->supportsWowlan() ||
        !(magicPacketEnabled || fHalService->getWowEnabled()))
        return false;
    auto *ic = fHalService->get80211Controller();
    if (!ic || ic->ic_state != IEEE80211_S_RUN || !ic->ic_bss ||
        !ic->ic_bss->ni_port_valid)
        return false;
#ifdef __PRIVATE_SPI__
    if (bsdInterface) {
        bsdInterface->stopOutputThread();
        bsdInterface->flushOutputQueue();
    }
#endif
    ifq_flush(&ic->ic_ac.ac_if.if_snd);
    mq_purge(&ic->ic_mgtq);
    if (watchdogTimer) {
        watchdogTimer->cancelTimeout();
        watchdogTimer->disable();
    }
    suspendSecondaryInterfacesForPowerOff();
    setProperty("ItlwmWowPrepare", true);
    return true;
}

void AirportItlwm::restoreWowlanInterfaces()
{
    resumeSecondaryInterfacesAfterPowerOn();
#ifdef __PRIVATE_SPI__
    if (bsdInterface && (currentStatus & kIONetworkLinkActive))
        bsdInterface->startOutputThread();
#endif
    if (watchdogTimer) {
        watchdogTimer->setTimeoutMS(kWatchDogTimerPeriod);
        watchdogTimer->enable();
    }
    setProperty("ItlwmWowPrepare", false);
}

void AirportItlwm::setPowerStateOff()
{
    XYLog("%s\n", __FUNCTION__);
    const bool wowPrepared = prepareWowlan();
    if (wowPrepared) {
        IOReturn wowResult = kIOReturnBusy;
        for (unsigned attempt = 0; attempt < 5 &&
                wowResult == kIOReturnBusy; attempt++) {
            if (attempt)
                IOSleep(20);
            wowResult = fHalService->enterD3Wowlan();
        }
        if (wowResult == kIOReturnSuccess) {
            if (pciNub && pmPCICapPtr) {
                UInt16 pmcsr = pciNub->configRead16(pmPCICapPtr + 4);
                pmcsr &= ~kPCIPMCSPMEEnable;
                pmcsr |= kPCIPMCSPMEStatus;
                pciNub->configWrite16(pmPCICapPtr + 4, pmcsr);
                pciNub->configWrite16(pmPCICapPtr + 4,
                    pmcsr | kPCIPMCSPMEEnable);
            }
            const IOReturn pciResult = pciNub ?
                pciNub->enablePCIPowerManagement(kPCIPMCSPowerStateD3) :
                kIOReturnNotReady;
            if (pciResult == kIOReturnSuccess) {
                wowSession = true;
#if defined(AIRPORT_WCL) && __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
                publishRadioCapabilities(this, fHalService, fAWDLEnabled,
                                         magicPacketSupported, magicPacketEnabled);
#endif
                pmPowerState = kPowerStateOff;
                setProperty("ItlwmWowEntered", true);
                pmPolicyMaker->acknowledgeSetPowerState();
                return;
            }
            setProperty("ItlwmWowPCIError", pciResult, 32);
            fHalService->exitD3Wowlan();
        }
        setProperty("ItlwmWowEnterError", wowResult, 32);
        setProperty("ItlwmWowPrepare", false);
    }
    wowSession = false;
    pmPowerState = kPowerStateOff;
    if (!wowPrepared)
        suspendSecondaryInterfacesForPowerOff();
#ifdef AIRPORT_WCL
    sleepRadioGeneration = __atomic_load_n(&radioOffGeneration, __ATOMIC_ACQUIRE);
    lidRadioWasUp = power_state && fHalService &&
        (fHalService->get80211Controller()->ic_ac.ac_if.if_flags & IFF_UP);
    lidWakeAvailability(false);
#endif
    enableAwaitingPowerOn = false;
    disableAdapter(bsdInterface);
    pmPolicyMaker->acknowledgeSetPowerState();
}

#ifdef AIRPORT_WCL
static bool wokeFromClamshell()
{
    auto *root = IOService::getPMRootDomain();
    if (!root)
        return false;
    auto *reason = root->copyProperty(kRootDomainSleepReasonKey);
    auto *text = OSDynamicCast(OSString, reason);
    const bool clamshell = text && text->isEqualTo(kIOPMClamshellSleepKey);
    if (reason)
        reason->release();
    if (!clamshell)
        return false;
    auto *lid = root->copyProperty(kAppleClamshellStateKey);
    const bool open = lid == kOSBooleanFalse;
    if (lid)
        lid->release();
    return open;
}

void AirportItlwm::lidWakeAvailability(bool ready)
{
    lidFirmwareReady = ready && pmPowerState == kPowerStateOn;
    if (lidWakeWaiting) {
        lidWakeWaiting = false;
        getCommandGate()->commandWakeup(&lidWakeWaiting);
    }
}

void AirportItlwm::restoreLidRadio()
{
    const bool wasUp = lidRadioWasUp;
    const uint32_t generation = sleepRadioGeneration;
    lidRadioWasUp = false;
    if (!wasUp || !power_state || generation != __atomic_load_n(&radioOffGeneration, __ATOMIC_ACQUIRE))
        return;
    if (!bsdInterface || !fHalService || !watchdogTimer || isInactive() ||
        !getCommandGate() || !fWatchdogWorkLoop || !fWatchdogWorkLoop->inGate())
        return;
    const bool alreadyUp = (fHalService->get80211Controller()->ic_ac.ac_if.if_flags & IFF_UP) != 0;
    if (alreadyUp && lidFirmwareReady)
        return;
    const bool waitClamshell = wokeFromClamshell();
    AbsoluteTime deadline = {};
    clock_interval_to_deadline(1000, kMillisecondScale, reinterpret_cast<uint64_t *>(&deadline));
    if (waitClamshell)
        lidWakeWaiting = true;
    const IOReturn start = alreadyUp ? kIOReturnSuccess : enableAdapter(bsdInterface);
    if (start == kIOReturnSuccess)
        enableAwaitingPowerOn = false;
    while (waitClamshell && start == kIOReturnSuccess && lidWakeWaiting && power_state &&
           generation == __atomic_load_n(&radioOffGeneration, __ATOMIC_ACQUIRE)) {
        if (getCommandGate()->commandSleep(&lidWakeWaiting, deadline, THREAD_UNINT) != THREAD_AWAKENED)
            break;
    }
    lidWakeWaiting = false;
    if (generation != __atomic_load_n(&radioOffGeneration, __ATOMIC_ACQUIRE) && !power_state &&
        fHalService && (fHalService->get80211Controller()->ic_ac.ac_if.if_flags & IFF_UP))
        disableAdapter(bsdInterface);
}
#endif

void AirportItlwm::setPowerStateOn()
{
    XYLog("%s\n", __FUNCTION__);
    bool wowRestart = false;
#ifdef AIRPORT_WCL
    if (fHalService && (wowSession || lidRadioWasUp)) {
        auto *ic = fHalService->get80211Controller();
        if (ic && ItlChannelPolicy::transition({ItlChannelPolicy::Event::SleepWake},
            {!!ic->ic_awdl_mld_profile}).clearAll) {
            memset(ic->ic_beacon_hint, 0, sizeof(ic->ic_beacon_hint));
            ic->ic_awdl_mld_woke = true;
        }
    }
#endif
    if (wowSession) {
        wowSession = false;
        if (pciNub) {
            IOReturn d0Ret = pciNub->enablePCIPowerManagement(kPCIPMCSPowerStateD0);
            if (d0Ret != kIOReturnSuccess)
                XYLogE("%s: enablePCIPowerManagement(D0) failed=0x%x\n", __FUNCTION__, d0Ret);
            if (pmPCICapPtr) {
                const UInt16 pmcsr = pciNub->configRead16(pmPCICapPtr + 4);
                pciNub->configWrite16(pmPCICapPtr + 4,
                    (pmcsr & ~kPCIPMCSPMEEnable) | kPCIPMCSPMEStatus);
            }
        }
        const IOReturn wowResult = fHalService ?
            fHalService->exitD3Wowlan() : kIOReturnNotReady;
        setProperty("ItlwmWowExitError", wowResult, 32);
        if (wowResult == kIOReturnSuccess) {
            restoreWowlanInterfaces();
#if defined(AIRPORT_WCL) && __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
            publishRadioCapabilities(this, fHalService, fAWDLEnabled,
                                     magicPacketSupported, magicPacketEnabled);
#endif
            pmPowerState = kPowerStateOn;
            setProperty("ItlwmWowEntered", false);
            pmPolicyMaker->acknowledgeSetPowerState();
            return;
        }
        setProperty("ItlwmWowEntered", false);
        setProperty("ItlwmWowPrepare", false);
        if (bsdInterface)
            disableAdapter(bsdInterface);
        wowRestart = true;
    }
    pmPowerState = kPowerStateOn;
#ifdef AIRPORT_WCL
    restoreLidRadio();
    if (wowRestart && power_state && bsdInterface && fHalService) {
        IOReturn enRet = enableAdapter(bsdInterface);
        if (enRet != kIOReturnSuccess)
            XYLogE("%s: wowRestart enableAdapter failed=0x%x\n", __FUNCTION__, enRet);
    }
#else
    if (bsdInterface != nullptr && fHalService != nullptr &&
        (wowRestart || !(fHalService->get80211Controller()->
            ic_ac.ac_if.if_flags & IFF_UP))) {
        IOReturn enRet = enableAdapter(bsdInterface);
        if (enRet != kIOReturnSuccess)
            XYLogE("%s: enableAdapter failed=0x%x\n", __FUNCTION__, enRet);
    }
#endif
    pmPolicyMaker->acknowledgeSetPowerState();
    // Wi-Fi was asked for while the card was still off: start it now that it is powered. The interface has IFF_UP
    // by then only if an earlier start went through, and ItlIwx::enable returns at once in that case.
    if (enableAwaitingPowerOn && power_state && bsdInterface != nullptr && fHalService != nullptr) {
        enableAwaitingPowerOn = false;
        XYLog("%s: starting the deferred Wi-Fi enable\n", __FUNCTION__);
        IOReturn enRet = enableAdapter(bsdInterface);
        if (enRet != kIOReturnSuccess)
            XYLogE("%s: deferred enableAdapter failed=0x%x\n", __FUNCTION__, enRet);
    }
    if (power_state && fHalService != nullptr &&
        (fHalService->get80211Controller()->ic_ac.ac_if.if_flags & IFF_UP))
        resumeSecondaryInterfacesAfterPowerOn();
}

/*
 * On a full wake macOS can ask for Wi-Fi (setPOWER, or the interface's enable) a few milliseconds before the power
 * manager has powered the card back on. The card then reads all-ones, initialisation fails, and IFF_UP is already
 * set, so nothing started it again until the user toggled Wi-Fi. While the power state is off, remember the request
 * and start the adapter in setPowerStateOn. A power-off or a Wi-Fi-off request in between drops it, so a dark wake
 * never starts Wi-Fi. Before power management is registered there is no power state to wait for.
 */
IOReturn AirportItlwm::enableAdapterWhenPowered()
{
    if (pmPolicyMaker && pmPowerState != kPowerStateOn) {
        enableAwaitingPowerOn = true;
        setProperty("ItlwmEnableDeferrals", ++enableDeferrals, 32);
        XYLog("%s: power is off, starting Wi-Fi once it is on\n", __FUNCTION__);
        return kIOReturnSuccess;
    }
    enableAwaitingPowerOn = false;
    return enableAdapter(bsdInterface);
}
