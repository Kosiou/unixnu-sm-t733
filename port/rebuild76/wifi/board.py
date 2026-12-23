"""Read-only SM-T733 ICNSS2 resource checks. Run after sourcing env.sh."""
from pathlib import Path
import json
import re
import subprocess
import sys

if not __debug__:
    sys.exit('Assertions required')
root = Path(__file__).resolve().parents[2]
dtb = root / 'uefi/.cache/device-vendor_boot/dtb'
efi = root / 'uefi/Platforms/Samsung/gts7fewifiPkg/Library/MemoryMapLib/MemoryMapLib.c'


def fdt(*args):
    return subprocess.check_output(['fdtget', *args[:2], dtb, *args[2:]], text=True).strip()


def strings(node, prop):
    return fdt('-t', 's', node, prop)


def cells(node, prop):
    return [int(v, 16) for v in fdt('-t', 'x', node, prop).split()]


def symbol(name):
    return strings('/__symbols__', name)


def handle(node):
    ph, = cells(node, 'phandle')
    return ph


def memory_map(text):
    rows = []
    for match in re.finditer(r'^\s*\{"([^"]+)",\s*(0x\w+),\s*(0x\w+),\s*AddMem,\s*\w+,\s*\w+,\s*(\w+),', text, re.M):
        name, start, length, kind = match.groups()
        rows.append((name, int(start, 16), int(length, 16), kind))
    return rows


def reserved(regions, start, length):
    overlap = [(name, base, size, kind) for name, base, size, kind in regions
               if base < start + length and start < base + size]
    assert length > 0 and len(overlap) == 1, overlap
    name, base, size, kind = overlap[0]
    assert kind == 'Reserv' and base <= start and start + length <= base + size, overlap
    return name


def wpss_resources(pil, ipc):
    """Resolve hardware dependencies by phandle, without touching the device."""
    lock, block = symbol('tcsr_mutex'), symbol('tcsr_mutex_block')
    assert strings(lock, 'compatible') == 'qcom,tcsr-mutex'
    provider, number = cells(symbol('smem'), 'hwlocks')
    assert provider == handle(lock) and number == 3
    syscon, offset, stride = cells(lock, 'syscon')
    base, size = cells(block, 'reg')
    assert syscon == handle(block) and stride == 4096
    address = base + offset + number * stride
    assert address + 4 <= base + size and address == 0x1f43000
    assert strings(pil, 'compatible') == 'qcom,pil-tz-generic'
    assert cells(pil, 'qcom,pas-id') == [6]
    assert cells(pil, 'clocks') == [handle(symbol('rpmhcc')), 0]
    assert strings(pil, 'clock-names') == strings(pil, 'qcom,proxy-clock-names') == 'xo'
    assert strings(pil, 'qcom,proxy-reg-names').split() == ['vdd_cx', 'vdd_mx']
    votes = {}
    for rail in ('vdd_cx', 'vdd_mx'):
        node = symbol(rail.upper() + '_LEVEL')
        assert cells(pil, rail + '-supply') == [handle(node)]
        level, load = cells(pil, 'qcom,' + rail + '-uV-uA')
        assert (level, load) == (384, 100000)
        votes[rail] = dict(regulator=strings(node, 'regulator-name'), level=level, load_uA=load)
    aop = symbol('qmp_aop')
    assert cells(pil, 'qcom,signal-aop') == []
    assert cells(pil, 'mboxes') == [handle(aop), 0]
    assert cells(aop, 'mboxes') == [handle(ipc), 0, 0]
    assert cells(pil, 'qcom,smem-states') == [handle(symbol('wpss_smp2p_out')), 0]
    assert strings(symbol('wpss_smp2p_out'), 'qcom,entry-name') == 'master-kernel'
    smp = symbol('wpss_smp2p_out').rsplit('/', 1)[0]
    children = subprocess.check_output(['fdtget', '-l', dtb, smp], text=True).split()
    outbound = []
    for child in children:
        node = smp + '/' + child
        keys = subprocess.check_output(['fdtget', '-p', dtb, node], text=True).split()
        if 'interrupt-controller' not in keys:
            assert cells(node, '#qcom,smem-state-cells') == [1]
            outbound.append(strings(node, 'qcom,entry-name'))
    assert outbound == ['master-kernel', 'wlan']
    return dict(smem_lock=number, lock_register=hex(address), proxy_clock='xo',
                smp2p_outbound=outbound,
                proxy_votes=votes, aop_qmp=[hex(x) for x in cells(aop,'reg')],
                proxy_timeout_ms=cells(pil,'qcom,proxy-timeout-ms')[0])


def wlan_supplies(wlan):
    rails = {}
    for name, supply, resource in [('S1B','vdd-1.8-xo','smpb1'),
                                   ('S7B','vdd-cx-mx','smpb7'),
                                   ('S8B','vdd-1.3-rfa','smpb8')]:
        node = symbol(name)
        assert [handle(node)] == cells(wlan, supply+'-supply')
        parent = node.rsplit('/',1)[0]
        assert strings(parent, 'qcom,resource-name') == resource
        assert strings(parent, 'compatible') == 'qcom,rpmh-vrm-regulator'
        low, high, load, delay, unvote = cells(wlan,'qcom,'+supply+'-config')
        initial, = cells(node,'qcom,init-voltage')
        assert cells(node,'regulator-min-microvolt')[0] <= low <= initial <= high
        assert high <= cells(node,'regulator-max-microvolt')[0] and unvote in (0,1)
        rails[supply] = dict(resource=resource, name=strings(node, 'regulator-name'),
                             min_uv=low, max_uv=high, initial_uv=initial,
                             load_ua=load, delay_us=delay, need_unvote=unvote)
    return rails


def wlan_bus(wlan, smmu, sid, mask, registers, interrupts, msa):
    # SM-T733 only. Match the stock ICNSS2 geometry before planning any mappings.
    assert strings(wlan, 'qcom,cmd_db_name') == 'smpb7'
    assert cells(wlan, 'dma-coherent') == [] and cells(smmu, 'dma-coherent') == []
    assert cells(smmu, 'qcom,skip-init') == [] and cells(smmu, 'qcom,use-3-lvl-tables') == []
    assert strings(wlan, 'qcom,iommu-dma') == 'fastmap'
    assert (sid, mask) == (0x1c00, 1)
    pool, size = cells(wlan, 'qcom,iommu-dma-addr-pool')
    ipa, length = registers['smmu_iova_ipa']
    assert (pool, size, ipa, length) == (0xa0000000, 0x10000000, 0xb0000000, 0x10000)
    assert pool + size == ipa and ipa + length <= 1 << 32
    assert cells(wlan, 'qcom,iommu-geometry') == [pool, size + length]
    assert (int(msa['base'],16),int(msa['size'],16)) == (0x80c00000,0xc00000)
    assert registers['msi_addr'] == [0x17a10040, 0]
    assert registers['tcs_cmd'] == [0xb2e5510, 0x5c0]
    # icnss2/main.c adds 32 to the first SPI. CE and DP use 28 of 32 entries.
    msi = [i+32 for i in interrupts]
    assert msi == list(range(800,832))
    return dict(msi_data=dict(ce=msi[:10],dp=msi[10:28],unused=msi[28:]),
                geometry=[hex(pool),hex(size+length)], coherent=True, cpr_resource='smpb7')


def report():
    table = memory_map(efi.read_text())
    db = symbol('cmd_db')
    assert strings(db,'compatible') == 'qcom,cmd-db' and cells(db,'no-map') == []
    assert cells(db,'reg') == [0,0x80860000,0,0x20000]
    assert reserved(table,0x80860000,0x20000) == 'AOP CMD DB'
    assert strings(symbol('rpmhcc'),'compatible') == 'qcom,yupik-rpmh-clk'
    for label, name in [('VDD_CX_LEVEL','cx.lvl'),('VDD_MX_LEVEL','mx.lvl')]:
        assert strings(symbol(label).rsplit('/',1)[0],'qcom,resource-name') == name
    assert cells(symbol('ipcc_mproc'),'reg') == [0x408000,4096]
    drv = symbol('rpmhcc').rsplit('/',1)[0]
    assert cells(drv,'qcom,drv-id') == [2] and strings(drv,'reg-names').split()[2] == 'drv-2'
    assert cells(drv,'reg')[4:6] == [0x18220000,0x10000]
    assert cells(drv,'qcom,tcs-offset') == [0xd00]
    assert cells(drv,'qcom,tcs-config')[:2] == [2,2]
    assert cells(symbol('qmp_aop'),'reg') == [0xc300000,0x400]
    wlan, pil, ipc, smmu, glink = map(symbol, ['icnss2', 'pil_wpss', 'ipcc_mproc', 'apps_smmu', 'glink_wpss'])
    smp = symbol('wpss_smp2p_out').rsplit('/', 1)[0]
    assert strings(wlan, 'compatible') == 'qcom,wcn6750'
    assert strings(pil, 'qcom,firmware-name') == 'wpss'
    reservations = {}
    for owner, prop, label in [(pil, 'memory-region', 'pil_wpss_mem'),
                               (wlan, 'qcom,wlan-msa-fixed-region', 'wlan_fw_mem'),
                               (symbol('smem'), 'memory-region', 'smem_mem')]:
        node = symbol(label)
        assert cells(owner, prop) == [handle(node)]
        assert cells(node, 'no-map') == []
        ah, address, sh, size = cells(node, 'reg')
        assert ah == sh == 0
        reservations[label] = dict(base=hex(address), size=hex(size), uefi=reserved(table, address, size))
    peer = cells(smp, 'qcom,remote-pid')
    assert peer == cells(glink, 'qcom,remote-pid') == [13]
    assert strings(glink, 'transport') == 'smem'
    assert strings(glink + '/qcom,wpss_qrtr', 'qcom,glink-channels') == 'IPCRTR'
    for node in [smp, glink]:
        assert cells(node, 'interrupt-parent') == [handle(ipc)]
        assert cells(node, 'mboxes') == [handle(ipc)] + cells(node, 'interrupts')[:2]
    assert cells(smp, 'qcom,local-pid') == [0] and cells(smp, 'qcom,smem') == [617, 616]
    kernel = symbol('wpss_smp2p_in')
    incoming = symbol('smp2p_wlan_1_in')
    assert strings(kernel, 'qcom,entry-name') == 'slave-kernel'
    assert strings(incoming, 'qcom,entry-name') == 'wlan'
    pins = cells(pil, 'interrupts-extended')[4:]
    assert pins[::3] == [handle(kernel)] * 5 and pins[1::3] == [0, 2, 1, 3, 7]
    assert strings(pil, 'interrupt-names').split()[1:] == [
        'qcom,err-fatal', 'qcom,proxy-unvote', 'qcom,err-ready', 'qcom,stop-ack', 'qcom,shutdown-ack']
    faults = wlan + '/qcom,smp2p_map_wlan_1_in'
    assert cells(faults, 'interrupts-extended') == [handle(incoming), 0, 0, handle(incoming), 1, 0]
    iommu, sid, mask = cells(wlan, 'iommus')
    assert iommu == handle(smmu)
    spi = cells(wlan, 'interrupts')
    assert len(spi) == 96 and spi[::3] == [0]*32 and spi[2::3] == [1]*32
    assert spi[1::3] == list(range(768, 800))
    names = strings(wlan, 'reg-names').split()
    reg = cells(wlan, 'reg')
    assert len(reg) == 2*len(names)
    registers = {name:reg[2*i:2*i+2] for i,name in enumerate(names)}
    bus = wlan_bus(wlan, smmu, sid, mask, registers, spi[1::3], reservations['wlan_fw_mem'])
    return dict(bus=bus, reservations=reservations, resources=wpss_resources(pil, ipc),
                wlan_supplies=wlan_supplies(wlan),
                firmware=strings(pil, 'qcom,firmware-name'),
                pas_id=cells(pil, 'qcom,pas-id')[0], remote_pid=peer[0],
                smp2p_items=cells(smp, 'qcom,smem'), ipcc_base=hex(cells(ipc, 'reg')[0]),
                smp2p_ipcc=cells(smp, 'mboxes')[1:], glink_ipcc=cells(glink, 'mboxes')[1:],
                smmu_base=hex(cells(smmu, 'reg')[0]), stream_id=hex(sid), stream_mask=hex(mask),
                dma_pool=[hex(v) for v in cells(wlan, 'qcom,iommu-dma-addr-pool')],
                regs={name: [hex(v) for v in reg[2*i:2*i+2]] for i, name in enumerate(names)},
                spi_first=spi[1], spi_last=spi[-2], spi_count=len(spi)//3)


if __name__ == '__main__':
    print(json.dumps(report(), indent=2))
