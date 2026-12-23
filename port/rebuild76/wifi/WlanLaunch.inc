// Runs in the single sleepable worker after IOBSD. No configuration is
// accepted over USB. The identity comes from the paired test payload only.
static bool boardAuthorized(){
    return t733_wlan_runtime_open() && t733_radio_owned() && !t733_radio_requested();
}
static unsigned launchWlan(){
    if(!t733_wlan_runtime_open())return 1;
    Lease lease{};
    if(t733_registry_address(lease.mac) || t733_registry_identity(lease.mac))return 2;
    t733_wlan_window window{};
    if(!t733_wlan_take_window(&window) || !window.mapping ||
       (reinterpret_cast<uintptr_t>(window.mapping)&4095) || !window.owned || !window.owned())return 3;
    lease.mapping=window.mapping;
    lease.physical=0x15000000;
    lease.length=0x100000;
    lease.ownsContext=window.owned;
    lease.authorized=boardAuthorized;
    // The default board profile remains fixed. Do not derive it from GPIO.
    lease.antenna=0;
    if(!t733_wlan_runtime_open() || !window.owned())return 4;
    return runBoard(lease)?0:5;
}
