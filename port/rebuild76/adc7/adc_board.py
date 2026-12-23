"""Resolve the three SM-T733 battery monitor paths and generate local conversion tables."""
import json
from pathlib import Path
import runpy
import subprocess

ROOT = Path(__file__).resolve().parents[2]
Tree = runpy.run_path(str(ROOT / 'rebuild76/sensors/sensor_board.py'))['Tree']
BUS = '/soc/qcom,spmi@c440000'
PMK = BUS + '/qcom,pmk8350@0'
PM7 = BUS + '/qcom,pm7325@1'
ADC = PMK + '/vadc@3100'
GPIO = PM7 + '/pinctrl@8800'
BAT = '/samsung_mobile_device/battery'
# Reference values for interpreting inherited settings only. These constants
# are checked against each local overlay and never emitted to the driver.
CHARGE = {
    'max_input_current': [3000], 'max_charging_current': [3200],
    'chg_float_voltage': [4380], 'high_temp_float': [4150], 'low_temp_float': [4380],
    'full_condition_vcell': [4250], 'full_condition_soc': [93],
    'chg_high_temp_recovery': [570], 'chg_high_temp': [650],
    'wire_cool3_current': [900], 'wire_cool2_current': [2700],
    'wire_cool1_current': [3200], 'wire_warm_current': [3200],
    'wire_cold_cool3_thresh': [0], 'wire_cool3_cool2_thresh': [50],
    'wire_cool2_cool1_thresh': [150], 'wire_cool1_normal_thresh': [150],
    'wire_normal_warm_thresh': [420], 'wire_warm_overheat_thresh': [500],
    'polling_time': [10, 30, 30, 30, 3600],
}
# Keep ADC selectors and pinctrl references separate. Their numbers differ on this board.
CHANNELS = (('battery', 'bat_thm', '', 0x14b, 3),
            ('charger', 'chg_thm', 'chg_', 0x14a, 2),
            ('blkt', 'blkt_thm', 'blkt_', 0x14c, 4))


def board(path):
    dt = Tree(path)
    check, ref = dt.expect, dt.link
    for p in (BUS, PMK, PM7, ADC, GPIO, BAT):
        dt.enabled(p)
    check(BUS, 'compatible', 'qcom,spmi-pmic-arb')
    check(BUS, 'reg-names', 'core chnls obsrvr intr cnfg')
    check(BUS, 'reg', [0xc440000, 0x1100, 0xc600000, 0x2000000, 0xe600000,
                       0x100000, 0xe700000, 0xa0000, 0xc40a000, 0x26000])
    check(BUS, 'qcom,ee', [0])
    for sid, node in enumerate((PMK, PM7)):
        check(node, 'compatible', 'qcom,spmi-pmic')
        check(node, 'reg', [sid, 0])
    for name, node in [('pmk8350_vadc', ADC), ('pm7325_gpios', GPIO), ('sec_battery', BAT)]:
        check('/__symbols__', name, node)
    check(ADC, 'compatible', 'qcom,spmi-adc7')
    check(ADC, 'reg', [0x3100])
    check(ADC, '#io-channel-cells', [1])
    check(ADC, 'interrupt-names', 'eoc-int-en-set')
    check(ADC, 'interrupts', [0, 0x31, 0, 1])
    check(GPIO, 'compatible', 'qcom,pm7325-gpio')
    check(GPIO, 'reg', [0x8800])
    children = subprocess.check_output(['fdtget', '-l', path, GPIO], text=True).split()
    if sorted(children) != ['bat_thm', 'blkt_thm', 'chg_thm', 'key_vol_up']:
        raise ValueError('Unrecognized PM7325 GPIO consumer')
    # The build only permits temporary high impedance on the normal input
    # explicitly bound to adc-chg-temp by the battery node below.
    target = GPIO + '/chg_thm/chg_thm_default'
    keys = subprocess.check_output(['fdtget', '-p', path, target], text=True).split()
    if sorted(keys) != ['bias-high-impedance', 'function', 'phandle', 'pins']:
        raise ValueError('Unrecognized PM7325 GPIO2 configuration')
    check(BAT, 'compatible', 'samsung,sec-battery')
    check(BAT, 'pinctrl-names', 'default')
    check(BAT, 'battery,adc_check_count', [5])
    check(BAT, 'battery,temp_adc_type', [1])
    for prop, values in CHARGE.items():
        check(BAT, 'battery,' + prop, values)
    # Two trailing placeholders have no corresponding io-channel cells.
    names = bytes(dt.get(BAT, 'io-channel-names', 'bx'))
    if names != b'adc-temp\0adc-chg-temp\0adc-blkt-temp\0n/a\0n/a\0':
        raise ValueError('Unexpected battery IIO channel list')
    channels, pins, result = [], [], {}
    for owner, label, prefix, code, pin in CHANNELS:
        node = ADC + '/' + label
        pin_node = GPIO + '/' + label + '/' + label + '_default'
        dt.enabled(node)
        check('/__symbols__', label + '_default', pin_node)
        channels += [ref(ADC), code]
        pins.append(ref(pin_node))
        check(pin_node, 'function', 'normal')
        check(pin_node, 'pins', f'gpio{pin}')
        check(pin_node, 'bias-high-impedance', [])
        check(node, 'label', label)
        check(node, 'reg', [code])
        check(node, 'qcom,hw-settle-time', [200])
        check(node, 'qcom,pre-scaling', [1, 1])
        check(node, 'qcom,ratiometric', [])
        check(node, 'qcom,scale-fn-type', [5])
        props = subprocess.check_output(['fdtget', '-p', path, node], text=True).split()
        if any(k in props for k in ('qcom,avg-samples', 'qcom,decimation', 'qcom,no-cal')):
            raise ValueError('Non-default converter mode')
        base = 'battery,' + prefix
        check(BAT, base + 'thermal_source', [2])
        check(BAT, base + 'temp_check_type', [2])
        uv = dt.get(BAT, base + 'temp_table_adc')
        temperatures = [v if v < 0x80000000 else v - 0x100000000
                        for v in dt.get(BAT, base + 'temp_table_data')]
        if temperatures != list(range(900, -201, -50)) or len(uv) != len(temperatures):
            raise ValueError('Unsupported temperature table')
        if not 0 < uv[0] < uv[-1] < 1875000 or any(a >= b for a, b in zip(uv, uv[1:])):
            raise ValueError('Invalid voltage order')
        result[owner] = dict(selector=code, pinctrl_gpio=pin, microvolts=uv,
                             temperature_deci_c=temperatures)
    check(BAT, 'io-channels', channels)
    check(BAT, 'pinctrl-0', pins)
    return result


def tables(workspace=ROOT):
    variants = [board(workspace / f'work/pen-refs/board{i}.dtb') for i in range(3)]
    if any(item != variants[0] for item in variants[1:]):
        raise ValueError('Different ADC resources across board overlays')
    return variants[0]


def summary(data):
    return dict(overlays=3, controller_sid=0, base='0x3100', eoc=[0, 0x31, 0, 1],
                settle_us=200, sample_count=5, method='ratiometric', scale_fn=5,
                channels={k: dict(selector=hex(v['selector']), pinctrl_gpio=v['pinctrl_gpio'],
                                  points=len(v['microvolts']), uv_at_25c=v['microvolts'][13],
                                  uv_range=[v['microvolts'][0], v['microvolts'][-1]])
                          for k, v in data.items()})


def header(data):
    lines = ['// Private T733XXS9DYF1 inputs. Generated locally by adc_board.py.',
             'static constexpr Curve curves[] = {']
    for k, *_ in CHANNELS:
        value = data[k]
        points = ', '.join(str(n) for n in value['microvolts'])
        lines.append(f'    {{ {hex(value["selector"])}, {{ {points} }} }},')
    return '\n'.join(lines + ['};', ''])


if __name__ == '__main__':
    print(json.dumps(summary(tables()), indent=2))
