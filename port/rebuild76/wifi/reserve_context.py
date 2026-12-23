"""Private full-driver build. Explicit slot and bank exclusions in both allocators."""
from pathlib import Path
here=Path(__file__).resolve().parent
def edit(s,old,new):
    if s.count(old)!=1:raise ValueError('unexpected allocator or handoff source')
    return s.replace(old,new)
def usb_allocator(s):
    s=edit(s,'static bool configure_stream(void)', '''#include "WlanReservation.inc"
static bool configure_stream(void)''')
    s=edit(s,'            free_slot = i;', '            if (i != T733_WLAN_SLOT) free_slot = i;')
    s=edit(s,'    if (slot == 0xffffffffU) {\n        return false;',
           '    if (slot == 0xffffffffU || slot == T733_WLAN_SLOT) {\n        return false;')
    s=edit(s,'if (i != board.protected_bank && !used[i]', 'if (i != T733_WLAN_BANK && i != board.protected_bank && !used[i]')
    # The caller may continue using USB on other valid layouts; the WLAN
    # reservation remains closed unless this is the proven board layout.
    s=edit(s,'    return read_reg(u.smmu, 0xc00 + 4 * slot) == bank;', """    if (read_reg(u.smmu, 0xc00 + 4 * slot) != bank) return false;
    wlan_stream_ready = slot == 6 && bank == 9 &&
        read_reg(u.smmu, 0x800 + 4 * slot) == (0x80000000U | board.stream);
    return true;""")
    return s

def usb(s):
    s=usb_allocator(s)
    # Keep the window private until the actual controller owner has observed
    # stable, configured USB and a fault-free, unreferenced bank.
    key='static void usb_thread(void *arg __unused, wait_result_t result __unused)\n{'
    s=edit(s,key,'#define T733_LATE_HOST\n#include "UsbWlanLate.h"\n#undef T733_LATE_HOST\n#include "WlanDispatch.inc"\n'+key)
    # Source must already have the return patch. Never read return_enabled
    # before the USB thread has actually parsed its opt-in.
    key='    return_enabled = PE_parse_boot_argn("t733-usb-return", &opt_in, sizeof(opt_in)) && opt_in == 1;'
    s=edit(s,key,key+"""
    bool observe = wlan_opt_in();
    int observation_result = -1;
    struct t733_late observation = {0};""")
    key="""                poll_events();
            }
            if ((u.reconnect"""
    s=edit(s,key,"""                poll_events();
                if (observe) {
                    uint64_t now;
                    absolutetime_to_nanoseconds(mach_absolute_time(), &now);
                    observation_result = t733_late_check(&observe, &observation, now);
                    if (!observation_result && (observation.owners.layout!=312076 ||
                        observation.owners.shape!=10066329 || observation.owners.scan.first.cable!=0))
                        observation_result = 27;
                }
            }
            if ((u.reconnect""")
    key="""            os_atomic_store(&controller_owner, 0, release);
        }
        if (return_pending && !panicking) {"""
    return edit(s,key,key.replace('        if (return_pending',"""        if (observation_result >= 0 && !panicking) {
            printf("T733 WLAN preflight=%d samples=%u\\n", observation_result, observation.owners.scan.samples);
            if (!observation_result)
                wlan_dispatch();
            observation_result = -1;
        }
        if (return_pending"""))
def storage(s):
    s=edit(s,'struct UfsSmmuPlan {','#include "RouteLayout.h"\nstruct UfsSmmuPlan {')
    s=edit(s,'if (!p.reuse) {\n        p.slot = i;', 'if (!p.reuse && i != T733_WLAN_SLOT) {\n        p.slot = i;')
    s=edit(s,'  uint32_t sctlr = read((p.pages + p.bank) * 4096);', '''  if (p.bank == T733_WLAN_BANK || p.slot == T733_WLAN_SLOT) {
    p.error = "reserved context bank already used"; return p;
  }
  uint32_t sctlr = read((p.pages + p.bank) * 4096);''')
    return edit(s,'  if (p.error) return p.error;', '''  if (p.error) return p.error;
  if (p.bank == T733_WLAN_BANK || p.slot == T733_WLAN_SLOT) return "WLAN reservation";''')


def assembled_usb(source, *, wifi_stats=True):
    # The fixed XNU copy stage only takes the driver's headers and .c file.
    s=usb(source)
    if wifi_stats:
        key='            network_requested = false;'
        s=edit(s,key,key+'''
            extern void t733_wifi_dump_stats(void);
            if (return_enabled && !get_system_inshutdown())
                t733_wifi_dump_stats();''')
    for name in ('WlanReservation.inc','WlanDispatch.inc'):
        s=edit(s,'#include "'+name+'"',(here/name).read_text())
    return '#define T733_WIFI_RETURN 1\n'+s
