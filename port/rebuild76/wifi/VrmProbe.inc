static bool sampleDb(unsigned n) {
    constexpr uint64_t start=0x80860000,bytes=0x20000;
    if (pmap_has_managed_page(atop_64(start),atop_64(start+bytes-1)))return false;
    auto *mem=IODeviceMemory::withRange(start,bytes);
    auto *map=mem ? mem->map(kIOMapAnywhere|kIOMapInhibitCache|kIOMapReadOnly) : nullptr;
    OSSafeReleaseNULL(mem);
    VrmAudit a{};
    bool ok=map && map->getLength()==bytes && map->getVirtualAddress() &&
        a.read(reinterpret_cast<const volatile uint8_t *>(map->getVirtualAddress()),bytes);
    OSSafeReleaseNULL(map);
    if(!ok)return false;
    printf(WPSS_LOG "db=%u groups=%u entries=%u rows=%u seen=%x dup=%x group=%x type=%x low=%x alias=%x\n",
           n,a.groups,a.entries,a.count,a.seen,a.dup,a.groupMismatch,a.typeMismatch,a.unaligned,a.alias);
    for(unsigned i=0;i<a.count;++i){
        const auto &r=a.rows[i];
        printf(WPSS_LOG "row=%u seq=%u smpb=%u group=%u index=%u addr=%x\n",
               n,i,r.rail,r.group,r.index,r.address);
    }
    return true;
}
