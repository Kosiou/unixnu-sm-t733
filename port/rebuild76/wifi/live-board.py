"""Check the running T733 device tree against the saved vendor DTB without changing GPIO or SMMU."""
from pathlib import Path
import runpy,struct,subprocess as sp
from board import root,report,symbol,dtb
if not __debug__: raise SystemExit('Assertions required')
t=runpy.run_path(str(root/'twrp-usb.py'))
serial,bus=t['target']()
def read(node):
    return sp.check_output(['adb','-s',serial,'exec-out','cat','/sys/firmware/devicetree/base'+node],timeout=5)
def words(node):
    return tuple(v[0] for v in struct.iter_unpack('>I',read(node)))
def compare(name,keys):
    path=symbol(name)
    for k in keys.split():
        b=sp.check_output(['fdtget','-t','bx',dtb,path,k],text=True)
        assert bytes(int(x,16) for x in b.split())==read(path+'/'+k),k
    print('PASS',name,len(keys.split()),'properties')
m=report()
compare('icnss2','''compatible reg reg-names iommus interrupts qcom,iommu-geometry qcom,iommu-dma-addr-pool
qcom,wlan-msa-fixed-region qcom,cmd_db_name qcom,iommu-dma dma-coherent qcom,vdd-cx-mx-config
qcom,vdd-1.8-xo-config qcom,vdd-1.3-rfa-config''')
compare('apps_smmu','reg dma-coherent qcom,use-3-lvl-tables qcom,skip-init phandle')
ctrl='/soc/pinctrl@f000000'
handle,=words(ctrl+'/phandle')
cable='/soc/rome_cable/'
assert b'samsung,rome_cable' in read(cable+'compatible').split(b'\0')
for i in (1,2):
    assert words(cable+'wlan_cable_wifi_'+str(i))==(handle,17+i,0)
assert read(ctrl+'/rome_cable_default/pins').split(b'\0')==[b'gpio18',b'gpio19',b'']
assert t['target']()==(serial,bus)
print('PASS cable inputs GPIO 18 and 19, levels not sampled. WLAN DMA',m['dma_pool'],'SID',m['stream_id'],'mask',m['stream_mask'])
