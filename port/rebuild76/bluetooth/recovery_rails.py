"""Read only the paired recovery regulator framework's published requests."""
import json
import runpy

from bt_supplies import ROOT, BOARD, RAILS, FM, SD, report

DT = runpy.run_path(str(ROOT / 'rebuild76/sensors/recovery_dt.py'))
NAMES = {'smpb1': 'pm7325_s1', 'smpb7': 'pm7325_s7', 'smpb8': 'pm7325_s8',
         'ldob19': 'pm7325_l19', 'smpc1': 'pm8350c_s1', 'ldoc11': 'pm8350c_l11'}


def fields():
    dt = BOARD['Tree'](ROOT / 'work/pen-refs/board0.dtb')
    props = {
        FM: ('compatible vdd-supply vio-supply rtc6226,vdd-supply-voltage '
             'rtc6226,vio-supply-voltage rtc6226,vdd-load'),
        SD: 'status vdd-io-supply',
    }
    for k, (label, _, mode) in RAILS.items():
        node = dt.symbol(label)
        dt.expect(node, 'regulator-name', NAMES[k])
        props[node] = 'regulator-name qcom,set qcom,init-voltage phandle'
        if mode is not None:
            props[node] += ' qcom,init-mode'
        props[node.rsplit('/', 1)[0]] = 'qcom,resource-name'
    return DT['stock_fields'](props)


# Only regulator sysfs attributes exposed by drivers/regulator/core.c.
# rpmh-regulator.c returns cached requests for voltage, mode and enable.
QUERY = r"""
set -eu
value() {
    if test -r "$1"; then
        cat "$1" 2>/dev/null || echo absent
    else
        echo absent
    fi
}
for node in /sys/class/regulator/regulator.*; do
    test -r "$node/name" || continue
    name=$(cat "$node/name") || exit 1
    case "$name" in
        pm7325_s1|pm7325_s7|pm7325_s8|pm7325_l19|pm8350c_s1|pm8350c_l11) ;;
        *) continue ;;
    esac
    for field in microvolts num_users state opmode; do
        echo "$name.$field=$(value "$node/$field")"
    done
done
bound=0
for node in /sys/bus/i2c/devices/*-0064; do
    test -L "$node/driver" && test -L "$node/of_node" || continue
    if test "$(readlink -f "$node/of_node")" = /sys/firmware/devicetree/base/soc/i2c@984000/nq@64; then
        bound=$((bound+1))
    fi
done
echo "fm_bound=$bound"
"""


def read_live():
    table = report()
    if table['references'] != 19:
        raise ValueError('Unexpected regulator graph')
    names = '|'.join(NAMES.values())
    allowed = (rf'(?:fm_bound=[01]|(?:{names})\.(?:(?:microvolts|num_users)=(?:\d{{1,8}}|absent)|'
               r'state=(?:unknown|enabled|disabled|absent)|opmode=(?:normal|fast|idle|standby|unknown|absent)))')
    result = DT['compare_live'](fields(), QUERY, allowed)
    labels = result.pop('labels')
    if result['different'] or 'fm_bound' not in labels:
        raise ValueError('Unexpected supply DT or missing recovery labels')
    result['fm_bound'] = labels.pop('fm_bound') == '1'
    requests = result['framework_requests'] = {}
    for k, name in NAMES.items():
        row = {}
        for field in ('microvolts', 'num_users', 'state', 'opmode'):
            key = name + '.' + field
            if key in labels:
                v = labels.pop(key)
                row[field] = None if v == 'absent' else int(v) if v.isdecimal() else v
        if row and len(row) != 4:
            raise ValueError('Truncated regulator data')
        requests[k] = row or None
    if labels:
        raise ValueError('Unexpected recovery property')
    result['physical_voltage_verified'] = False
    return result


if __name__ == '__main__':
    print(json.dumps(read_live(), indent=2))
