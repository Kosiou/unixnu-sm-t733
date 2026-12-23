"""Host only. Build and execute the exact USB and UFS planner code, never a device driver."""
from reserve_context import storage, usb, here, assembled_usb
from tempfile import TemporaryDirectory
from pathlib import Path
from subprocess import run
if not __debug__:raise SystemExit('assertions required')
drivers=here.parents[1]/'device/drivers'
with TemporaryDirectory() as td:
    d=Path(td)
    (d/'SmmuTakeover.h').write_text(storage((drivers/'NativeUfs/SmmuTakeover.h').read_text()))
    s=usb((here.parents[1]/'device/build/wpss21/board/drivers/NativeUsbDebug/native_usb_debug.c').read_text())
    assert s.index('return_enabled = PE_parse_boot_argn')<s.index('bool observe = wlan_opt_in();')
    assert s.index('os_atomic_store(&controller_owner, 0, release);',s.index('bool observe ='))<s.index('wlan_dispatch();')
    final=assembled_usb((here.parents[1]/'device/build/wpss21/board/drivers/NativeUsbDebug/native_usb_debug.c').read_text())
    assert 't733_late_check(&observe' in final and 't733_board_check(&observe' not in final
    assert 'T733_WIFI_RETURN 1' in final and 'WlanDispatch.inc' not in final and 'WlanReservation.inc' not in final
    assert final.count('wlan_dispatch();')==1 and 'observation.owners.scan.samples' in final
    (d/'UsbAllocator.inc').write_text(s[s.index('#include "WlanReservation.inc"'):s.index('static bool stop_controller(void)')])
    run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-pthread','-fsanitize=address,undefined',
         '-fno-sanitize-recover=all','-I',d,'-I',here,here/'ReservationTest.cpp','-o',d/'reservation'],check=True)
    run([d/'reservation'],check=True)
