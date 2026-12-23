"""Verify the speaker control bus topology in paired recovery, without I2C access."""
import json
import runpy
import struct

from audio_board import I2C, ROOT, Tree, amps

DT = runpy.run_path(str(ROOT / 'rebuild76/sensors/recovery_dt.py'))
GCC = '/soc/clock-controller@100000'
GPI = '/soc/qcom,gpi-dma@900000'
WRAPPER = '/soc/qcom,qupv3_0_geni_se@9c0000'
PINS = '/soc/pinctrl@f000000/qupv3_se1_i2c_pins/qupv3_se1_i2c_'
CONTROL = '/soc/pinctrl@f000000/cs35l45_gpio_default'
PROPERTIES = {
    '/aliases': 'i2c18',
    GCC: 'compatible reg',
    GPI: 'compatible reg #dma-cells qcom,gpii-mask status',
    WRAPPER: 'compatible reg status',
    I2C: ('compatible reg interrupts status clock-names dma-names qcom,shared '
          'qcom,clk-freq-out pinctrl-names'),
    CONTROL + '/mux': 'pins function',
    CONTROL + '/config': 'pins bias-pull-up',
}
for state in ('active', 'sleep'):
    PROPERTIES[PINS + state + '/mux'] = 'pins function'
    PROPERTIES[PINS + state + '/config'] = ('pins drive-strength ' +
        ('bias-pull-up' if state == 'active' else 'bias-disable'))

# Phandles differ across boot stages. Match the links against handles from
# this same tree before comparing any channel or clock specifiers.
NODES = dict(gcc=GCC, gpi=GPI, wrapper=WRAPPER, active=PINS+'active',
             sleep=PINS+'sleep', controls=CONTROL)
LINKS = {name: path + '/phandle' for name, path in NODES.items()}
LINKS.update(clocks=I2C+'/clocks', dmas=I2C+'/dmas', parent=I2C+'/qcom,wrapper-core',
             default_pins=I2C+'/pinctrl-0', sleep_pins=I2C+'/pinctrl-1',
             reset_pins=I2C+'/cs35l45-left@30/pinctrl-0')


def verify(values):
    if set(values) != set(LINKS):
        raise ValueError('incomplete SE1 route')
    handles = [tuple(values[name]) for name in NODES]
    if (len(set(handles)) != len(handles) or
            any(len(h) != 1 or h[0] in (0, 0xffffffff) for h in handles)):
        raise ValueError('invalid SE1 node reference')
    gcc, gpi, wrapper, active, sleep, controls = (h[0] for h in handles)
    expected = dict(clocks=[gcc, 70, gcc, 102, gcc, 103],
                    dmas=[gpi, 0, 1, 3, 64, 0, gpi, 1, 1, 3, 64, 0],
                    parent=[wrapper], default_pins=[active], sleep_pins=[sleep],
                    reset_pins=[controls])
    return [LINKS[k] for k, value in expected.items() if values[k] != value]


def read_live():
    for i in range(3):
        tree = Tree(ROOT / f'work/pen-refs/board{i}.dtb')
        amps(tree)
        tree.expect(I2C, 'dma-names', 'tx rx')
        tree.expect(I2C, 'pinctrl-names', 'default sleep')
        tree.expect(GPI, '#dma-cells', [5])
        if verify({k: tree.get(*p.rsplit('/', 1)) for k, p in LINKS.items()}):
            raise ValueError('unrecognized stock SE1 links')
    cmd = ['set -eu']
    for key, path in LINKS.items():
        cmd += [f'file=/sys/firmware/devicetree/base{path}', 'test -r "$file"',
                """v=$(od -An -v -tx1 "$file" | tr -d '[:space:]')""", f'echo "{key}=$v"']
    result = DT['compare_live'](DT['stock_fields'](PROPERTIES), '\n'.join(cmd),
                                '(' + '|'.join(LINKS) + ')=[0-9a-f]{8,96}')
    labels = result.pop('labels')
    cells = {k: list(struct.unpack('>' + 'I'*(len(raw)//8), bytes.fromhex(raw)))
             for k, raw in labels.items()}
    result['different'].extend(verify(cells))
    result['properties'] += len(LINKS)
    if not result['different']:
        result.update(clock_ids=[70, 102, 103], engine=1, gpi_channels=[0, 1],
                      protocol=3, ring_elements=64, priority=0, runtime_mode_known=False)
    return result


if __name__ == '__main__':
    result = read_live()
    print(json.dumps(result, indent=2))
    if result['different']:
        raise SystemExit('SE1 routing mismatch')
