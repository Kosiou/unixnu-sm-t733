"""Read only the extra ADSP DT fields needed to plan the T733 startup and exit."""
import json
import sys

from recovery_dt import compare_live, stock_fields


PIL = '/soc/qcom,lpass@3700000'
SMP = '/soc/qcom,smp2p-adsp'
CLOCK = '/soc/rsc@18200000/qcom,rpmhclk'
ABSENT = ('qcom,pil-no-auth', 'qcom,keep-proxy-regs-on', 'qcom,active-reg-names',
          'qcom,active-clock-names', 'qcom,subsys-vmid', 'interconnects')
PROPERTIES = {
    PIL: ('qcom,proxy-reg-names qcom,proxy-timeout-ms qcom,proxy-clock-names clock-names '
          'mbox-names qcom,signal-aop qcom,ssctl-instance-id qcom,sysmon-id '
          'qcom,smem-state-names interrupt-names'),
    CLOCK: 'compatible #clock-cells phandle',
    '/soc/hwlock': 'compatible syscon #hwlock-cells phandle',
    '/soc/syscon@1f40000': 'reg phandle',
    '/soc/qcom,ipcc@408000': 'compatible reg #mbox-cells phandle',
    '/soc/qcom,qmp-aop@c300000': 'compatible reg mboxes mbox-desc-offset phandle',
    SMP: 'compatible interrupt-parent',
    SMP + '/master-kernel': '#qcom,smem-state-cells',
    SMP + '/sleepstate-out': 'qcom,entry-name #qcom,smem-state-cells phandle',
    SMP + '/qcom,sleepstate-in': 'qcom,entry-name #interrupt-cells phandle',
    '/soc/qcom,smp2p_sleepstate': 'compatible qcom,smem-states interrupt-parent interrupts interrupt-names',
}


def read_live():
    expected = stock_fields(PROPERTIES)
    command = ('set -eu\np=/sys/firmware/devicetree/base' + PIL +
               '\ntest -d "$p"\nfor k in ' + ' '.join(ABSENT) +
               '; do test ! -e "$p/$k"; done\necho additional=0')
    result = compare_live(expected, command, r'additional=0')
    if result['different'] or result['labels'] != dict(additional='0'):
        raise ValueError('unexpected ADSP dependencies')
    return dict(**result, matched_absences=len(ABSENT), overlays=3, hardware_access=False)


if __name__ == '__main__':
    if sys.argv[1:] or not __debug__:
        raise SystemExit('No options permitted')
    try:
        print(json.dumps(read_live(), indent=2))
    except Exception as exc:
        raise SystemExit('ADSP DT unavailable: ' + type(exc).__name__) from None
