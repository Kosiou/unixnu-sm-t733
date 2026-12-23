"""Read the SM-T733 stock sensor registry, ADSP transport and UEFI reservations.

Run from the workspace after sourcing env.sh. No device access or firmware selection.
"""
import json
from pathlib import Path
import runpy
import subprocess

ROOT = Path(__file__).resolve().parents[2]
REGISTRY = ROOT / 'work/sensor-refs/vendor/etc/sensors'
MAP = runpy.run_path(str(ROOT / 'rebuild76/wifi/board.py'))


class Tree:
    def __init__(self, path):
        self.path = path

    def get(self, node, prop, kind='x'):
        raw = subprocess.check_output(['fdtget', '-t', kind, self.path, node, prop],
                                      text=True).strip()
        return raw if kind == 's' else [int(v, 16) for v in raw.split()]

    def expect(self, node, prop, value):
        data = self.get(node, prop, 's' if isinstance(value, str) else 'x')
        if data != value:
            raise ValueError(f'{self.path.name} {node} {prop} unexpected {data!r}')
        return data

    def symbol(self, name):
        return self.get('/__symbols__', name, 's')

    def link(self, node):
        handle, = self.get(node, 'phandle')
        if handle in (0, 0xffffffff):
            raise ValueError(f'invalid phandle at {node}')
        return handle

    def enabled(self, node):
        props = subprocess.check_output(['fdtget', '-p', self.path, node], text=True).split()
        if 'status' in props and self.get(node, 'status', 's') not in ('ok', 'okay'):
            raise ValueError(f'{self.path.name} {node} disabled')


def board(path, regions):
    dt = Tree(path)
    expect, sym, ph = dt.expect, dt.symbol, dt.link
    expect('/', 'compatible', 'qcom,yupik')
    ids = expect('/', 'qcom,msm-id', [475, 65536, 515, 65536])[::2]
    for node, cells in [('/reserved-memory', 2), ('/soc', 1)]:
        for prop in ('#address-cells', '#size-cells'):
            expect(node, prop, [cells])
        expect(node, 'ranges', [] if node == '/reserved-memory' else [0, 0, 0, 0xffffffff])

    smem, pil = sym('smem'), '/soc/qcom,lpass@3700000'
    clk, ipc, aop = sym('rpmhcc'), sym('ipcc_mproc'), sym('qmp_aop')
    loader, variant = sym('adsp_loader'), sym('adsp_variant')
    inbound, outbound = sym('adsp_smp2p_in'), sym('adsp_smp2p_out')
    smp, glink = inbound.rsplit('/', 1)[0], sym('glink_adsp')
    fastrpc = '/soc/qcom,msm_fastrpc'
    qrtr = glink + '/qcom,adsp_qrtr'
    for node in (smem, pil, clk, ipc, aop, loader, smp, glink, inbound,
                 outbound, fastrpc, qrtr):
        dt.enabled(node)

    banks = {}
    for consumer, label, base, size, reserved in (
            (smem, 'smem_mem', 0x80900000, 0x200000, 'SMEM'),
            (pil, 'pil_adsp_mem', 0x84700000, 0x4800000, 'PIL Reserved')):
        node = sym(label)
        expect(consumer, 'memory-region', [ph(node)])
        expect(node, 'no-map', [])
        # The unit address of the ADSP node does not reflect this board's reg.
        expect(node, 'reg', [0, base, 0, size])
        if MAP['reserved'](regions, base, size) != reserved:
            raise ValueError(f'{label} outside expected UEFI reservation')
        banks[label] = dict(node=node, base=hex(base), length=hex(size),
                            limit_exclusive=hex(base + size), uefi=reserved)
    expect(smem, 'compatible', 'qcom,smem')
    expect(smem, 'hwlocks', [ph(sym('tcsr_mutex')), 3])
    expect(sym('tcsr_mutex'), 'compatible', 'qcom,tcsr-mutex')
    expect(sym('tcsr_mutex'), 'syscon', [ph(sym('tcsr_mutex_block')), 0, 4096])
    expect(sym('tcsr_mutex_block'), 'reg', [0x1f40000, 0x20000])
    expect(ipc, 'compatible', 'qcom,ipcc')
    expect(ipc, 'reg', [0x408000, 0x1000])
    expect(ipc, '#mbox-cells', [2])
    expect(ipc, '#interrupt-cells', [3])
    expect(smp, 'compatible', 'qcom,smp2p')
    expect(smp, 'qcom,local-pid', [0])
    items = expect(smp, 'qcom,smem', [443, 429])
    for node, signal in [(smp, 2), (glink, 0)]:
        expect(node, 'qcom,remote-pid', [2])
        expect(node, 'mboxes', [ph(ipc), 3, signal])
        expect(node, 'interrupt-parent', [ph(ipc)])
        expect(node, 'interrupts', [3, signal, 1])
    for node, name in ((inbound, 'slave-kernel'), (outbound, 'master-kernel')):
        if node.rsplit('/', 1)[0] != smp:
            raise ValueError(f'{node} is on another SMP2P edge')
        expect(node, 'qcom,entry-name', name)
    expect(inbound, 'interrupt-controller', [])
    expect(inbound, '#interrupt-cells', [2])
    expect(outbound, '#qcom,smem-state-cells', [1])
    sleep, wake = smp + '/sleepstate-out', smp + '/qcom,sleepstate-in'
    power = '/soc/qcom,smp2p_sleepstate'
    for node in (sleep, wake, power):
        dt.enabled(node)
    expect(sleep, 'qcom,entry-name', 'sleepstate')
    expect(sleep, '#qcom,smem-state-cells', [1])
    expect(wake, 'qcom,entry-name', 'sleepstate_see')
    expect(wake, '#interrupt-cells', [2])
    expect(power, 'compatible', 'qcom,smp2p-sleepstate')
    expect(power, 'qcom,smem-states', [ph(sleep), 0])
    expect(power, 'interrupt-parent', [ph(wake)])
    expect(power, 'interrupts', [0, 0])
    expect(glink, 'transport', 'smem')
    expect(glink, 'label', 'adsp')
    expect(glink, 'qcom,glink-label', 'lpass')
    expect(qrtr, 'qcom,glink-channels', 'IPCRTR')
    intents = expect(qrtr, 'qcom,intents', [2048, 5, 8192, 3, 17408, 2])
    expect(fastrpc, 'compatible', 'qcom,msm-fastrpc-compute')
    expect(fastrpc, 'qcom,fastrpc-adsp-sensors-pdr', [])

    expect(pil, 'compatible', 'qcom,pil-tz-generic')
    expect(pil, 'reg', [0x3700000, 0x100])
    expect(pil, 'qcom,pas-id', [1])
    expect(pil, 'qcom,smem-id', [423])
    expect(pil, 'qcom,ssctl-instance-id', [20])
    expect(pil, 'qcom,smem-states', [ph(outbound), 0])
    expect(pil, 'qcom,smem-state-names', 'qcom,force-stop')
    expect(pil, 'interrupt-names', 'qcom,wdog qcom,err-fatal qcom,proxy-unvote '
           'qcom,err-ready qcom,stop-ack qcom,shutdown-ack')
    bits = [0, 2, 1, 3, 7]
    expect(pil, 'interrupts-extended', [ph(sym('pdc')), 6, 4] +
           [cell for bit in bits for cell in (ph(inbound), bit, 0)])
    expect(pil, 'qcom,signal-aop', [])
    expect(pil, 'mboxes', [ph(aop), 0])
    expect(pil, 'mbox-names', 'adsp-pil')
    expect(pil, 'qcom,sysmon-id', [1])
    props = subprocess.check_output(['fdtget', '-p', path, pil], text=True).split()
    if set(props) & {'qcom,pil-no-auth', 'qcom,keep-proxy-regs-on', 'qcom,active-reg-names',
                     'qcom,active-clock-names', 'qcom,subsys-vmid', 'interconnects'}:
        raise ValueError('unexpected ADSP resource requirements')
    expect(aop, 'mboxes', [ph(ipc), 0, 0])
    expect(aop, 'compatible', 'qcom,qmp-mbox')
    expect(aop, 'reg', [0xc300000, 0x400])
    expect(aop, 'mbox-desc-offset', [0])
    expect(clk, 'compatible', 'qcom,yupik-rpmh-clk')
    expect(clk, '#clock-cells', [1])
    expect(pil, 'clocks', [ph(clk), 0])
    expect(pil, 'clock-names', 'xo')
    expect(pil, 'qcom,proxy-clock-names', 'xo')
    expect(pil, 'qcom,proxy-reg-names', 'vdd_cx vdd_mx')
    proxy = {}
    for rail in ('vdd_cx', 'vdd_mx'):
        reg = sym('VDD_LPI_' + rail[-2:].upper() + '_LEVEL')
        expect(pil, rail + '-supply', [ph(reg)])
        expect(reg, 'qcom,set', [3])
        resource = expect(reg.rsplit('/', 1)[0], 'qcom,resource-name', 'l' + rail[-2:] + '.lvl')
        level, load = expect(pil, 'qcom,' + rail + '-uV-uA', [384, 0])
        proxy[resource] = dict(level=level, load_uA=load)
    expect(pil, 'qcom,proxy-timeout-ms', [10000])
    expect(pil, 'qcom,firmware-name', 'adsp')
    expect(loader, 'compatible', 'qcom,adsp-loader')
    expect(loader, 'nvmem-cell-names', 'adsp_variant')
    expect(loader, 'nvmem-cells', [ph(variant)])
    expect(variant, 'reg', [0x6022, 1])
    expect(variant, 'bits', [2, 4])
    expect(loader, 'adsp-fw-bit-values', [4])
    expect(loader, 'adsp-fw-names', 'adsp2')
    return dict(soc_ids=ids, reservations=banks, pid=2, pas=1, proxy=proxy,
                firmware=dict(default='adsp', variant_4='adsp2', selected=None),
                smp2p=dict(inbound=items[0], outbound=items[1], ipcc=[3, 2],
                           fatal=0, ready=1, unvote=2, stop_ack=3, shutdown_ack=7),
                glink=dict(ipcc=[3, 0], channel='IPCRTR',
                           intents=list(zip(intents[::2], intents[1::2]))),
                adsp_sensor_pdr=True)


def sensors(ids):
    if 'sensors.ssc.so' not in (REGISTRY / 'hals.conf').read_text().splitlines():
        raise ValueError('SSC HAL not listed')
    result = {}
    for file, name, bus, instance, address, speeds in [
            ('lsm6dso_0', 'lsm6dso_0', 3, 1, 0x6b, (400, 12500)),
            ('ak991x_0', 'ak0991x_0', 0, 3, 0x0c, (400, 400)),
            ('veml3235_0', 'veml3235_0', 0, 3, 0x10, (400, 400)),
            ('veml3235_1', 'veml3235_1', 0, 2, 0x10, (400, 400))]:
        obj = json.loads((REGISTRY / 'config' / f'kodiak_{file}.json').read_bytes())
        matched_ids = sorted(set(ids).intersection(map(int, obj['config']['soc_id'])))
        if not matched_ids:
            raise ValueError(f'{name} does not list a board SoC')
        info = obj[name + '_platform']
        expected = dict(bus_type=bus, bus_instance=instance, slave_config=address,
                        min_bus_speed_khz=speeds[0], max_bus_speed_khz=speeds[1],
                        vddio_rail='/pmic/client/sensor_vddio')
        if name == 'lsm6dso_0':
            expected.update(i3c_address=10, dri_irq_num=103, irq_is_chip_pin=1,
                            min_odr=20, max_odr=833)
        if name.startswith('veml'):
            expected.update(vdd_rail='/pmic/client/sensor_vdd')
        for key, value in expected.items():
            encoded = info['.config'][key]
            kind = 'int' if isinstance(value, int) else 'str'
            if encoded['type'] != kind or encoded['data'] != str(value):
                raise ValueError(f'{name} unexpected {key}')
        if name == 'lsm6dso_0':
            axes = [info['.orient'][axis]['data'] for axis in 'xyz']
            if axes != ['-y', '+x', '+z']:
                raise ValueError('unrecognized IMU mounting')
            expected['orientation'] = axes
        result[name] = dict(compatible_soc_ids=matched_ids, **expected)
    return result


def report():
    regions = MAP['memory_map'](MAP['efi'].read_text())
    records = [board(ROOT / f'work/pen-refs/board{i}.dtb', regions) for i in range(3)]
    if any(other != records[0] for other in records[1:]):
        raise ValueError('inconsistent sensor resources across overlays')
    return dict(overlays=len(records), adsp=records[0], registry=sensors(records[0]['soc_ids']))


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Assertions required for UEFI reservation checks')
    print(json.dumps(report(), indent=2))
