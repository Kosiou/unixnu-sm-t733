"""Resolve T733XXS9DYF1 speaker, TDM and digital mic links without accessing hardware."""
import json
from pathlib import Path
import runpy

ROOT = Path(__file__).resolve().parents[2]
Tree = runpy.run_path(str(ROOT / 'rebuild76/sensors/sensor_board.py'))['Tree']
APR = '/soc/qcom,msm-audio-apr'
CORE = APR + '/qcom,q6core-audio'
LPI = CORE + '/lpi_pinctrl@33c0000'
SOUND = CORE + '/sound'
I2C = '/soc/i2c@984000'


def strings(tree, node, prop):
    raw = bytes(tree.get(node, prop, 'bx'))
    if not raw or raw[-1]:
        raise ValueError('unterminated string list ' + prop)
    return raw[:-1].decode('ascii').split('\0')


def amps(tree):
    expect, symbol, link = tree.expect, tree.symbol, tree.link
    expect('/aliases', 'i2c18', I2C)
    expect('/__symbols__', 'qupv3_se1_i2c', I2C)
    tree.enabled(I2C)
    expect(I2C, 'reg', [0x984000, 0x4000])
    expect(I2C, 'compatible', 'qcom,i2c-geni')
    expect(I2C, 'qcom,shared', [])
    expect(I2C, 'qcom,clk-freq-out', [400000])
    expect(I2C, 'interrupts', [0, 602, 4])
    gcc = link(symbol('gcc'))
    expect(I2C, 'clock-names', 'se-clk m-ahb s-ahb')
    expect(I2C, 'clocks', [gcc, 70, gcc, 102, gcc, 103])
    gpi = link(symbol('gpi_dma0'))
    expect(I2C, 'dma-names', 'tx rx')
    expect(I2C, 'dmas', [gpi, 0, 1, 3, 64, 0, gpi, 1, 1, 3, 64, 0])
    expect(I2C, 'pinctrl-names', 'default sleep')
    sleep = symbol('qupv3_se1_i2c_sleep')
    expect(I2C, 'pinctrl-1', [link(sleep)])
    expect(sleep + '/mux', 'pins', 'gpio4 gpio5')
    expect(sleep + '/mux', 'function', 'gpio')
    expect(sleep + '/config', 'bias-disable', [])
    expect(I2C, 'qcom,wrapper-core', [link(symbol('qupv3_0'))])
    active = symbol('qupv3_se1_i2c_active')
    expect(I2C, 'pinctrl-0', [link(active)])
    expect(active + '/mux', 'pins', 'gpio4 gpio5')
    expect(active + '/mux', 'function', 'qup01')
    expect(active + '/config', 'drive-strength', [2])
    expect(active + '/config', 'bias-pull-up', [])
    default = symbol('cs35l45_gpio_default')
    expect(default + '/mux', 'function', 'gpio')
    expect(default + '/mux', 'pins', 'gpio6 gpio55')
    expect(default + '/config', 'bias-pull-up', [])
    dummy = symbol('dummy_vreg')
    tree.enabled(dummy)
    expect(dummy, 'compatible', 'regulator-fixed')
    expect(dummy, 'regulator-name', 'dummy_vreg')
    expect(dummy, 'regulator-always-on', [])
    tlmm = link(symbol('tlmm'))
    nodes, handles = [], []
    for name, reg, bd, mfd in [('left', 0x30, '_0', ''), ('right', 0x31, '_1', '_r')]:
        node = I2C + f'/cs35l45-{name}@{reg:x}'
        expect('/__symbols__', 'cs35l45_' + name[0], node)
        tree.enabled(node)
        handles.append(link(node))
        expect(node, 'compatible', 'cirrus,cs35l45')
        expect(node, 'reg', [reg])
        expect(node, 'reset-gpios', [tlmm, 6, 0])
        expect(node, 'interrupt-parent', [tlmm])
        expect(node, 'interrupts', [55, 0])
        for prop in ('VP-supply', 'VA-supply'):
            expect(node, prop, [link(dummy)])
        for prop in ('cirrus,use-tdm-slots', 'cirrus,pll-auto-en'):
            expect(node, prop, [])
        expect(node, 'cirrus,asp-sdout-hiz-ctrl', [3])
        expect(node, 'cirrus,dsp-part-name', 'cs35l45')
        expect(node, 'cirrus,bd-suffix', bd)
        expect(node, 'cirrus,mfd-suffix', mfd)
        if name == 'left':
            expect(node, 'pinctrl-0', [link(default)])
        nodes.append(dict(side=name, reg=hex(reg), bd_suffix=bd, mfd_suffix=mfd))
    expect('/soc/cirrus_amps', 'compatible', 'cirrus-amp')
    expect('/soc/cirrus_amps', 'cirrus,amps', handles)
    return dict(bus='i2c18', engine=1, base='0x984000', hz=400000, gcc=[70, 102, 103], shared_bus=True,
                tlmm=[4, 5], shared_reset_gpio=6, shared_interrupt_gpio=55,
                supply_reference='dummy_vreg', amplifiers=nodes)


def transport(tree):
    expect, symbol, link = tree.expect, tree.symbol, tree.link
    for node in (APR, CORE, SOUND, LPI):
        tree.enabled(node)
    expect(APR, 'compatible', 'qcom,msm-audio-apr')
    expect(APR, 'qcom,subsys-name', 'apr_adsp')
    expect('/__symbols__', 'yupik_snd', SOUND)
    expect(SOUND, 'compatible', 'qcom,lahaina-asoc-snd')
    expect(SOUND, 'qcom,model', 'lahaina-yupikidp-snd-card')
    expect(SOUND, 'qcom,codec-conf', [0x52])
    expect(SOUND, 'qcom,tdm-audio-intf', [1])
    expect(SOUND, 'qcom,tdm-max-slots', [4])
    expect(SOUND, 'qcom,wsa-max-devs', [0])
    expect(SOUND, 'qcom,wcd-disabled', [1])
    for name in ('wcd937x_codec', 'wcd938x_codec'):
        expect(symbol(name), 'status', 'disabled')
    routes = strings(tree, SOUND, 'qcom,audio-routing')
    expected = [(f'TX DMIC{i}', f'Digital Mic{i}') for i in range(6)]
    expected += [('AMP0 SPK', 'Left SPK'), ('AMP1 SPK', 'Right SPK')]
    if len(routes) != len(expected) * 2 or list(zip(routes[::2], routes[1::2])) != expected:
        raise ValueError('unknown audio routing')
    names = strings(tree, SOUND, 'asoc-cpu-names')
    dais = tree.get(SOUND, 'asoc-cpu')
    if len(names) != len(dais):
        raise ValueError('invalid DAI list')
    ports = {}
    for direction, group, port in [('rx', 37168, 36912), ('tx', 37169, 36913)]:
        name = f'msm-dai-q6-tdm.{port}'
        node = symbol('dai_quat_tdm_' + direction + '_0')
        parent = node.rsplit('/', 1)[0]
        tree.enabled(node)
        tree.enabled(parent)
        if names.count(name) != 1 or dais[names.index(name)] != link(node):
            raise ValueError('QUAT link does not select expected port')
        expect(node, 'compatible', 'qcom,msm-dai-q6-tdm')
        expect(node, 'qcom,msm-cpudai-tdm-dev-id', [port])
        expect(node, 'qcom,msm-cpudai-tdm-data-align', [0])
        expect(parent, 'compatible', 'qcom,msm-dai-tdm')
        for prop, val in [('group-id', group), ('group-num-ports', 1), ('group-port-id', port),
                          ('clk-rate', 6144000), ('clk-internal', 1), ('sync-mode', 0),
                          ('sync-src', 1), ('data-out', 0), ('invert-sync', 0), ('data-delay', 1)]:
            expect(parent, 'qcom,msm-cpudai-tdm-' + prop, [val])
        ports[direction] = dict(group=group, port=port)
    control = symbol('cdc_quat_mi2s_gpios')
    expect(SOUND, 'qcom,quat-mi2s-gpios', [link(control)])
    expect(control, 'qcom,lpi-gpios', [])
    expect(control, 'pinctrl-names', 'aud_active aud_sleep')
    signals = ['sck', 'ws', 'sd0', 'sd1']
    for i, mode in enumerate(('active', 'sleep')):
        groups = [symbol('quat_tdm_' + pin + '_' + mode) for pin in signals]
        expect(control, 'pinctrl-' + str(i), list(map(link, groups)))
        for pin, node in enumerate(groups):
            if not node.startswith(LPI + '/'):
                raise ValueError('QUAT pin outside LPI')
            expect(node + '/mux', 'pins', 'gpio' + str(pin))
            expect(node + '/mux', 'function', 'func2')
    return dict(service='apr_adsp', codec_conf='0x52', tdm='QUAT', devices=ports, max_slots=4,
                clock_property_hz=6144000, lpi=dict(zip(signals, range(4))), wcd_disabled=True,
                runtime_format_confirmed=False)


def microphones(tree):
    result = {}
    for group, pins, tlmm in [('01', [6, 7], [150, 151]), ('23', [8, 9], [153]),
                               ('45', [12, 13], [156, 157])]:
        node = tree.symbol(f'ss_cdc_dmic{group}_gpios')
        tree.expect(SOUND, f'qcom,cdc-dmic{group}-gpios', [tree.link(node)])
        tree.expect(node, 'qcom,lpi-gpios', [])
        tree.expect(node, 'qcom,tlmm-pins', tlmm)
        for i, mode in enumerate(('active', 'sleep')):
            nodes = [tree.symbol(f'ss_cdc_dmic{group}_{line}_{mode}') for line in ('clk', 'data')]
            tree.expect(node, 'pinctrl-' + str(i), list(map(tree.link, nodes)))
            for part, pin in zip(nodes, pins):
                if not part.startswith(LPI + '/'):
                    raise ValueError('DMIC pin outside LPI')
                tree.expect(part + '/mux', 'pins', 'gpio' + str(pin))
                if mode == 'active':
                    tree.expect(part + '/mux', 'function', 'func1')
        result[group] = dict(lpi_clock=pins[0], lpi_data=pins[1], tlmm_list=tlmm)
    return result


def board(path):
    tree = Tree(path)
    return dict(control=amps(tree), transport=transport(tree), dmic=microphones(tree))


def report():
    records = [board(ROOT / f'work/pen-refs/board{i}.dtb') for i in range(3)]
    if any(value != records[0] for value in records[1:]):
        raise ValueError('audio configuration differs by board overlay')
    return dict(overlays=3, **records[0])


if __name__ == '__main__':
    print(json.dumps(report(), indent=2))
