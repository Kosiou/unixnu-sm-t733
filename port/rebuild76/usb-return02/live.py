"""Read-only PMK8350 checks on the paired T733 in recovery."""
from pathlib import Path
import runpy,subprocess,struct,sys
if not __debug__: raise SystemExit('assertions required')
t=runpy.run_path('twrp-usb.py')
serial,bus=t['target']()
def read(path):
    return subprocess.check_output(['adb','-s',serial,'exec-out','cat',path],timeout=6)
def cells(path):
    b=read(path)
    return struct.unpack('>'+str(len(b)//4)+'I',b)
dt='/sys/firmware/devicetree/base/soc'
pmic=dt+'/qcom,spmi@c440000/qcom,pmk8350@0'
sdam=pmic+'/sdam@7100'
reason=sdam+'/restart@48'
client=dt+'/reboot_reason'
assert cells(pmic+'/reg')==(0,0) and cells(sdam+'/reg')==(0x7100,)
assert read(sdam+'/compatible').split(b'\0')[0]==b'qcom,spmi-sdam'
assert cells(reason+'/reg')==(0x48,1) and cells(reason+'/bits')==(1,7)
assert cells(reason+'/phandle')==(cells(client+'/nvmem-cells')[0],)
assert read(client+'/nvmem-cell-names').split(b'\0')[0]==b'restart_reason'
assert read(client+'/compatible').split(b'\0')[0]==b'qcom,reboot-reason'
provider='/sys/bus/nvmem/devices/nvmem0'
assert t['adb']('-s',serial,'shell','readlink','-f',provider+'/of_node')==sdam
v,=read(provider+'/restart')
print('LIVE PMK8350 SDAM2, first cell restart_reason, bits 1..7, value',v)
if sys.argv[1:]==['--before-write']: assert v in (0,0x14)
