"""Local T733 board objects shared by the link replay and opt-in build."""
from pathlib import Path
import json,os,runpy,subprocess as sp,sys
here=Path(__file__).resolve().parent
root=here.parents[1]
def pen_board():
    return runpy.run_path(str(here.parent/'pen/pen_board.py'))

def amp_inputs(out):
    audio=here.parent/'audio'
    files=('T733AmpPins.inc','T733AmpClock.inc')
    board=runpy.run_path(str(audio/'audio_board.py'))['report']()
    ctl=board['control']
    assert board['overlays']==3 and ctl['shared_bus'] and ctl['bus']=='i2c18' and ctl['engine']==1
    assert ctl['gcc']==[70,102,103] and ctl['tlmm']==[4,5]
    assert ctl['shared_reset_gpio']==6 and ctl['shared_interrupt_gpio']==55
    return {name:(audio/name).read_bytes() for name in files}

def bt_inputs(out):
    """Validate the board and the pinned TLMM, GCC and supply observers."""
    source=here.parent/'bluetooth'
    names=('T733BtVotes.inc','T733BtPins.inc','T733BtSerial.inc','T733BtFifo.inc','T733BtReset.inc',
           'T733BtLink.h','T733BtVersion.inc','T733BtPort.inc','T733BtCapabilities.inc')
    board=runpy.run_path(str(source/'bt_board.py'))['report']()
    assert board['uart']['pins']==dict(cts=28,rts=29,tx=30,rx=31) and board['uart']['gcc']==[82,102,103]
    assert board['gpios']=={'bt-reset':85,'bt-sw-ctrl':86,'wl-reset':84}
    supply=runpy.run_path(str(source/'bt_supplies.py'))['report']()
    assert supply['overlays']==3 and supply['references']==19
    return {name:(source/name).read_bytes() for name in names}

def return_header(version):
    if version>=46:
        return pen_board()['return_header']()
    return (here.parent/'usb-return02/Return.h').read_bytes()

def pen_archive(out):
    reference=Path(os.environ['T733_RESOLVED_TREE'])
    source=here.parent/'pen'
    folder=out/'pen'
    sp.run([sys.executable,'-B',source/'build_pen.py',reference,folder],check=True)
    archive=folder/'libT733Pen.a'
    assert sp.check_output(['llvm-ar','t',archive],text=True).splitlines()==[
        'W9021.o','T733PenReport.o','T733PenHid.late.o','T733Pen.o']
    return archive

def sensor_archive(out):
    reference=Path(os.environ['T733_RESOLVED_TREE'])
    revision=sp.check_output(['git','-C',root,'rev-parse','HEAD'],text=True).strip()
    root_source=here.parent/'sensors'
    folder=out/'sensors'
    sp.run([sys.executable,'-B',root_source/'build_sensors.py',reference,folder],check=True)
    archive=folder/'libT733AdspInfo.a'
    assert (folder/'SENSORS.rev').read_text().strip()==revision
    assert sp.check_output(['llvm-ar','t',archive],text=True).splitlines()==['AdspSmem.o','AdspObserve.o','AdspImage.o']
    return archive

def adc_archive(out):
    reference=Path(os.environ['T733_RESOLVED_TREE'])
    revision=sp.check_output(['git','-C',root,'rev-parse','HEAD'],text=True).strip()
    source=here.parent/'adc7'
    spmi=root/'device/drivers/NativeQcomSpmi'
    controller=(source/'SPMI.rev').read_text().strip()
    assert sp.check_output(['git','-C',spmi,'rev-parse','HEAD'],text=True).strip()==controller
    assert sp.check_output(['git','-C',root/'device','rev-parse',
                            'HEAD:drivers/NativeQcomSpmi'],text=True).strip()==controller
    folder=out/'adc7'
    sp.run([sys.executable,'-B',source/'build_adc7.py',reference,folder,'--spmi',spmi],check=True)
    archive=folder/'libT733Adc7.a'
    assert (folder/'ADC7.rev').read_text().strip()==revision
    assert (folder/'SPMI.rev').read_text().strip()==controller
    assert sp.check_output(['llvm-ar','t',archive],text=True).splitlines()==['Adc7Observe.o','Adc7Sample.o','Adc7Curve.o']
    return archive

def board_driver(tmp,tree,obj):
    from stock_inputs import stage
    from board import report
    board=report()
    assert board['pas_id']==6 and board['remote_pid']==13 and board['glink_ipcc']==[24,0]
    assert board['smp2p_ipcc']==[24,2] and board['ipcc_base']=='0x408000'
    assert board['resources']['lock_register']=='0x1f43000'
    assert board['resources']['aop_qmp']==['0xc300000','0x400']
    for name,addr,size in [('smem_mem',0x80900000,2<<20),('pil_wpss_mem',0x9ae00000,0x1900000)]:
        region=board['reservations'][name]
        assert (int(region['base'],16),int(region['size'],16))==(addr,size)
    folder=Path(tmp)/'board'
    folder.mkdir()
    stage(here,folder,20)
    record=json.loads((obj/'iokit/DEVELOPMENT/IOPlatformExpert.cpo.json').read_text().strip().rstrip(','))
    record['arguments'].extend(['-DWPSS_VERSION=17','-DT733_ATH_QUERIES'])
    from radio_versions import CURRENT
    if CURRENT>=47:
        record['arguments'].append('-DT733_PEN_SUPPLY')
    if CURRENT>=50:
        record['arguments'].extend(['-DT733_ADSP_INFO','-DT733_BT_INFO'])
    if CURRENT>=85:
        record['arguments'].append('-DT733_AMP_INFO')
    compile_source=runpy.run_path(str(root/'device/scripts/build-battery.py'))['compile_source']
    items=[folder/'stock.o']
    if CURRENT>=71:
        items.append(runpy.run_path(str(here.parent/'sensors/adsp_image.py'))['stage'](folder))
    for name in ('Smem','WpssPeer','WpssLayout','Power','Pas','Outbound','Link','Resources'):
        result=folder/(name+'.o')
        compile_source(record,here/(name+'.cpp'),result,[here,folder,root/'work/wifi-refs/headers/bsd',
                       tree/'.cache/xnu-work/osfmk'],folder)
        items.append(result)
    return items

def archives(out, tag=None):
    from radio_versions import TAG, bridge_name
    BRIDGE=bridge_name(tag or TAG)
    if not __debug__:raise SystemExit('Assertions required')
    tree=Path(os.environ['T733_RESOLVED_TREE'])
    obj=tree/'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837'
    driver=here/'ath11k-host/ath11k.o'
    core=root/'device/build'/BRIDGE/'libT733WifiCore.a'
    sp.run(['sha256sum','--quiet','--strict','--check','SHA256SUMS'],cwd=driver.parent,check=True)
    cfg=runpy.run_path(str(here/'build-ath11k.py'))
    cfg['checked'](here/'ath11k-t733.patch',(driver.parent/'source.patch.sha256').read_text().strip())
    import tempfile,shutil
    boardlib=out/'libWifiBoard.a'
    netlib=out/'libWifiCore.a'
    assert not any(p.exists() or p.is_symlink() for p in (boardlib,netlib))
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        items=board_driver(tmp,tree,obj)+[driver]
        sp.run(['llvm-ar','rcs',boardlib,*items],check=True)
        assert sp.check_output(['llvm-ar','t',boardlib],text=True).splitlines()==[x.name for x in items]
    shutil.copyfile(core,netlib)
    assert netlib.read_bytes()==core.read_bytes()
    return ['-Wl,-force_load,'+str(x) for x in (boardlib,netlib)]

usb_headers=('WlanReservation.h','UsbWlanLate.h','UsbWlanOwners.h','UsbWlanSurvey.h',
             'UsbRouteAudit.h','RouteLayout.h','AthReturn.h','AthDiscovery.h')

def usb_sources(version, tag=None):
    assert version >= 42
    cdc=runpy.run_path(str(here.parent/'usb-return02/usb_source.py'))
    read=cdc['cdc_source']
    debug=cdc['with_return'](read(root/'device','native_usb_debug.c'))
    return debug,read(root/'device','native_usb_log.c').encode()


def archive_flags(out):
    return ['-Wl,-force_load,'+str(out/name) for name in
            ('libWifiBoard.a','libWifiCore.a','pen/libT733Pen.a',
             'sensors/libT733AdspInfo.a','adc7/libT733Adc7.a')]


def assemble(dest):
    """Transform the isolated usb-return02 board. Never write through its links."""
    from reserve_context import assembled_usb,storage,edit
    import tomllib
    dest=dest.resolve()
    assert dest.name=='board' and dest.is_relative_to((root/'device/build').resolve())
    def local(name):
        path=dest/name
        assert path.resolve()==path and not path.is_symlink()
        assert not path.exists() or path.stat().st_nlink==1
        return path
    usb=local('drivers/NativeUsbDebug/native_usb_debug.c')
    ufs=local('drivers/NativeUfs/SmmuTakeover.h')
    from radio_versions import CURRENT
    prepared,ring=usb_sources(CURRENT,dest.parent.name)
    assert usb.read_bytes()==prepared.encode()
    assert local('drivers/NativeUsbDebug/native_usb_log.c').read_bytes()==ring
    assert ufs.read_bytes()==(root/'device/drivers/NativeUfs/SmmuTakeover.h').read_bytes()
    tlmm=dest/'package/T733Tlmm.cpp'
    origin=root/'device/package/T733Tlmm.cpp'
    assert tlmm.is_symlink() and tlmm.samefile(origin) and tlmm.parent.resolve()==tlmm.parent
    conf=local('configs/gts7fewifi_defconfig')
    assert conf.read_bytes()==(root/'device/configs/gts7fewifi_defconfig').read_bytes()
    board=local('board.toml')
    initial=board.read_text()
    from radio_versions import board_options
    assert CURRENT >= 87
    assert initial == (root/'device/board.toml').read_text()
    extra = ['t733-usb-return=1','t733-wlan=1','t733-pen=2','t733-blank-boost=1']
    extra.extend(f'{k}={v}' for k,v in board_options(CURRENT))
    original = tomllib.loads(initial)
    args = original['payload']['kernel_args']
    assert not {a.split('=')[0] for a in args} & {a.split('=')[0] for a in extra}
    result = edit(initial, '\nkernel_args = [\n',
                  '\nkernel_args = [\n  ' + ', '.join(map(json.dumps, extra)) + ',\n')
    # The optional diagnostic kernels inherit all default arguments and can
    # exceed the loader limit. Keep the current kernel and firmware actions.
    original['payload']['extra_entries'] = [
        item for item in original['payload']['extra_entries'] if item['type'] != 'xnu']
    result = ''.join(line for line in result.splitlines(keepends=True)
                     if not line.lstrip().startswith('{ id = "xnu-'))
    original['payload']['kernel_args'] = extra + args
    assert tomllib.loads(result) == original
    libraries=archive_flags(dest.parent)
    result=edit(result,'  "build-boot-log.py --tree .",','  "build-boot-log.py --tree .",\n  "build-t733-port.py",')
    if CURRENT>=50:
        with local('package/T733Adc7Info.h').open('xb') as f:
            f.write((here.parent/'adc7/T733Adc7Info.h').read_bytes())
        for name,content in bt_inputs(dest.parent).items():
            with local('package/'+name).open('xb') as f:f.write(content)
        if CURRENT>=85:
            for name,content in amp_inputs(dest.parent).items():
                with local('package/'+name).open('xb') as f:f.write(content)
    for name in usb_headers:
        with (usb.parent/name).open('xb') as f:f.write((here/name).read_bytes())
    with (ufs.parent/'RouteLayout.h').open('xb') as f:f.write((here/'RouteLayout.h').read_bytes())
    usb.write_text(assembled_usb(usb.read_text()))
    ufs.write_text(storage(ufs.read_text()))
    cable=(here/'CableInputs.inc').read_bytes()
    if CURRENT>=46:
        pen_board()['assemble'](dest,cable)
    else:
        tlmm.unlink()
        with tlmm.open('xb') as f:f.write(origin.read_bytes()+b'\n'+cable)
    key='CONFIG_XNU_EXTRA_LD_ARCHIVES="'
    conf.write_text(edit(conf.read_text(),key,key+' '.join(libraries)+' '))
    board.write_text(result)

def verify(work,build,kernel,symbols):
    if not __debug__:raise SystemExit('Assertions required')
    from reserve_context import assembled_usb,storage
    tree=work/'tree'
    src=tree/'.cache/xnu-work/bsd/dev'
    from radio_versions import CURRENT, bridge_name
    tag=work.parents[2].name
    if tag.startswith('stack-board-'):
        bridge_name(tag)
        version=CURRENT
    else:
        version=int(tag[4:])
    stats=version>=33
    prepared,ring=usb_sources(version,tag)
    assert (src/'native_usb_debug.c').read_bytes()==assembled_usb(prepared,wifi_stats=stats).encode()
    assert (src/'native_usb_log.c').read_bytes()==ring
    for h in usb_headers:
        if h=='AthDiscovery.h' and version<41:
            assert not (src/h).exists()
            continue
        assert (src/h).read_bytes()==(here/h).read_bytes()
    ufs=tree/'drivers/NativeUfs'
    assert (ufs/'SmmuTakeover.h').read_text()==storage((root/'device/drivers/NativeUfs/SmmuTakeover.h').read_text())
    assert (ufs/'RouteLayout.h').read_bytes()==(here/'RouteLayout.h').read_bytes()
    if version<46:
        assert (tree/'kits/gts7fewifi/T733Tlmm.cpp').read_bytes()==(root/'device/package/T733Tlmm.cpp').read_bytes()+b'\n'+(here/'CableInputs.inc').read_bytes()
    vendor=here/'T733XXS9DYF1'
    sp.run(['sha256sum','--strict','--quiet','-c','SHA256SUMS'],cwd=vendor,check=True)
    fw=vendor/'firmware'
    blobs=[(fw/f'wpss.b{i:02d}').read_bytes() for i in range(8)]
    assert kernel.count(b''.join(blobs))==1
    for file in ('regdb.bin','bdwlan.elf','bdwlan.elf1','bdwlan.elf2','bdwlan.elf10'):
        assert kernel.count((fw/'qca6750'/file).read_bytes())==int(file in ('regdb.bin','bdwlan.elf'))
    names={l.split()[-1] for l in symbols.splitlines() if l.split()}
    if version>=59:
        assert {'_t733_battery_client','_csproc_get_platform_binary','_cs_identity_get'} <= names
        assert (tree/'kits/gts7fewifi/T733BatteryStartup.c').read_bytes()==(root/'device/package/T733BatteryStartup.c').read_bytes()
        assert b'T733 power: seq=%u published=%u centic=%d reads=%u/%u tables=%u/%u\n\0' in kernel
        assert b'Temperature\0' in kernel and b'com.apple.thermalmonitord\0' in kernel
    if version>=69:
        assert (b'T733 BTCAP: txbytes=%u extended=%u pages=%x max=%u flags=%x secure=%u '
                b'pairing=%u hostsecure=%u\n\0') in kernel
        assert (b'T733 WIFI control connected=%u busy=%u off=%u failed=%u scanerr=%d leave=%u '
                b'leaveerr=%d on=%u down=%u powerfail=%u powererr=%d\n\0') in kernel
        assert (b'T733 WIFI notices scan=%u join=%u link=%u power=%u posted=%u failed=%u '
                b'error=%d plans=%u\n\0') in kernel
    if version>=68:
        assert '_t733_bt_hci_poll' in names
        assert (b'T733 BTPOLL: polls=%u idle=%u rxwait=%u ctswait=%u maxgap=%u elapsed=%u '
                b'paused=%x scan=%u host=%u stop=%u\n\0') in kernel
    if version>=67:
        assert b'T733 BTCAP: reset=%u scan=%u flow=%u lehost=%u simultaneous=%u\n\0' in kernel
        assert (b'T733 WIFI channels ok=%u failed=%u error=%d count=%u low=%u passive=%u '
                b'get51=%u set51=%u query=%u command=%u\n\0') in kernel
    if version>=66:
        assert (b'T733 WIFI dispatch step=%u unjoined=%u scanning=%u get383=%u set383=%u '
                b'getother=%u setother=%u lastget=%u lastset=%u\n\0') in kernel
        assert b'T733 BTCAP: rc=%d step=%u op=%x sent=%x done=%x skipped=%x available=%x\n\0' in kernel
        assert b'T733 BTCAP: rx=%u groups=%u words=%u event=%x credit=%u status=%u parse=%u\n\0' in kernel
        assert b'T733 BTCAP: hci=%u rev=%x lmp=%u company=%u subver=%x\n\0' in kernel
        assert b'T733 BTCAP: commands=%u features=%u bredr=%u le=%u ssp=%u\n\0' in kernel
        assert b'T733 BTCAP: acl=%u/%u sco=%u/%u le=%u/%u\n\0' in kernel
        assert b'T733 BTCAP: le_features=%u dle=%u phy2=%u coded=%u extadv=%u states=%u\n\0' in kernel
        assert b'T733 BTCAP: tx=%u/%u rx=%u/%u\n\0' in kernel
    if version>=65:
        assert {'_t733_bt_signal','_t733_bt_hci_version','_t733_bt_se7_released'} <= names
        assert (b'T733 BTPWR: rc=%d step=%u serial=%u baseline=%u low=%u on=%u high=%u '
                b'tried=%u down=%u\n\0') in kernel
        assert (b'T733 BTPWR: touched=%x confirmed=%x dropped=%x tagged=%x writes=%u checks=%u '
                b'same=%x nonzero=%x\n\0') in kernel
        assert b'T733 BTPWR: undo=%d failed=%x port=%u released=%u idle=%u pins=%u safe=%u\n\0' in kernel
        assert (b'T733 HCI: rc=%d check=%u setup=%u start=%u step=%u cts=%u tx=%u rx=%u '
                b'parse=%u\n\0') in kernel
        assert b'T733 HCI: groups=%u words=%u discard=%u irq=%x/%x cancel=%x abort=%x\n\0' in kernel
        assert b'T733 HCI: detached=%u restored=%u empty=%u clock=%u gate=%u\n\0' in kernel
        assert b'T733 HCI: product=%x patch=%x rom=%x soc=%x\n\0' in kernel
    if version>=64:
        assert '_t733_bt_reset_low' in names
        assert (b'T733 BTIO: rc=%d step=%u serial=%u baseline=%u low=%u on=%u undo=%d '
                b'failed=%u released=%u idle=%u pins=%u\n\0') in kernel
        assert (b'T733 BTIO: touched=%x confirmed=%x dropped=%x tagged=%x writes=%u checks=%u '
                b'same=%x nonzero=%x\n\0') in kernel
    if version>=63:
        assert (b'T733 FIFO7: rc=%d step=%u tx=%u rx=%u words=%u tail=%u match=%u '
                b'idle=%u restored=%u pins=%u\n\0') in kernel
        assert (b'T733 FIFO7: irq=%x/%x cancel=%x abort=%x changes=%x output=%x '
                b'gating=%x select=%x\n\0') in kernel
    if version>=62:
        assert b'T733 SER7: check=%u hw=%u cfg=%x m=%x n=%x d=%x\n\0' in kernel
        assert b'T733 BTREQ: rc=%d done=%u refs=%u idle=%u flags=%x other=%x\n\0' in kernel
        assert b'T733 BTREQ: mode=%u/%u/%u b1=%u/%u b7=%u/%u b8=%u/%u\n\0' in kernel
    if version>=61:
        assert '_t733_bt_se7_isolated' in names
        assert b'T733 SER7: parent=%u/%u l=%u alpha=%x post=%u\n\0' in kernel
        assert (b'T733 SER7: rc=%d step=%u changed=%x/%x pair=%x/%x verified=%u '
                b'idle=%u restored=%u pins=%u\n\0') in kernel
    if version>=58:
        assert b'T733 UART7: loop=%x tx=%x/%u/%u rx=%x/%u/%u parity=%x/%x rfr=%x gran=%u sel=%x\n\0' in kernel
        assert b'T733 UART7: gsi=%x irq=%x enable=%x/%x pending=%x/%x queued=%u/%u water=%u/%u/%u\n\0' in kernel
        assert b'T733 BTVR: rc=0 io=%u/%u ipa=%u/%u asd=%u/%u\n\0' in kernel
        if version>=60:
            assert b'T733 BTVR: rc=%d completed=%u idle=%u ref=%u\n\0' in kernel
        else:
            assert b'T733 BTVR: rc=%d completed=%u idle=%u\n\0' in kernel
    if version>=57:
        assert '_t733_charger_observe' in names
        assert (tree/'kits/gts7fewifi/T733FuelGauge.h').read_bytes()==(root/'device/package/T733FuelGauge.h').read_bytes()
        assert b'T733 charge: seq=%u rc=%d disabled=%u\n\0' in kernel
        assert (b'T733 charge: seq=%u rc=0 mode=%u q4=%u aicl=%u wdt=%u '
                b'input_ma=%u fast_ma=%u float_mv=%u topoff_ma=%u\n\0') in kernel
    if version>=56:
        assert '_t733_bt_se7_identify' in names
        assert b'T733 UART7: gate rc=%d attempted=1 restored=%u\n\0' in kernel
        assert b'T733 UART7: fw=%x/%x active=%x fifo_off=%u dma=%u tx=%x rx=%x clk=%x/%x\n\0' in kernel
        assert b'T733 BTPM: rc=0 shared=%u/%u/%u io=%x/%u ipa=%x/%u asd=%x/%u\n\0' in kernel
    if version>=55:
        assert '_t733_adc7_cell' in names
        assert b'T733CellTemperatureDeciC\0' in kernel
        assert b'T733 thermal: cell seq=%u rc=%d step=%u shots=%u edges=%u restore=%d quality=%u uv=%u decic=%d\n\0' in kernel
        assert b'T733 battery: cell seq=%u gauge=%u valid=%u confirmed=%u\n\0' in kernel
    if version>=75:
        assert b'T733 ADSP query adsp=%u wpss=%u active=%u\n\0' in kernel
    if version>=87:
        assert b'T733 ADSP afeset bytes=%u readback=%x\n\0' in kernel
        for record in (b'family stage=%u symbols=%x present=%x bytes=%u/%u instances=%u/%u lookup=%x seen=%u',
                       b'bus sel=%u scl=%x pending=%x/%x enable=%x/%x words=%u/%u marks=%u/%u/%u byte=%u'):
            assert b'T733 AMP '+record+b'\n\0' in kernel
    if version>=86:
        assert {'_t733_amp_controller','_t733_amp_isolated'}<=names
        assert b'T733 ADSP aferead v3=%u bytes=%u envelope=%x\n\0' in kernel
        for record in (b'gates rc=%d attempted=1 released=%u restored=%u',
                       b'controller fw=%x/%x active=%x fifo_off=%u dma=%u tx=%x rx=%x clk=%x/%x events=%x irq=%x'):
            assert b'T733 AMP '+record+b'\n\0' in kernel
    if version>=85:
        assert {'_t733_amp_pins','_t733_amp_clock'}<=names
        assert b't733-amp-info\0' in kernel
        for name,content in amp_inputs(work.parents[2]).items():
            assert (tree/'kits/gts7fewifi'/name).read_bytes()==content
        for record in (b'pins stage=%u mapped=%u changed=%x mux=%x out=%x irq=%x owner=%x pull=%x drive=%x valid=%x high=%x latch=%x',
                       b'clock stage=%u mapped=%u changed=%x votes=%x master=%x slave=%x gate=%x rcg=%x cfg=%x m=%x n=%x d=%x'):
            assert b'T733 AMP '+record+b'\n\0' in kernel
    if version>=84:
        for record in (b'audiorx kind=%u rc=%d start=%u end=%u ack=%u reuse=%u got=%u status=%u done=%u',
                       b'audiohdr kind=%u len=%u header=%u version=%u type=%u flags=%u size=%u match=%x reply=%u accepted=%u basic=%u',
                       b'tdm ready=%u fits=%u channels=%u rate=%u bits=%u slots=%u width=%u active=%x internal=%u sync=%u delay=%u'):
            assert b'T733 ADSP '+record+b'\n\0' in kernel
    if version>=83:
        for record in (b'aprheader len=%u header=%u version=%u type=%u flags=%u size=%u match=%x reply=%u',
                       b'domains rc=%d found=%u sent=%u ack=%u start=%u first=%u last=%u packets=%u replies=%u',
                       b'states valid=%x root=%u/%u/%u sensor=%u/%u/%u audio=%u/%u/%u',
                       b'unbind pending=%u resume=%u ack=%u sent=%u done=%u'):
            assert b'T733 ADSP '+record+b'\n\0' in kernel
    if version>=82:
        for record in (b'endpoint kind=%u rc=%d accepted=%u opened=%u offered=%u remote=%u grants=%u denied=%u',
                       b'traffic kind=%u request=%u grant=%u sent=%u ack=%u reuse=%u received=%u',
                       b'disconnect kind=%u closing=%u ack=%u peer=%u reopen=%u',
                       b'avcs rc=%d start=%u end=%u accepted=%u basic=%u status=%u done=%u',
                       b'avs services=%u mask=%x afe=%u asm=%u adm=%u'):
            assert b'T733 ADSP '+record+b'\n\0' in kernel
    if version>=81:
        for record in (b'attrs single=%x sent=%x event=%x match=%x first=%u events=%u count=%u',
                       b'availability known=%x available=%x classified=%x physical=%x'):
            assert b'T733 ADSP '+record+b'\n\0' in kernel
    if version>=80:
        for record in (b'types complete=%x present=%x nul=%x last=%u pending=%u confirm=%u resume=%u',
                       b'matches accel=%u suid=%u timer=%u registry=%u async=%u gyro=%u mag=%u light=%u'):
            assert b'T733 ADSP '+record+b'\n\0' in kernel
    if version>=79:
        for record in (b'lookup rc=%d sent=%u ack=%u start=%u first=%u packets=%u replies=%u fields=%x bound=%u',
                       b'result status=%u error=%u result=%u indications=%u events=%u faults=%u reason=%u',
                       b'suid lists=%u count=%u discovery=%u answered=%u resume=%u ack=%u pending=%u',
                       b'release sent=%u ack=%u busy=%u reuse=%u reopen=%u'):
            assert b'T733 ADSP '+record+b'\n\0' in kernel
    if version>=78:
        for record in (b'route rc=%d step=%u bound=%u polls=%u changes=%u count=%u skipped=%u kicks=%u last=%u peak=%u',
                       b'port accepted=%u opened=%u offered=%u remote=%u request=%u grant=%u grants=%u reject=%u notify=%u',
                       b'hello sent=%u delivered=%u received=%u hello=%u version=%u type=%u length=%u confirm=%u',
                       b'directory announced=%u active=%u duplicates=%u removed=%u missing=%u kinds=%x ssc=%u major=%u',
                       b'close sent=%u ack=%u peer=%u quiet=%u done=%u start=%u elapsed=%u'):
            assert b'T733 ADSP '+record+b'\n\0' in kernel
    if version>=77:
        assert (b'T733 ADSP glink rc=%d polls=%u changing=%u size=%u peak=%u cmd=%u '
                b'version=%u features=%x chosen=%x\n\0') in kernel
        assert (b'T733 ADSP channels sent=%u ack=%u drained=%u kicks=%u tx=%u rx=%u '
                b'opens=%u kinds=%x next=%u\n\0') in kernel
    if version>=76:
        for record in (b'begin op=%u',b'pas op=%u transport=%d rc=%d pending=%u resumes=%u busy=%u',
                       b'image_load step=%u prepared=%u mapped=%u segments=%u copied=%u zero=%u closed=%u',
                       b'peer samples=%u changing=%u bad=%u seen=%x bits=%x rx=%u queued=%u feature=%u restarts=%u',
                       b'timing init=%u load=%u auth=%u faults=%x',
                       b'halt ready=%u ms=%u request=%u ack=%u clear=%u wait=%u kicks=%u',
                       b'session rc=%d sent=%x completed=%x pending=%u released=%u'):
            assert b'T733 ADSP '+record+b'\n\0' in kernel
    if version>=74:
        assert (b'T733 ADSP support calls=%x available=%x queried=%u supported=%u transport=%d '
                b'pending=%u resumes=%u busy=%u\n\0') in kernel
        assert (b'T733 ADSP proxy rc=%d step=%u used=%u undo=%d safe=%u qmp=%u/%u slow=%x '
                b'xo=%x sent=%u/%u clean=%u/%u\n\0') in kernel
        assert (b'T733 ADSP vote up=%x held=%x down=%x restored=%x checks=%x tagged=%x other=%x '
                b'cx=%u/%u mx=%u/%u\n\0') in kernel
    if version>=73:
        assert '_t733_adsp_publish' in names
        assert (b'T733 ADSP edge rc=%u locked=%u committed=%u verified=%u released=%u notified=%u '
                b'bytes=%u published=%u kernels=%u\n\0') in kernel
    if version>=71:
        packed,facts=runpy.run_path(str(here.parent/'sensors/adsp_image.py'))['read_private']()
        assert {'_t733_adsp_layout','_t733_adsp_stock','_t733_adsp_end'} <= names
        assert facts['ordered'] and not facts['entry_offset'] and kernel.count(packed)==1
        assert b'T733 ADSP slot initial=%u prior=%u\n\0' in kernel
        assert (b'T733 ADSP image rc=%u files=%u subpage=%u holes=%u free=%u edge=%u gap=%u '
                b'qmp=%u buffer=%u closed=%u\n\0') in kernel
    if version>=70:
        assert (b'T733 ADSP lpi rc=%d sent=%u done=%u clean=%u idle=%u seen=%x tagged=%x '
                b'other=%x cx=%u/%u mx=%u/%u\n\0') in kernel
    if version>=54:
        assert '_t733_adsp_resources' in names
        assert b'T733 ADSP arc rc=0 lcx=%x/%u/%u/%u lmx=%x/%u/%u/%u\n\0' in kernel
        assert b'T733 thermal: gpio2 checked=%u attempted=%u isolated=%u rc=%d restore=%d\n\0' in kernel
    if version>=53:
        assert {'_t733_irq_unused','_t733_dma_stopped','_t733_bt_se7_clock'} <= names
        assert (b'T733 thermal: pin=%u rc=0 sub=%x mode=%x vin=%x pull=%x in=%x src=%x out=%x '
                b'en=%x irq=%d owner=%u mask=%x latch=%x\n\0') in kernel
        assert b'T733 SE7: stage=%u clock=0 ahb=%x/%x branch=%x cmd=%x cfg=%x m=%x n=%x d=%x\n\0' in kernel
        assert (b'T733 WLAN no_host=%u launch_failed=%u irq_unused=%u pending=%u processor=%u '
                b'armed=%u dma_off=%u\n\0') in kernel
    if version>=52:
        assert {'_t733_adc7_sample','_native_qcom_spmi_irq_register_edges','_native_qcom_spmi_irq_state'} <= names
        assert b'T733 adc7: irq rc=%d stable=%u rt=%x edge=%x high=%x low=%x enable=%x latch=%x access=%x pending=%x\n\0' in kernel
        assert b'T733 adc7: input=%x samples=%u quality=%u uv=%u decic=%d\n\0' in kernel
        assert (b'T733 adc7: batch rc=%d step=%u shots=%u edges=%u irq=%u touched=%u restore=%d '
                b'battery=%u charger=%u\n\0') in kernel
    if version>=51:
        assert b'T733 adc7: pad=%u route=%d cmd=%d ee=%u owner=%u registered=%u read=%u rc=%d enabled=%d\n\0' in kernel
        assert '_t733_dma_empty' in names
        assert b'T733 WLAN inactive=%u pending=%u processor=%u dma_empty=%u\n\0' in kernel
    if version>=50:
        assert (ufs/'RuntimeQueue.h').read_bytes()==(root/'device/drivers/NativeUfs/RuntimeQueue.h').read_bytes()
        for i in range(1,5):
            assert (f'NativeUfs: snapshot=%llu part={i}/4 '.encode()) in kernel
        assert b'NativeUfs: queue-us=' not in kernel
        assert '_t733_tlmm_irq_quiesce' in names
        assert b'T733 touch: shutdown masked=%u released=%u' in kernel
        assert b'T733 battery: shutdown irq=%u masked=%u initialized=%u' in kernel
        assert {'_registerPrioritySleepWakeInterest','_t733_pen_request_stop'}<=names
        assert b'T733 shutdown: registered=%u' in kernel
        assert b'T733 shutdown: event=%u radio=%u pen_quiet=%u' in kernel
        assert '_t733_net_can_send' in names
        assert '_t733_station_snapshot_locked' in names
        assert (b'T733 WIFI probe seq=%llu gen=%llu changed=%u leaving=%u iferr=%d '
                b'checked=%u addrerr=%d local=%u\n\0') in kernel
        assert b'T733 WIFI traffic tx=%llu rx=%llu txfailed=%llu rxfailed=%llu\n\0' in kernel
        assert (b'T733 WIFI reason txdown=%llu txbuf=%llu txother=%llu rxdown=%llu '
                b'rxbuf=%llu rxinvalid=%llu rxother=%llu\n\0') in kernel
        assert (b'T733 WIFI refused discover=%u offer=%u request=%u ack=%u nak=%u '
                b'arpout=%u arpin=%u\n\0') in kernel
        assert (b'T733 WIFI queue txdepth=%u rxdepth=%u txpeak=%u rxpeak=%u '
                b'closed=%llu invalid=%llu full=%llu stale=%llu\n\0') in kernel
        assert (b'T733 CDC: done=%llu pending=%u residual=%llu uncertain=%llu '
                b'skipped=%llu cursor=%llu replays=%llu\n\0') in kernel
        for why in (b'CDC completion length',b'CDC zero progress',b'CDC missing ownership',
                    b'CDC log cursor'):
            assert why+b'\0' in kernel
        assert {'_native_geni_i2c_dump','_t733_display_i2c_dump'}<=names
        assert b'NativeGeniI2c: invalid RX words=%u tail=%u remaining=%lu' in kernel
        assert b'NativeGeniI2c: GPIO stop=%d transfer=%d' in kernel
        assert b'NativeGeniI2c: engine=%llx busy' in kernel
        assert {'_t733_tlmm_fuel_prepare','_t733_tlmm_fuel_drive','_t733_tlmm_fuel_read',
                '_t733_tlmm_fuel_restore','_t733_fuel_gauge_read'}<=names
        assert b'T733 fuel: GPIO host hz=%u timeout-us=%u start=%d restore=%d' in kernel
        assert b'T733 battery: quality sample=%u incomplete=%u missing-power=%u' in kernel
        assert (b'T733 display: blank=%u epoch=%u awake=%u level=%u boost=%u gated=%u result=%d '
                b'applied=%u latch=%u deferred=%u attempts=%u stale=%u\n\0') in kernel
        assert b'T733 display: blank epoch=%u gated=%u requested=%u latch=%u deferred=%u\n\0' in kernel
        for path in ('drivers/NativeGeniI2c/NativeGeniI2c.h',
                     'drivers/NativeQcomSpmi/NativeQcomSpmi.h',
                     'drivers/NativeQcomSpmi/NativeQcomSpmi.cpp',
                     'kits/gts7fewifi/T733Tlmm.h','kits/gts7fewifi/T733WorkerStop.h',
                     'kits/gts7fewifi/T733Battery.cpp','kits/gts7fewifi/BootLog.c',
                     'kits/gts7fewifi/T733FuelGauge.cpp',
                     'kits/gts7fewifi/T733Display/DisplayI2c.cpp'):
            local=path.replace('kits/gts7fewifi/','package/')
            assert (tree/path).read_bytes()==(root/'device'/local).read_bytes()
        assert {'_t733_pen_handoff_ok','_t733_pen_release_pins','_t733_adsp_observe'}<=names
        assert {'_t733_bt_observe','_t733_bt_se7_votes'}<=names
        assert b't733-bt-info\0' in kernel
        assert (b'T733 BT: stage=%u mapped=%u votes=%d mux=%x out=%x irq=%x owner=%x '
                b'valid=%x high=%x latch=%x changed=%x\n\0') in kernel
        for name,content in bt_inputs(work.parents[2]).items():
            assert (tree/'kits/gts7fewifi'/name).read_bytes()==content
        assert {'_t733_adc7_observe','_native_qcom_spmi_route'}<=names
        assert '_t733_touch_hid_release' in names
        assert (tree/'kits/gts7fewifi/T733TouchHid.cpp').read_bytes()==(root/'device/package/T733TouchHid.cpp').read_bytes()
        assert b'T733 touch: HID release reason=%u request=%u before=%u after=%u' in kernel
        assert b'T733 touch: HID lifecycle=%u id=%u touch=%u mask=%x x=' not in kernel
        assert b'T733 touch: frame=%u contacts=%x down=%x up=%x x0=' not in kernel
        assert b'T733 touch: frame result=%d count=%u wire-status=%x irq=%u head=' not in kernel
        assert (tree/'kits/gts7fewifi/T733Adc7Info.h').read_bytes()==(here.parent/'adc7/T733Adc7Info.h').read_bytes()
        for token in (b'T733 BootLog: drain rounds=%u slots=%u idle=%u failed=%u',
                      b'T733 pen: handoff failed idle=',b'T733 pen: pin release failed',
                      b't733-adsp-info\0',b'T733 ADSP meta status=',b't733-adc-info\0',
                      b'T733 adc7: route rc=',b'T733 adc7: observation rc=0'):
            assert token in kernel
    if version>=46:
        pen_board()['verify'](tree,(here/'CableInputs.inc').read_bytes(),kernel,names)
        if version>=47:
            assert {'_t733_pen_waiting','_t733_pen_supply_observed'}<=names
            for token in (b'T733 pen: ldoc13 groups=',b'T733 pen: supply raw=',
                          b'T733 pen: address try='):
                assert token in kernel
        if version>=48:
            assert {'_t733_pen_claim_bus','_t733_pen_safe_to_enable','_t733_pen_quiet'}<=names
            for token in (b'T733 pen: rail active=',b'T733 pen: rail release sent=',
                          b'T733 pen: vote op='):
                assert token in kernel
        assert '_t733_display_blank' in names
        assert b'T733 display: blank boost worker=%u delay-ms=1500' in kernel
        assert b't733-blank-boost\0' in kernel
        for path in ('NativeGeniI2c/NativeGeniI2c.cpp','NativeMobileDisplay/NativeLegacyDisplay.cpp'):
            assert (tree/'drivers'/path).read_bytes()==(root/'device/drivers'/path).read_bytes()
        assert (tree/'kits/gts7fewifi/T733Display/DisplayPower.cpp').read_bytes()==(root/'device/package/T733Display/DisplayPower.cpp').read_bytes()
    required={'_t733_wlan_run','_t733_wlan_runtime_open','_t733_scan_passive','_t733_radio_request',
              '_t733_wlan_take_window','_t733_registry_start','_t733_station_snapshot',
              '_t733_dma_publish','_t733_apple_ioctl','_lx_start','_lx_stop','_wpss_stock','_wpss_regdb',
              '_wpss_bdf','_t733_net_confirm_link','_t733_registry_address','_t733_cable_inputs'}
    required.add('_t733_join_reported' if version>=39 else '_t733_join_local')
    assert required<=names,required-names
    if stats:
        assert {'_t733_wifi_dump_stats','_t733_apple_stats'}<=names
        for token in (b'T733 shadow binding failed', b'T733 WIFI api get=', b'T733 WIFI link joined='):
            assert token in kernel
    if version>=38:
        assert b'T733 WIFI selection attempts=%u stage=%u error=%d' in kernel
        assert '_lx_os_join_channel_allowed' in names
    if version>=39:
        assert b'matched=%u eligible=%u restricted=%u' in kernel
        assert b'T733 WIFI radio channel=%u' in kernel
        assert b'lx: the channel setup failed: %d' in kernel
    if version>=40:
        assert {'_t733_wlan_registry_compat','_t733_apple_client','_t733_registry_status'}<=names
        for token in (b'T733 WIFI bsd up=', b'T733 WIFI registry stack=', b'T733 WIFI failures output=',
                      b'IOCompatibilityProperties\0', b'T733WlanInterface\0', b'T733WlanController\0'):
            assert token in kernel
    if version>=41:
        assert b'NativeAdrenoZap: SCM returned function=%x transport=%lld result=%d resumes=%u busy_retries=%u' in kernel
        assert b'NativeAdrenoZap: SCM begin attempt=' not in kernel
        assert b'__has_include("../../bsd/dev/AthDiscovery.h")' in (src.parents[1]/'iokit/Kernel/IOUserClient.cpp').read_bytes()
    if version>=43:
        assert '_t733_registry_publication_started' in names
        assert b'T733 WIFI config media=%u early=%u active=%u failedget=%u error=%d' in kernel
        assert b'T733 WIFI address association=%u discover=%u offer=%u request=%u ack=%u nak=%u arpout=%u arpin=%u' in kernel
    if version>=44:
        assert '_t733_net_attach' in names
        assert b'error=%d cfgrole=%u mgrrole=%u' in kernel
    if version>=45:
        assert '_lx_os_tx_feedback' in names
        assert b'T733 WIFI feedback missed=%llu expired=%llu acked=%llu unconfirmed=%llu noack=%llu freed=%llu' in kernel
    if version>=34:
        for token in (b'cfgcaps=%u cfgreads=%u', b'com.apple.configd\0', b'com.apple.private.corewifi\0',
                      b'com.apple.wifi.manager\0', b'com.apple.wifi.manager-access\0'):
            assert token in kernel
    assert not names & {'_t733_bank_cycle','_t733_wpss_start','_t733_test_qmi','_t733_dma_dry'}
    for token in (b'T733 WLAN preflight=',b'T733 WLAN state=',b'T733 RETURN draining wifi',b'T733 WLAN drain=',b'WLAN reservation'):
        assert token in kernel
    assert not any(f'T733 WPSS{i:02d} '.encode() in kernel for i in range(1,31))
