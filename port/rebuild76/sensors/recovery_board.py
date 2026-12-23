"""Match selected non-personal DT properties and existing ADSP labels in paired recovery."""
import json

from recovery_dt import stock_fields, compare_live
from sensor_board import report

# Explicit list, never read an entire live device tree, NVMEM, or remote memory.
PROPERTIES = {
    '/reserved-memory/adsp@86700000': 'reg no-map phandle',
    '/reserved-memory/smem@80900000': 'reg no-map phandle',
    '/soc/qcom,smem': 'memory-region hwlocks',
    '/soc/qcom,lpass@3700000': ('compatible reg memory-region qcom,pas-id qcom,smem-id '
        'qcom,firmware-name vdd_cx-supply vdd_mx-supply qcom,vdd_cx-uV-uA qcom,vdd_mx-uV-uA '
        'clocks qcom,smem-states interrupts-extended mboxes'),
    '/soc/rsc@18200000/rpmh-regulator-lcxlvl': 'qcom,resource-name',
    '/soc/rsc@18200000/rpmh-regulator-lmxlvl': 'qcom,resource-name',
    '/soc/rsc@18200000/rpmh-regulator-lcxlvl/regulator-pm7325-l5-level': 'phandle qcom,set',
    '/soc/rsc@18200000/rpmh-regulator-lmxlvl/regulator-pm7325-l4-level': 'phandle qcom,set',
    '/soc/qcom,msm-adsp-loader': 'compatible nvmem-cell-names nvmem-cells adsp-fw-bit-values adsp-fw-names',
    '/soc/qcom,smp2p-adsp': 'qcom,smem qcom,local-pid qcom,remote-pid mboxes interrupts',
    '/soc/qcom,smp2p-adsp/master-kernel': 'qcom,entry-name phandle',
    '/soc/qcom,smp2p-adsp/slave-kernel': 'qcom,entry-name phandle',
    '/soc/qcom,glink/adsp': 'qcom,remote-pid transport mboxes interrupts qcom,glink-label',
    '/soc/qcom,glink/adsp/qcom,adsp_qrtr': 'qcom,glink-channels qcom,intents',
    '/soc/qcom,msm_fastrpc': 'qcom,fastrpc-adsp-sensors-pdr',
}
LABELS = r"""
set -eu
for p in /sys/devices/soc0/soc_id /sys/devices/system/soc/soc0/soc_id; do
    if test -r "$p"; then
        case "$(cat "$p")" in
            475) echo soc=475 ;;
            515) echo soc=515 ;;
            *) echo soc=other ;;
        esac
        break
    fi
done
for p in /sys/bus/msm_subsys/devices/subsys*; do
    test -r "$p/name" || continue
    test "$(cat "$p/name")" = adsp || continue
    case "$(cat "$p/state")" in
        ONLINE) echo state=online ;;
        OFFLINE) echo state=offline ;;
        OFFLINING) echo state=offlining ;;
        *) echo state=other ;;
    esac
    if test -r "$p/firmware_name"; then
        case "$(cat "$p/firmware_name")" in
            adsp) echo configured=adsp ;;
            adsp2) echo configured=adsp2 ;;
            *) echo configured=other ;;
        esac
    fi
done
"""


def stock():
    report()
    return stock_fields(PROPERTIES)


def read_live():
    allowed = r'(soc=(475|515|other)|state=(online|offline|offlining|other)|configured=(adsp2?|other))'
    result = compare_live(stock(), LABELS, allowed)
    return dict(**result, active_firmware_confirmed=False)


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Assertions required')
    result = read_live()
    print(json.dumps(result, indent=2))
    if result['different']:
        raise SystemExit('Recovery DT mismatch')
