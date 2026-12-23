bool gpuReady() {
    return __atomic_load_n(native_adreno_a6xx_stats,__ATOMIC_ACQUIRE)==7 &&
           native_adreno_a6xx_stats[16]==6 && !native_adreno_a6xx_stats[17] && !native_adreno_a6xx_stats[18];
}
#if WPSS_VERSION >= 4 && WPSS_VERSION <= 20
// Use the same IOKit Start property as t733-adreno --stage query. The
// control driver checks administrator privilege and owns one-shot start.
static bool requestGpu() {
    auto *match=IOService::serviceMatching("NativeAdrenoControl");
    auto *control=match ? IOService::waitForMatchingService(match,15000000000ULL) : nullptr;
    OSSafeReleaseNULL(match);
    if (!control) {
        printf(WPSS_LOG "control unavailable\n");
        return false;
    }
    auto *attempted=control->copyProperty("Attempted");
    IOReturn rc=kIOReturnNotReady;
    if (attempted==kOSBooleanFalse) {
        auto *request=OSDictionary::withCapacity(1);
        if (request && request->setObject("Start",kOSBooleanTrue))
            rc=control->setProperties(request);
        OSSafeReleaseNULL(request);
    } else if (attempted==kOSBooleanTrue) {
        rc=kIOReturnBusy;
    }
    printf(WPSS_LOG "control prior=%u rc=%x\n",unsigned(attempted==kOSBooleanTrue),unsigned(rc));
    OSSafeReleaseNULL(attempted);
    control->release();
    return rc==kIOReturnSuccess || rc==kIOReturnBusy;
}
#endif
