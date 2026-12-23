"""Resolve factory WCN6750 Bluetooth wiring without opening a device."""
from pathlib import Path
import json
import runpy
import subprocess

ROOT = Path(__file__).resolve().parents[2]
Tree = runpy.run_path(str(ROOT / 'rebuild76/sensors/sensor_board.py'))['Tree']


def uart_resources(dt):
    sym, ph, expect = dt.symbol, dt.link, dt.expect
    uart = sym('qupv3_se7_4uart')
    dt.enabled(uart)
    expect('/aliases', 'hsuart0', uart)
    expect('/aliases', 'serial0', sym('qupv3_se5_2uart'))
    expect(uart, 'compatible', 'qcom,msm-geni-serial-hs')
    expect(uart, 'reg', [0x99c000, 0x4000])
    expect(uart, 'qcom,wrapper-core', [ph(sym('qupv3_0'))])
    expect(uart, 'clock-names', 'se-clk m-ahb s-ahb')
    gcc = ph(sym('gcc'))
    expect(uart, 'clocks', [gcc, 82, gcc, 102, gcc, 103])
    expect(uart, 'interrupts-extended', [ph(sym('intc')), 0, 608, 4, ph(sym('tlmm')), 31, 4])
    expect(uart, 'qcom,wakeup-byte', [0xfd])
    expect(uart, 'pinctrl-names', 'default active sleep shutdown')
    pin_groups = []
    for name, pins, bias in [('default_cts', 'gpio28', 'disable'),
                             ('default_rtsrx', 'gpio29 gpio31', 'pull-down'),
                             ('default_tx', 'gpio30', 'pull-up'),
                             ('ctsrx', 'gpio28 gpio31', 'disable'),
                             ('rts', 'gpio29', 'pull-down'),
                             ('tx', 'gpio30', 'pull-up')]:
        node = sym('qupv3_se7_' + name)
        pin_groups.append(ph(node))
        expect(node + '/mux', 'function', 'gpio' if name.startswith('default') else 'qup07')
        for part in ('mux', 'config'):
            expect(node + '/' + part, 'pins', pins)
        expect(node + '/config', 'drive-strength', [2])
        expect(node + '/config', 'bias-' + bias, [])
    for index in range(4):
        expect(uart, f'pinctrl-{index}', pin_groups[:3] if index in (0, 3) else pin_groups[3:])
    return dict(node=uart, alias='hsuart0', base='0x99c000', length='0x4000',
                pins=dict(cts=28, rts=29, tx=30, rx=31), spi=608, intid=640,
                wake_gpio=31, wake_byte='0xfd', gcc=[82, 102, 103])


def board(path):
    dt = Tree(path)
    sym, ph, expect = dt.symbol, dt.link, dt.expect
    bt, wlan = sym('bluetooth'), '/soc/qcom,wcn6750'
    dt.enabled(bt)
    dt.enabled(wlan)
    expect(bt, 'compatible', 'qcom,wcn6750-bt')
    expect(wlan, 'compatible', 'qcom,wcn6750')
    gpios = {'bt-reset': 85, 'bt-sw-ctrl': 86, 'wl-reset': 84}
    for name, pin in gpios.items():
        expect(bt, f'qcom,{name}-gpio', [ph(sym('tlmm')), pin, 0])
    props = set(subprocess.check_output(['fdtget', '-p', path, bt], text=True).split())
    if ({key for key in props if key.endswith(('-gpio', '-gpios'))} !=
            {f'qcom,{line}-gpio' for line in gpios} or
            {'clocks', 'clock-names', 'reg', 'reg-names', 'qcom,tcs_offset_ipa'} & props):
        raise ValueError('Unaccounted power control')
    default = sym('bt_en_sleep')
    expect(bt, 'pinctrl-names', 'default')
    expect(bt, 'pinctrl-0', [ph(default)])
    expect(default + '/mux', 'pins', 'gpio85')
    expect(default + '/mux', 'function', 'gpio')
    expect(default + '/config', 'pins', 'gpio85')
    expect(default + '/config', 'drive-strength', [2])
    expect(default + '/config', 'output-low', [])
    expect(default + '/config', 'bias-pull-down', [])
    rails = {}
    supplies = set()
    for label, resource, uses, wifi, lo, hi in (
            ('L19B', 'ldob19', ['io'], None, 1800000, 2000000),
            ('S7B', 'smpb7', ['aon', 'dig', 'rfacmn', 'rfa-0p8'], 'vdd-cx-mx', 824000, 1120000),
            ('S1B', 'smpb1', ['rfa1'], 'vdd-1.8-xo', 1872000, 2040000),
            ('S8B', 'smpb8', ['rfa2'], 'vdd-1.3-rfa', 1256000, 1500000),
            ('S1C', 'smpc1', ['ipa-2p2'], None, 2200000, 2210000),
            ('L11C', 'ldoc11', ['asd'], None, 2800000, 3544000)):
        node = sym(label)
        expect(node.rsplit('/', 1)[0], 'qcom,resource-name', resource)
        minimum, = dt.get(node, 'regulator-min-microvolt')
        maximum, = dt.get(node, 'regulator-max-microvolt')
        if not minimum <= lo <= hi <= maximum:
            raise ValueError(f'Out of range {label}')
        for use in uses:
            expect(bt, f'qcom,bt-vdd-{use}-supply', [ph(node)])
            expect(bt, f'qcom,bt-vdd-{use}-config', [lo, hi, 0, 1])
            supplies.update(f'qcom,bt-vdd-{use}-{suffix}' for suffix in ('supply', 'config'))
        if wifi:
            expect(wlan, wifi + '-supply', [ph(node)])
            expect(wlan, 'qcom,' + wifi + '-config', [lo, hi, 0, 0, int(label == 'S7B')])
        rails[resource] = dict(bluetooth=uses, wifi=wifi, min_uv=lo, max_uv=hi, retention=True)
    if {key for key in props if key.startswith('qcom,bt-vdd-') or key.endswith('-supply')} != supplies:
        raise ValueError('Unrecognized WCN6750 Bluetooth supply or voltage')
    return dict(gpios=gpios, uart=uart_resources(dt), rails=rails, hci_transport_verified=False)


def report():
    boards = [board(ROOT / f'work/pen-refs/board{i}.dtb') for i in range(3)]
    if any(b != boards[0] for b in boards[1:]):
        raise ValueError('Bluetooth resources differ across stock board revisions')
    return dict(overlays=len(boards), **boards[0])


if __name__ == '__main__':
    print(json.dumps(report(), indent=2))
