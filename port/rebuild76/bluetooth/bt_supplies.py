"""Resolve all direct consumers of the six Bluetooth regulators in the factory DTBs."""
from pathlib import Path
import ctypes as ct
import json
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
BOARD = runpy.run_path(str(HERE / 'bt_board.py'))
ROOT = BOARD['ROOT']
FM = '/soc/i2c@984000/nq@64'
SD = '/soc/sdhci@7C4000'
BT = '/soc/bt_wcn6750'
WIFI = '/soc/qcom,wcn6750'
RAILS = {
    # Resource, stock label, initial voltage (uV), optional DT mode.
    'smpb1': ('S1B', 1872000, None),
    'smpb7': ('S7B', 972000, None),
    'smpb8': ('S8B', 1272000, 1),
    'ldob19': ('L19B', 1800000, 4),
    'smpc1': ('S1C', 2190000, None),
    'ldoc11': ('L11C', 2800000, 4),
}
LIMITS = {
    'smpb1': (1856000, 2040000),
    'smpb7': (535000, 1120000),
    'smpb8': (1200000, 1500000),
    'ldob19': (1800000, 2000000),
    'smpc1': (2190000, 2210000),
    'ldoc11': (2800000, 3544000),
}


def references(path, handles):
    """Traverse every property, including references below disabled parents."""
    lib = ct.CDLL(str(ROOT / 'local/usr/lib/libfdt.so.1'))
    blob = ct.create_string_buffer(path.read_bytes())
    integer, charp, ptr = ct.c_int, ct.c_char_p, ct.POINTER

    def function(name, result, *args):
        fn = getattr(lib, 'fdt_' + name)
        fn.argtypes, fn.restype = [ct.c_void_p, *args], result
        return lambda *values: fn(blob, *values)

    check = function('check_full', integer, ct.c_size_t)
    next_node = function('next_node', integer, integer, ptr(integer))
    name = function('get_name', charp, integer, ptr(integer))
    first = function('first_property_offset', integer, integer)
    advance = function('next_property_offset', integer, integer)
    prop = function('getprop_by_offset', ct.c_void_p, integer, ptr(charp), ptr(integer))
    if check(len(blob) - 1):
        raise ValueError('Invalid factory DTB')
    depth, length, key = integer(-1), integer(), charp()
    stack, refs = [], []
    node = next_node(-1, ct.byref(depth))
    while node >= 0 and depth.value >= 0:
        part = name(node, ct.byref(length))
        if part is None or depth.value > len(stack) or b'/' in part:
            raise ValueError('Invalid stock tree path')
        stack[depth.value:] = [part.decode('ascii')]
        index = first(node)
        while index >= 0:
            value = prop(index, ct.byref(key), ct.byref(length))
            if value is None or not key.value or length.value < 0:
                raise ValueError('Invalid stock property')
            if key.value.endswith(b'-supply') and length.value >= 4:
                handle = int.from_bytes(ct.string_at(value, 4), 'big')
                if handle in handles:
                    if length.value != 4:
                        raise ValueError('Ambiguous supply reference')
                    refs.append((handles[handle], '/'.join(stack), key.value.decode('ascii')))
            index = advance(index)
        if index != -1:
            raise ValueError('Incomplete stock properties')
        node = next_node(node, ct.byref(depth))
    if node < -1:
        raise ValueError('Incomplete stock tree')
    return sorted(refs)


def consumers(path):
    dt = BOARD['Tree'](path)
    board = BOARD['board'](path)
    labels, expected, result = {}, [], {}
    for resource, (label, uv, mode) in RAILS.items():
        node = dt.symbol(label)
        labels[dt.link(node)] = resource
        dt.expect(node, 'qcom,set', [3])
        dt.expect(node, 'qcom,init-voltage', [uv])
        props = subprocess.check_output(['fdtget', '-p', path, node], text=True).split()
        if mode is None and 'qcom,init-mode' in props:
            raise ValueError('Unexpected regulator mode')
        if mode is not None:
            dt.expect(node, 'qcom,init-mode', [mode])
        parent = node.rsplit('/', 1)[0]
        dt.expect(parent, 'compatible', 'qcom,rpmh-vrm-regulator')
        lo, hi = LIMITS[resource]
        dt.expect(node, 'regulator-min-microvolt', [lo])
        dt.expect(node, 'regulator-max-microvolt', [hi])
        if resource in ('ldob19', 'ldoc11'):
            dt.expect(parent, 'qcom,regulator-type', 'pmic5-ldo')
            dt.expect(parent, 'qcom,supported-modes', [2, 4])
            dt.expect(parent, 'qcom,mode-threshold-currents', [0, 30000])
        elif resource == 'smpb8':
            dt.expect(parent, 'qcom,regulator-type', 'pmic5-hfsmps')
            dt.expect(parent, 'qcom,supported-modes', [1, 3])
            dt.expect(parent, 'qcom,mode-threshold-currents', [0, 200000])
        else:
            parent_props = subprocess.check_output(['fdtget', '-p', path, parent], text=True).split()
            if {'qcom,regulator-type', 'qcom,supported-modes', 'qcom,mode-threshold-currents'} & set(parent_props):
                raise ValueError('Unexpected SMPS mode control')
        info = board['rails'][resource]
        expected.extend((resource, BT, f'qcom,bt-vdd-{use}-supply') for use in info['bluetooth'])
        if info['wifi']:
            expected.append((resource, WIFI, info['wifi'] + '-supply'))
        result[resource] = dict(initial_uv=uv, dt_mode=mode, consumers=[])
    dt.enabled('/soc/i2c@984000')
    dt.enabled(FM)
    dt.expect(FM, 'compatible', 'rtc6226')
    dt.expect(FM, 'rtc6226,vdd-supply-voltage', [2800000, 2800000])
    dt.expect(FM, 'rtc6226,vio-supply-voltage', [1800000, 1800000])
    dt.expect(FM, 'rtc6226,vdd-load', [15000])
    dt.expect(SD, 'status', 'disabled')
    disabled = {SD}
    expected.extend([('ldob19', SD, 'vdd-io-supply'),
                     ('ldob19', FM, 'vio-supply'), ('ldoc11', FM, 'vdd-supply')])
    for which, suffix in [('i', 'l5'), ('j', 'l3_l4')]:
        parent = dt.symbol('pm8008' + which + '_ldo')
        dt.expect(parent, 'status', 'disabled')
        node = parent + '/qcom,pm8008' + which + '-regulator'
        disabled.add(node)
        expected.extend([('smpb1', node, 'vdd_' + suffix + '-supply'),
                         ('smpb8', node, 'vdd_l1_l2-supply')])
    refs = references(path, labels)
    if len(labels) != 6 or refs != sorted(expected):
        raise ValueError('Unexpected stock rail consumer')
    for rail, node, key in refs:
        result[rail]['consumers'].append(dict(node=node, supply=key, disabled=node in disabled))
    return result


def report():
    tables = [consumers(ROOT / f'work/pen-refs/board{i}.dtb') for i in range(3)]
    if any(table != tables[0] for table in tables):
        raise ValueError('Inconsistent consumer wiring')
    return dict(overlays=len(tables), references=sum(len(v['consumers']) for v in tables[0].values()),
                regulators=tables[0], physical_voltage_verified=False)


if __name__ == '__main__':
    print(json.dumps(report(), indent=2))
