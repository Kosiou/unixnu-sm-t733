#!/bin/bash
# Isolated Linux development board. No ADB access or flashing.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../.."
source env.sh
export UNIXNU_RECORD_HASHES=0 UNIXNU_KERNELCACHE="$PWD/device/.cache/inputs/kernelcache.decompressed" UNIXNU_HARDWARE_INPUT="$PWD/device/local.toml"
export UNIXNU_UNIQUE_CHIP_ID="$(python3 -B -c 'import tomllib;print(tomllib.load(open("device/local.toml","rb"))["hardware"]["unique_chip_id"])')"
if [[ ${1:-} == wpss30 ]]; then
 echo "WPSS30 retired after unconfirmed shutdown" >&2
 exit 2
fi
kernel_only=0
if [[ $# == 2 && "$1" == --kernel-only && "$2" =~ ^stack-board-[0-9]{2}$ ]]; then
 kernel_only=1
 tag=$2
else
 [[ $# == 1 && "$1" == "$(PYTHONPATH=rebuild76/wifi python3 -B -c 'from radio_versions import TAG; print(TAG)')" ]] || exit 2
 tag=$1
fi
bridge=$(PYTHONPATH=rebuild76/wifi python3 -B -c 'import sys; from radio_versions import bridge_name; print(bridge_name(sys.argv[1]))' "$tag")
test "$bridge" = "ath11k-bridge-$tag"
export T733_HOST_PATH="$PATH"
out=$(realpath device/build)/$tag
board=$out/board
export T733_RESOLVED_TREE="$out/gts7fewifi/ipados-17.7.11-21H461/gts7fewifi/tree"
test ! -e "$board" && test ! -L "$board" || exit 2
mkdir -p "$board/configs" "$out/logs"
test ! -f "$out/verified"
test device/.cache/inputs/data.dbr -ef rebuild76/data.dbr
test ! -e "$out/return.key"
PYTHONPATH=rebuild76/wifi python3 -B -c 'from pathlib import Path; import sys; from source_inputs import stage; stage(Path(sys.argv[1]))' "$out"
python3 -B rebuild76/usb-return02/prepare.py "$board"
for f in drivers kits patches scripts package dts feeds.toml components.toml porting.toml local.toml support tools; do
 if [[ -e device/$f && ! -e "$board/$f" ]]; then ln -s "$PWD/device/$f" "$board/$f"; fi
done
mkdir -p "$board/.cache/inputs" "$board/.cache/firmware"
for name in policies kernelcache.decompressed data.dbr trust.bundle; do
 ln -s "$PWD/device/.cache/inputs/$name" "$board/.cache/inputs/$name"
done
ln -s ../inputs "$board/.cache/firmware/t733-inputs"
ln -s "$PWD/device/.cache/firmware/vendor" "$board/.cache/firmware/vendor"
cp device/unixnu.lock "$board/"
python3 -B core/unixnu fetch -D "$board" --out "$out" --local-module "soc:sm7325=$PWD/sm7325" >"$out/logs/fetch.log" 2>&1
PYTHONPATH="$PWD/rebuild76/wifi" python3 -B - "$board" <<'PYBUILD'
from pathlib import Path
import sys
from radio_build import assemble
from source_inputs import resolved
board = Path(sys.argv[1])
resolved(board.parent)
assemble(board)
PYBUILD
run_stage() {
 local label=$1
 shift
 echo "Starting $label"
 python3 -B core/unixnu "$@" -D "$board" --out "$out" --local-module "soc:sm7325=$PWD/sm7325" -j "${T733_JOBS:-4}" > "$out/logs/$label.log" 2>&1 || { tail -15 "$out/logs/$label.log"; return 1; }
}
echo "Starting platform bindings"
bash device/scripts/build-platform-inputs.sh "$out" >"$out/logs/platform.log" 2>&1
run_stage configure defconfig gts7fewifi_defconfig
run_stage kernel build kernel
kernel=$(echo "$out"/gts7fewifi/*/gts7fewifi/kernel/kernel.macho)
llvm-nm "$kernel" > "$out/logs/symbols.txt"
for sym in _t733_return_commit _t733_wlan_run _t733_scan_passive _lx_start _t733_radio_request _wpss_stock _wpss_regdb _wpss_bdf _t733_station_snapshot _t733_registry_start _t733_wlan_take_window _t733_net_confirm_link; do
 grep -Fq "$sym" "$out/logs/symbols.txt"
done
if grep -Eq '_t733_wpss_start|_t733_bank_cycle|_t733_test_qmi|runPasTest' "$out/logs/symbols.txt"; then exit 1; fi
grep -aFq 'T733 WLAN preflight=' "$kernel"
grep -aFq 'T733 RETURN draining wifi' "$kernel"
grep -aFq 'T733 shadow binding failed' "$kernel"
grep -aFq 'T733 WIFI api get=' "$kernel"
grep -aFq 'T733 WIFI dispatch step=%u unjoined=%u scanning=%u get383=%u set383=%u getother=%u setother=%u lastget=%u lastset=%u' "$kernel"
grep -aFq 'T733 WIFI channels ok=%u failed=%u error=%d count=%u low=%u passive=%u get51=%u set51=%u query=%u command=%u' "$kernel"
grep -aFq 'T733 WIFI control connected=%u busy=%u off=%u failed=%u scanerr=%d leave=%u leaveerr=%d on=%u down=%u powerfail=%u powererr=%d' "$kernel"
grep -aFq 'T733 WIFI notices scan=%u join=%u link=%u power=%u posted=%u failed=%u error=%d plans=%u' "$kernel"
grep -aFq 'T733 BTCAP: reset=%u scan=%u flow=%u lehost=%u simultaneous=%u' "$kernel"
grep -aFq 'T733 BTCAP: txbytes=%u extended=%u pages=%x max=%u flags=%x secure=%u pairing=%u hostsecure=%u' "$kernel"
grep -aFq 'T733 BTPOLL: polls=%u idle=%u rxwait=%u ctswait=%u maxgap=%u elapsed=%u paused=%x scan=%u host=%u stop=%u' "$kernel"
grep -aFq 'T733 WIFI selection attempts=%u stage=%u error=%d' "$kernel"
grep -Fq '_t733_join_reported' "$out/logs/symbols.txt"
grep -aFq 'matched=%u eligible=%u restricted=%u' "$kernel"
grep -aFq 'T733 WIFI radio channel=%u' "$kernel"
grep -aFq 'T733 WIFI feedback missed=%llu expired=%llu acked=%llu unconfirmed=%llu noack=%llu freed=%llu' "$kernel"
grep -aFq 'T733 WIFI queue txdepth=%u rxdepth=%u txpeak=%u rxpeak=%u closed=%llu invalid=%llu full=%llu stale=%llu' "$kernel"
grep -q ' _t733_net_can_send$' "$out/logs/symbols.txt"
grep -q ' _lx_os_tx_feedback$' "$out/logs/symbols.txt"
for sym in _t733_pen_start _t733_pen_display _t733_pen_dump _t733_pen_stop _t733_pen_restore _t733_pen_waiting _t733_pen_supply_observed _native_geni_i2c_start_gpio __GLOBAL__sub_I_T733PenHid.cpp __ZTV10T733PenHid _t733_display_blank; do
 awk -v symbol="$sym" '$NF == symbol && NF == 3 && $2 != "U" {count++} END {exit count != 1}' "$out/logs/symbols.txt"
done
grep -aFq 'T733 pen: handoff vote=' "$kernel"
grep -aFq 'T733 pen: ldoc13 groups=' "$kernel"
grep -aFq 'T733 pen: supply raw=' "$kernel"
grep -aFq 'T733 pen: rail active=' "$kernel"
grep -aFq 'T733 pen: rail release sent=' "$kernel"
grep -aFq 'T733 pen: vote op=' "$kernel"
grep -aFq 'T733 pen: address try=' "$kernel"
for sym in _t733_pen_handoff_ok _t733_pen_release_pins _t733_adsp_observe _t733_adc7_observe _native_qcom_spmi_route \
 _t733_adc7_sample _native_qcom_spmi_irq_register_edges _native_qcom_spmi_irq_state \
 _t733_irq_unused _t733_dma_stopped _t733_bt_se7_clock _t733_adsp_resources _t733_adc7_cell _t733_bt_se7_identify \
 _t733_adsp_layout _t733_adsp_stock _t733_adsp_end \
 _t733_charger_observe _t733_battery_client _t733_bt_se7_isolated _t733_bt_reset_low \
 _t733_bt_signal _t733_bt_hci_version _t733_bt_hci_poll _t733_bt_se7_released; do
 awk -v symbol="$sym" '$NF == symbol && NF == 3 && $2 != "U" {count++} END {exit count != 1}' "$out/logs/symbols.txt"
done
grep -aFq 'T733 ADSP meta status=' "$kernel"
grep -aFq 'T733 ADSP arc rc=0 lcx=%x/%u/%u/%u lmx=%x/%u/%u/%u' "$kernel"
grep -aFq 'T733 ADSP slot initial=%u prior=%u' "$kernel"
grep -aFq 'T733 ADSP image rc=%u files=%u subpage=%u holes=%u free=%u edge=%u gap=%u qmp=%u buffer=%u closed=%u' "$kernel"
grep -aFq 'T733 ADSP lpi rc=%d sent=%u done=%u clean=%u idle=%u seen=%x tagged=%x other=%x cx=%u/%u mx=%u/%u' "$kernel"
grep -aFq 'T733 thermal: gpio2 checked=%u attempted=%u isolated=%u rc=%d restore=%d' "$kernel"
grep -aFq 'T733 thermal: cell seq=%u rc=%d step=%u shots=%u edges=%u restore=%d quality=%u uv=%u decic=%d' "$kernel"
grep -aFq 'T733 battery: cell seq=%u gauge=%u valid=%u confirmed=%u' "$kernel"
grep -aFq 'T733 power: seq=%u published=%u centic=%d reads=%u/%u tables=%u/%u' "$kernel"
grep -aFq 'T733 charge: seq=%u rc=%d disabled=%u' "$kernel"
grep -aFq 'T733 charge: seq=%u rc=0 mode=%u q4=%u aicl=%u wdt=%u input_ma=%u fast_ma=%u float_mv=%u topoff_ma=%u' "$kernel"
grep -aFq 'T733 BT: stage=%u mapped=%u votes=%d mux=%x' "$kernel"
grep -aFq 'T733 UART7: fw=%x/%x active=%x fifo_off=%u dma=%u tx=%x rx=%x clk=%x/%x' "$kernel"
grep -aFq 'T733 UART7: loop=%x tx=%x/%u/%u rx=%x/%u/%u parity=%x/%x rfr=%x gran=%u sel=%x' "$kernel"
grep -aFq 'T733 UART7: gsi=%x irq=%x enable=%x/%x pending=%x/%x queued=%u/%u water=%u/%u/%u' "$kernel"
grep -aFq 'T733 SER7: parent=%u/%u l=%u alpha=%x post=%u' "$kernel"
grep -aFq 'T733 SER7: check=%u hw=%u cfg=%x m=%x n=%x d=%x' "$kernel"
grep -aFq 'T733 FIFO7: rc=%d step=%u tx=%u rx=%u words=%u tail=%u match=%u idle=%u restored=%u pins=%u' "$kernel"
grep -aFq 'T733 FIFO7: irq=%x/%x cancel=%x abort=%x changes=%x output=%x gating=%x select=%x' "$kernel"
grep -aFq 'T733 BTREQ: rc=%d done=%u refs=%u idle=%u flags=%x other=%x' "$kernel"
grep -aFq 'T733 BTREQ: mode=%u/%u/%u b1=%u/%u b7=%u/%u b8=%u/%u' "$kernel"
grep -aFq 'T733 BTIO: rc=%d step=%u serial=%u baseline=%u low=%u on=%u undo=%d failed=%u released=%u idle=%u pins=%u' "$kernel"
grep -aFq 'T733 BTIO: touched=%x confirmed=%x dropped=%x tagged=%x writes=%u checks=%u same=%x nonzero=%x' "$kernel"
grep -aFq 'T733 BTPWR: rc=%d step=%u serial=%u baseline=%u low=%u on=%u high=%u tried=%u down=%u' "$kernel"
grep -aFq 'T733 BTPWR: touched=%x confirmed=%x dropped=%x tagged=%x writes=%u checks=%u same=%x nonzero=%x' "$kernel"
grep -aFq 'T733 BTPWR: undo=%d failed=%x port=%u released=%u idle=%u pins=%u safe=%u' "$kernel"
grep -aFq 'T733 HCI: rc=%d check=%u setup=%u start=%u step=%u cts=%u tx=%u rx=%u parse=%u' "$kernel"
grep -aFq 'T733 HCI: groups=%u words=%u discard=%u irq=%x/%x cancel=%x abort=%x' "$kernel"
grep -aFq 'T733 HCI: detached=%u restored=%u empty=%u clock=%u gate=%u' "$kernel"
grep -aFq 'T733 HCI: product=%x patch=%x rom=%x soc=%x' "$kernel"
grep -aFq 'T733 BTCAP: rc=%d step=%u op=%x sent=%x done=%x skipped=%x available=%x' "$kernel"
grep -aFq 'T733 BTCAP: rx=%u groups=%u words=%u event=%x credit=%u status=%u parse=%u' "$kernel"
grep -aFq 'T733 BTCAP: hci=%u rev=%x lmp=%u company=%u subver=%x' "$kernel"
grep -aFq 'T733 BTCAP: commands=%u features=%u bredr=%u le=%u ssp=%u' "$kernel"
grep -aFq 'T733 BTCAP: acl=%u/%u sco=%u/%u le=%u/%u' "$kernel"
grep -aFq 'T733 BTCAP: le_features=%u dle=%u phy2=%u coded=%u extadv=%u states=%u' "$kernel"
grep -aFq 'T733 BTCAP: tx=%u/%u rx=%u/%u' "$kernel"
grep -aFq 'T733 SER7: rc=%d step=%u changed=%x/%x pair=%x/%x verified=%u idle=%u restored=%u pins=%u' "$kernel"
grep -aFq 'T733 BTVR: rc=0 io=%u/%u ipa=%u/%u asd=%u/%u' "$kernel"
grep -aFq 'T733 BTPM: rc=0 shared=%u/%u/%u io=%x/%u ipa=%x/%u asd=%x/%u' "$kernel"
grep -aFq 'T733 SE7: stage=%u clock=0 ahb=%x/%x branch=%x cmd=%x cfg=%x m=%x n=%x d=%x' "$kernel"
grep -aFq 'T733 WLAN no_host=%u launch_failed=%u irq_unused=%u pending=%u processor=%u armed=%u dma_off=%u' "$kernel"
grep -q ' _t733_bt_observe$' "$out/logs/symbols.txt"
grep -q ' _t733_bt_se7_votes$' "$out/logs/symbols.txt"
grep -aFq 'T733 WLAN inactive=%u pending=%u processor=%u dma_empty=%u' "$kernel"
grep -aFq 'T733 adc7: pad=%u route=%d cmd=%d ee=%u owner=%u registered=%u read=%u rc=%d enabled=%d' "$kernel"
grep -aFq 'T733 adc7: route rc=' "$kernel"
grep -aFq 'T733 adc7: observation rc=0' "$kernel"
grep -aFq 'T733 thermal: pin=%u rc=0 sub=%x mode=%x vin=%x pull=%x' "$kernel"
grep -aFq 'T733 adc7: irq rc=%d stable=%u' "$kernel"
grep -aFq 'T733 adc7: batch rc=%d step=%u' "$kernel"
grep -aFq 'T733 adc7: input=%x samples=%u quality=%u uv=%u decic=%d' "$kernel"
grep -aFq 'T733 fuel: GPIO host hz=%u timeout-us=%u start=%d restore=%d' "$kernel"
grep -aFq 'T733 battery: quality sample=%u incomplete=%u missing-power=%u' "$kernel"
grep -q ' _t733_tlmm_irq_quiesce$' "$out/logs/symbols.txt"
grep -aFq 'T733 touch: shutdown masked=%u released=%u' "$kernel"
grep -aFq 'T733 battery: shutdown irq=%u masked=%u initialized=%u' "$kernel"
grep -aFq 'T733 shutdown: event=%u radio=%u pen_quiet=%u' "$kernel"
grep -aFq 'T733 BootLog: drain rounds=%u slots=%u idle=%u failed=%u' "$kernel"
for part in 1 2 3 4; do
 grep -aFq "NativeUfs: snapshot=%llu part=$part/4 " "$kernel"
done
grep -q ' _t733_pen_request_stop$' "$out/logs/symbols.txt"
grep -aFq 'T733 display: blank boost worker=' "$kernel"
grep -aFq 'applied=%u latch=%u deferred=%u attempts=%u stale=%u' "$kernel"
grep -aFq 'T733 display: blank epoch=%u gated=%u requested=%u latch=%u deferred=%u' "$kernel"
grep -aFq 'cfgcaps=%u cfgreads=%u' "$kernel"
grep -aFq 'com.apple.private.corewifi' "$kernel"
grep -Fq '/native-t733-systemos-shutdown.patch' "$T733_RESOLVED_TREE/.cache/xnu-patches.list"
grep -Fq 'vfs_setmntsystem(cache_mount);' "$T733_RESOLVED_TREE/.cache/xnu-work/bsd/kern/kern_exec.c"
grep -Fq '/native-t733-defer-swap-until-data.patch' "$T733_RESOLVED_TREE/.cache/xnu-patches.list"
grep -Fq '/native-t733-wlan-discovery.patch' "$T733_RESOLVED_TREE/.cache/xnu-patches.list"
grep -Fq '_t733_wlan_registry_compat' "$out/logs/symbols.txt"
grep -aFq 'T733 WIFI registry stack=' "$kernel"
grep -aFq 'T733 WIFI bsd up=' "$kernel"
grep -aFq 'T733 WIFI failures output=' "$kernel"
grep -aFq 'T733 WIFI reason txdown=%llu txbuf=%llu txother=%llu rxdown=%llu rxbuf=%llu rxinvalid=%llu rxother=%llu' "$kernel"
grep -aFq 'T733 WIFI probe seq=%llu gen=%llu changed=%u leaving=%u iferr=%d checked=%u addrerr=%d local=%u' "$kernel"
grep -aFq 'T733 WIFI traffic tx=%llu rx=%llu txfailed=%llu rxfailed=%llu' "$kernel"
grep -aFq 'T733 WIFI refused discover=%u offer=%u request=%u ack=%u nak=%u arpout=%u arpin=%u' "$kernel"
grep -aFq 'T733 WIFI config media=%u early=%u active=%u failedget=%u error=%d cfgrole=%u mgrrole=%u' "$kernel"
grep -q ' _t733_net_attach$' "$out/logs/symbols.txt"
grep -aFq 'T733 WIFI address association=%u discover=%u offer=%u request=%u ack=%u nak=%u arpout=%u arpin=%u' "$kernel"
grep -aFq 'NativeAdrenoZap: SCM returned function=%x transport=%lld result=%d resumes=%u busy_retries=%u' "$kernel"
cmp rebuild76/wifi/AthDiscovery.h "$T733_RESOLVED_TREE/.cache/xnu-work/bsd/dev/AthDiscovery.h"
grep -Fq '_native_t733_swap_volume_ready' "$out/logs/symbols.txt"
obj="$T733_RESOLVED_TREE/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837"
llvm-nm -u "$obj/osfmk/DEVELOPMENT/vm_compressor_backing_store.o" | grep -Fw '_native_t733_swap_volume_ready'
llvm-nm -u "$obj/bsd/DEVELOPMENT/kern_exec.o" | grep -Fw '_vfs_setmntsystem'
llvm-nm -u "$obj/iokit/DEVELOPMENT/IOUserClient.cpo" | grep -Fw '_t733_wlan_registry_compat'
PYTHONPATH=rebuild76/wifi python3 -B - "$out" "$kernel" <<'PYKERNEL'
import json,sys
from pathlib import Path
from radio_build import verify
from source_inputs import LOCK
out, kernel = map(Path, sys.argv[1:])
work = kernel.parents[1]
current = json.loads((work / 'kernel/kernel.json').read_bytes())
previous = LOCK
for name in ('components','codeless_components','abi_qualified','runtime_qualified','loadable','instruction_relocation_complete'):
    assert current[name] == previous[name], name
selection = json.loads((work / 'tree/.cache/xnu-patch-selection.json').read_bytes())
planned = json.loads((out / 'logs/resolution.json').read_bytes())
assert [Path(row[0]).name for row in selection['patches']] == planned['patches']
assert selection['xnu_commit'] == LOCK['xnu_commit']
assert planned['patches'] == LOCK['patches']
verify(work, out.parent, kernel.read_bytes(), (out / 'logs/symbols.txt').read_text())
print('Verified kernel:', len(current['components']), 'prelink components,', len(selection['patches']), 'patches')
PYKERNEL
if ((kernel_only)); then exit 0; fi
run_stage menu build package
run_stage payload build payload --kernel-arg "t733-build=76b-$tag" --trust-cache "$PWD/rebuild76/trust.bundle" --gpu-addon "$PWD/rebuild76/system.addon" --data-ramdisk "$PWD/device/.cache/inputs/data.dbr"
