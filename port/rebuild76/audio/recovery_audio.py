"""Compare stock audio DT fields and existing I²C driver links in paired T733 recovery."""
import json
import runpy

from audio_board import APR, CORE, I2C, LPI, ROOT, SOUND, report

DT = runpy.run_path(str(ROOT / 'rebuild76/sensors/recovery_dt.py'))
AMP = ('compatible phandle reg reset-gpios interrupt-parent interrupts VA-supply VP-supply '
       'cirrus,use-tdm-slots cirrus,pll-auto-en cirrus,asp-sdout-hiz-ctrl '
       'cirrus,dsp-part-name cirrus,bd-suffix cirrus,mfd-suffix')
TDM = 'qcom,msm-cpudai-tdm-'
QUAT = CORE + '/msm_cdc_pinctrl_quat'
PINS = ('sck', 'ws', 'sd0', 'sd1')
STATES = ('active', 'sleep')
PROPERTIES = {
    '/aliases': 'i2c18',
    I2C: 'compatible reg status qcom,shared qcom,clk-freq-out interrupts qcom,wrapper-core pinctrl-0',
    I2C + '/cs35l45-left@30': AMP + ' pinctrl-0',
    I2C + '/cs35l45-right@31': AMP,
    '/soc/cirrus_amps': 'compatible cirrus,amps',
    '/soc/dummy_vreg': 'phandle regulator-name regulator-always-on status',
    APR: 'compatible qcom,subsys-name',
    SOUND: ('compatible qcom,model qcom,codec-conf qcom,tdm-audio-intf qcom,tdm-max-slots '
            'qcom,quat-mi2s-gpios qcom,wsa-max-devs qcom,wcd-disabled qcom,audio-routing '
            'qcom,cdc-dmic01-gpios qcom,cdc-dmic23-gpios qcom,cdc-dmic45-gpios asoc-cpu asoc-cpu-names'),
    QUAT: 'phandle qcom,lpi-gpios pinctrl-names pinctrl-0 pinctrl-1',
}
# A phandle is scoped to one device tree. Compare the two ordered lists
# against handles read from the eight named groups in that same session.
LINKS = {}
for index, state in enumerate(STATES):
    LINKS[state] = f'{QUAT}/pinctrl-{index}'
    for pin in PINS:
        path = f'{LPI}/quat_tdm_{pin}/quat_tdm_{pin}_{state}'
        LINKS[state + '_' + pin] = path + '/phandle'
        PROPERTIES[path + '/mux'] = 'pins function'
        bias = 'bias-disable output-high' if state == 'active' else 'bias-pull-down input-enable'
        PROPERTIES[path + '/config'] = 'pins drive-strength ' + bias
for direction in ('rx', 'tx'):
    parent = '/soc/qcom,msm-dai-tdm-quat-' + direction
    PROPERTIES[parent] = 'compatible ' + ' '.join(TDM + name for name in (
        'group-id', 'group-num-ports', 'group-port-id', 'clk-rate', 'clk-internal',
        'sync-mode', 'sync-src', 'data-out', 'invert-sync', 'data-delay'))
    PROPERTIES[parent + '/qcom,msm-dai-q6-tdm-quat-' + direction + '-0'] = (
        f'compatible phandle {TDM}dev-id {TDM}data-align')


def stock():
    report()
    expected = DT['stock_fields'](PROPERTIES)
    for state in STATES:
        del expected[LINKS[state]]
    return expected


# readlink/stat only. Do not open i2c-dev, audio, mixer or firmware interfaces.
LABELS = r"""
set -eu
dt=/sys/firmware/devicetree/base/soc/i2c@984000
bus=/sys/bus/i2c/devices
platform=/sys/bus/platform/devices/984000.i2c
flag_path() {
    if test -d "$2" && test -d "$3" &&
        actual=$(readlink -f "$2") && expected=$(readlink -f "$3") &&
        test -n "$actual" && test "$actual" = "$expected"; then
        echo "$1=1"
    else
        echo "$1=0"
    fi
}
flag_path controller_node "$platform/of_node" "$dt"
flag_path controller_driver "$platform/driver" /sys/bus/platform/drivers/i2c_geni
flag_path adapter "$bus/i2c-18" "$platform/i2c-18"
for side in left right; do
    case "$side" in
        left) addr=30 ;;
        right) addr=31 ;;
    esac
    dev=18-00$addr
    flag_path "${side}_adapter" "$bus/$dev" "$bus/i2c-18/$dev"
    flag_path "${side}_node" "$bus/$dev/of_node" "$dt/cs35l45-$side@$addr"
    flag_path "${side}_driver" "$bus/$dev/driver" /sys/bus/i2c/drivers/cs35l45
done
"""
FIELDS = ('controller_node', 'controller_driver', 'adapter',
          'left_adapter', 'left_node', 'left_driver', 'right_adapter', 'right_node', 'right_driver')
for name, path in LINKS.items():
    LABELS += f"""file=/sys/firmware/devicetree/base{path}
test -r "$file"
value=$(od -An -v -tx1 "$file" | tr -d '[:space:]')
echo "{name}=$value"
"""


def read_live():
    allowed = '(' + '|'.join(FIELDS) + ')=[01]|(' + '|'.join(LINKS) + ')=[0-9a-f]{8,32}'
    result = DT['compare_live'](stock(), LABELS, allowed)
    labels = result.pop('labels')
    if set(labels) != set(FIELDS) | LINKS.keys():
        raise RuntimeError('Incomplete audio binding response')
    handles = [labels[state + '_' + pin] for state in STATES for pin in PINS]
    if len(set(handles)) != len(handles) or any(
            len(h) != 8 or h in ('00000000', 'ffffffff') for h in handles):
        raise RuntimeError('Invalid or ambiguous QUAT pin reference')
    for state in STATES:
        if labels[state] != ''.join(labels[state + '_' + pin] for pin in PINS):
            result['different'].append(LINKS[state])
    result['properties'] += len(LINKS)
    result['pin_groups'] = len(handles)
    flags = {name: labels[name] == '1' for name in FIELDS}
    result.update(registration=flags, both_bound=not result['different'] and all(flags.values()),
                  runtime_format_confirmed=False, playback_verified=False)
    return result


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Assertions required')
    result = read_live()
    print(json.dumps(result, indent=2))
    if result['different']:
        raise SystemExit('Recovery DT mismatch')
