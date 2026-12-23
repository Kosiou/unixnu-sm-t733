"""Instrument a private USB source copy for one opt-in route audit only."""
def instrument(source,version=22):
    if version==29:
        source=instrument(source,28)
        assert source.count('probe == 28;')==1 and source.count('T733 WPSS28 audit=')==1
        return source.replace('probe == 28;','probe == 29;').replace('T733 WPSS28 audit=','T733 WPSS29 audit=').replace('"UsbWlanCycle.h"','"UsbWlanCycle29.h"')
    if version==28:
        source=instrument(source,26)
        for a,b in (
            ('"UsbWlanLate.h"', '"UsbWlanCycle.h"'),
            ('probe == 26;', 'probe == 28;'),
            ('T733 WPSS26 audit=', 'T733 WPSS28 audit='),
            ('t733_dry_launch();','t733_cycle_launch(&obs.owners);'),
            ('if (return_pending && !panicking) {','if (return_pending && !panicking && !__atomic_load_n(&bank_busy,__ATOMIC_ACQUIRE)) {')):
            if source.count(a)!=1:raise ValueError('Unexpected WPSS26 source')
            source=source.replace(a,b)
        return source
    if version==27:
        source=instrument(source,26)
        for a,b in (
            ('"UsbWlanLate.h"', '"UsbWlanFormat.h"'),
            ('probe == 26;', 'probe == 27;'),
            ('struct t733_late obs', 'struct t733_format obs'),
            ('t733_late_check(&audit_pending','t733_format_check(&audit_pending'),
            ('T733 WPSS26 audit=%d samples=%u active=%u dpu=%u layout=%u shape=%u cable=%d\\n", audit_result, obs.owners.scan.samples, obs.owners.enabled, obs.owners.display, obs.owners.layout, obs.owners.shape, obs.owners.scan.first.cable);\n            if (!audit_result) t733_dry_launch();',
             'T733 WPSS27 format=%d samples=%u view=%u restored=%u\\n", audit_result, obs.late.owners.scan.samples, obs.view, obs.restored);')):
            if source.count(a)!=1:raise ValueError('Unexpected WPSS26 source')
            source=source.replace(a,b)
        return source
    if version==26:
        if __package__:from .reserve_context import usb_allocator
        else:from reserve_context import usb_allocator
        from pathlib import Path
        source=usb_allocator(instrument(source,25))
        # XNU stages .h files but no .inc snippets.
        impl=Path(__file__).with_name('WlanReservation.inc').read_text()
        source=source.replace('#include "WlanReservation.inc"',impl)
        for a,b in (
            ('"UsbWlanOwners.h"','"UsbWlanLate.h"'),
            ('probe == 25;', 'probe == 26;'),
            ('struct t733_owners obs','struct t733_late obs'),
            ('t733_owners_check(&audit_pending','t733_late_check(&audit_pending'),
            ('WPSS25 audit=', 'WPSS26 audit='),
            ('obs.scan.samples, obs.enabled, obs.display, obs.layout, obs.shape, obs.scan.first.cable);',
             'obs.owners.scan.samples, obs.owners.enabled, obs.owners.display, obs.owners.layout, obs.owners.shape, obs.owners.scan.first.cable);\n            if (!audit_result) t733_dry_launch();')):
            if source.count(a)!=1:raise ValueError('Unexpected WPSS25 source')
            source=source.replace(a,b)
        return source
    if '#include "Return.h"' not in source or 'T733_WIFI_RETURN' in source:
        raise ValueError('Expected USB return without wireless lifecycle')
    def edit(old,new):
        nonlocal source
        if source.count(old)!=1:raise ValueError('Unexpected USB source layout')
        source=source.replace(old,new)
    key='static void usb_thread(void *arg __unused, wait_result_t result __unused)\n{'
    edit(key,'#include "UsbRouteAudit.h"\n'+key)
    key='    unsigned reported_generation = 0;'
    edit(key,'''    unsigned probe = 0;
    bool audit_pending = return_enabled &&
        PE_parse_boot_argn("t733-wpss-probe", &probe, sizeof(probe)) && probe == 22;
    int audit_result = -1;
'''+key)
    key='''                poll_events();
            }
            if ((u.reconnect'''
    edit(key,'''                poll_events();
                if (audit_pending) audit_result = t733_audit_once(&audit_pending);
            }
            if ((u.reconnect''')
    key='        if (return_pending && !panicking) {'
    edit(key,'''        if (audit_result >= 0 && !panicking) {
            printf("T733 WPSS22 usb-routes=%d\\n", audit_result);
            audit_result = -1;
        }
'''+key)
    if version in (23,24,25):
        edit('#include "UsbRouteAudit.h"', '#include "UsbWlanCheck.h"')
        edit('probe == 22;', 'probe == 23;')
        edit('    int audit_result = -1;', '    struct t733_observations obs = {0, -1, 0};\n    int audit_result = -1;')
        edit('if (audit_pending) audit_result = t733_audit_once(&audit_pending);',
             """if (audit_pending) {
                    uint64_t ns;
                    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
                    audit_result = t733_board_check(&audit_pending, &obs, ns);
                }""")
        edit('printf("T733 WPSS22 usb-routes=%d\\n", audit_result);',
             'printf("T733 WPSS23 bank-check=%d samples=%u cable=%d\\n", audit_result, obs.samples, obs.cable);')
        if version in (24,25):
            edit('"UsbWlanCheck.h"','"UsbWlanSurvey.h"')
            edit('probe == 23;', 'probe == 24;')
            edit('struct t733_observations obs = {0, -1, 0};','struct t733_survey obs = {0};')
            edit('t733_board_check(&audit_pending','t733_survey_check(&audit_pending')
            edit('printf("T733 WPSS23 bank-check=%d samples=%u cable=%d\\n", audit_result, obs.samples, obs.cable);',
                 'printf("T733 WPSS24 survey=%d samples=%u classes=%u va64=%u cable=%d\\n", audit_result, obs.samples, obs.classes, obs.va64, obs.first.cable);')
        if version==25:
            edit('"UsbWlanSurvey.h"','"UsbWlanOwners.h"')
            edit('probe == 24;', 'probe == 25;')
            edit('struct t733_survey obs','struct t733_owners obs')
            edit('t733_survey_check(&audit_pending','t733_owners_check(&audit_pending')
            edit('T733 WPSS24 survey=%d samples=%u classes=%u va64=%u cable=%d\\n", audit_result, obs.samples, obs.classes, obs.va64, obs.first.cable',
                 'T733 WPSS25 audit=%d samples=%u active=%u dpu=%u layout=%u shape=%u cable=%d\\n", audit_result, obs.scan.samples, obs.enabled, obs.display, obs.layout, obs.shape, obs.scan.first.cable')
    elif version!=22:raise ValueError('Unexpected observer')
    return source
