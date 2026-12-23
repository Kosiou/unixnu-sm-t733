"""Check the T733 thermal resources and cached Samsung battery readings, with no IIO request."""
import json
import runpy

from adc_board import ADC, BAT, BUS, CHANNELS, CHARGE, GPIO, PM7, PMK, ROOT, tables

DT = runpy.run_path(str(ROOT / 'rebuild76/sensors/recovery_dt.py'))
PROPERTIES = {
    BUS: 'compatible reg-names reg qcom,ee',
    PMK: 'compatible reg',
    PM7: 'compatible reg',
    GPIO: 'compatible reg',
    ADC: 'compatible reg phandle interrupts interrupt-names',
    BAT: ('compatible status pinctrl-names pinctrl-0 io-channel-names io-channels '
          'battery,adc_check_count battery,temp_adc_type'),
}
PROPERTIES[BAT] += ''.join(' battery,' + prop for prop in CHARGE)
for _, label, prefix, _, _ in CHANNELS:
    PROPERTIES[BAT] += ''.join(' battery,' + prefix + key for key in
                                ('thermal_source', 'temp_check_type', 'temp_table_adc', 'temp_table_data'))
    PROPERTIES[ADC + '/' + label] = ('label reg qcom,hw-settle-time qcom,pre-scaling '
                                     'qcom,ratiometric qcom,scale-fn-type')
    PROPERTIES[GPIO + '/' + label + '/' + label + '_default'] = 'phandle function pins bias-high-impedance'

# Read only the stored average and power_supply properties. Vendor batt_temp, chg_temp
# and blkt_temp (without _adc) run conversions and are deliberately excluded.
LABELS = r"""
set -eu
root=/sys/firmware/devicetree/base
battery=/sys/class/power_supply/battery
ac=/sys/class/power_supply/ac
same() {
    test -d "$1" && test -d "$2" || return 1
    a=$(readlink -f "$1") && b=$(readlink -f "$2") && test -n "$a" && test "$a" = "$b"
}
cached() {
    if test -r "$2" && value=$(cat "$2") && echo "$value" | grep -Eq '^-?[0-9]{1,7}$'; then
        echo "$1=$value"
    fi
}
if same "$battery/device/of_node" "$root/samsung_mobile_device/battery" &&
   same "$battery/device/driver" /sys/bus/platform/drivers/sec-battery; then
    echo sec=1
    cached before "$battery/temp"
    cached battery "$battery/batt_temp_adc"
    cached charger "$battery/chg_temp_adc"
    cached blkt "$battery/blkt_temp_adc"
    if same "$ac/device" "$battery/device"; then
        cached ac "$ac/temp"
    fi
    cached after "$battery/temp"
else
    echo sec=0
fi
bound=0
for p in /sys/bus/platform/drivers/qcom-spmi-adc5/*; do
    if same "$p/of_node" "$root/soc/qcom,spmi@c440000/qcom,pmk8350@0/vadc@3100"; then
        bound=$((bound + 1))
    fi
done
echo "adc=$bound"
"""


def cached_temperature(curve, uv):
    points, deci = curve['microvolts'], curve['temperature_deci_c']
    if uv is None or not points[0] <= uv <= points[-1]:
        return None
    for i in range(1, len(points)):
        if uv <= points[i]:
            delta = (deci[i - 1] - deci[i]) * (uv - points[i - 1])
            return deci[i - 1] - delta // (points[i] - points[i - 1])


def read_live():
    curves = tables()
    allowed = r'(?:(?:sec|adc)=[01]|(?:before|battery|charger|blkt|ac|after)=-?[0-9]{1,7})'
    result = DT['compare_live'](DT['stock_fields'](PROPERTIES), LABELS, allowed)
    readings = {key: int(v) for key, v in result.pop('labels').items()}
    result.update(sec_battery_bound=bool(readings['sec']), adc7_bound=bool(readings['adc']),
                  fresh_conversion_verified=False)
    if result['different'] or not readings['sec']:
        return result
    result['cached'] = {k: dict(microvolts=readings.get(k),
        converted_deci_c=cached_temperature(curve, readings.get(k))) for k, curve in curves.items()}
    result['battery_deci_c'] = [readings.get('before'), readings.get('after')]
    result['ac_deci_c'] = readings.get('ac')
    value = result['cached']['battery']['converted_deci_c']
    result['battery_match'] = value is not None and result['battery_deci_c'] == [value, value]
    return result


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Assertions required')
    result = read_live()
    print(json.dumps(result, indent=2))
    if result['different']:
        raise SystemExit('Recovery DT mismatch')
