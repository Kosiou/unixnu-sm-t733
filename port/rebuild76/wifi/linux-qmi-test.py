"""Build host-only QMI fixtures from exactly the ath11k source we compile."""
from pathlib import Path
from radio_versions import BRIDGE
import re,runpy,subprocess as sp,tarfile
here=Path(__file__).resolve().parent
cfg=runpy.run_path(str(here/'build-ath11k.py'))
root=cfg['root']
cache=root/'work/wifi-refs'
prefix='linux-7.0.14/drivers/net/wireless/ath/ath11k/'
out=root/'device/build'/BRIDGE
source=cache/prefix
if not (source/'hal.c').is_file():
    source=out/'linux-qmi'
    source.mkdir(exist_ok=True)
    name='linux-7.0.14.tar.xz'
    file=cache/name
    url,digest=cfg['files'][name]
    if not file.exists():sp.run(['curl','-fsSL','--max-time','300',url,'-o',file],check=True)
    cfg['checked'](file,digest)
    sp.run(['tar','xJf',file,'-C',source,'--strip-components='+str(prefix.count('/')),*[prefix+x for x in ['qmi.c','qmi.h','hal.c','hal.h','ce.c','hw.c','core.c','pcic.h']]],check=True)
cfg['checked'](source/'qmi.c','3c560fd52bde408aa2f879902bdad973b52aeac588999ef49e54e0b1436e6d67')
cfg['checked'](source/'qmi.h','9d6014eb4720185fe82887fb200243e90da6cce312a2cd6959c260b648d36285')
header=(source/'qmi.h').read_text()
code=(source/'qmi.c').read_text()
def block(s,key):
    i=s.index(key)
    return s[i:s.index('\n};',i)+3]+'\n'
names=['ce_tgt_pipe_cfg_s','ce_svc_pipe_cfg_s','shadow_reg_cfg_s','shadow_reg_v2_cfg_s']
names.extend(x+'_req_msg' for x in ['ind_register','host_cap','cap','device_info','bdf_download','wlan_ini','wlan_cfg','wlan_mode'])
generated=['// SPDX-License-Identifier: BSD-3-Clause-Clear','// Generated from pinned Linux 7.0.14 qmi.c and qmi.h, host tests only.',
           'typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32, __le32;']
generated.extend(re.findall(r'^#define QMI_WL(?:AN)?FW_MAX_(?:NUM_|DATA_|STR_).*?V01\s+\d+$',header,re.M))
for tag in ['pipedir','cal_temp_id']:
    generated.append(block(header,'enum qmi_wlanfw_'+tag+'_enum_v01 {'))
for name in names:
    name='qmi_wlanfw_'+name+'_v01'
    generated.append(block(header,'struct '+name+' {'))
    generated.append(block(code,'static const struct qmi_elem_info '+name+'_ei[] = {'))
for name in ['qmi_wlanfw_fw_ready','qmi_wlanfw_cold_boot_cal_done','qmi_wlfw_fw_init_done']:
    generated.append(block(code,'static const struct qmi_elem_info '+name+'_ind_msg_v01_ei[] = {'))
(out/'linux_messages.h').write_text('\n'.join(generated))

runpy.run_path(str(here/'ce-fixture.py'))['build'](source,here/'ath11k-host/ath11k.o',out,cfg['checked'])

# Compile Linux and Scion functions from the driver sources. Only patch host copies.
hal=out/'shadow-hal.c'
hal.write_bytes((source/'hal.c').read_bytes())
patch=here/'ath11k-t733.patch'
cfg['checked'](patch,(here/'ath11k-host/source.patch.sha256').read_text().strip())
part=patch.read_text().split('--- a/xnu-deps/build/ath11k/src/ath11k/hal.c\n',1)[1]
sp.run(['patch','--batch','--silent','--fuzz=0',hal],check=True,text=True,
       input='--- hal.c\n'+part.split('\n--- a/',1)[0].rstrip('\n')+'\n')
code=hal.read_text()
assert 'ab->hw_rev == ATH11K_HW_WCN6750_HW10 && !srng_config->lmac_ring &&' in code
header=(source/'hal.h').read_text()
def function(text,name):
    start=text.index(name)
    return text[start:text.index('\n}',start)+2]
generated=[header[header.index('#define HAL_SHADOW_BASE_ADDR'):header.index('#define HAL_SEQ_WCSS_UMAC_CE0_DST_REG')]]
generated.append(re.search(r'^#define HAL_SRNG_FLAGS_LMAC_RING\s+0x80000000$',header,re.M)[0])
pcic=source/'pcic.h'
if not pcic.exists():
    file=cache/'linux-7.0.14.tar.xz'
    cfg['checked'](file,cfg['files'][file.name][1])
    pci=sp.check_output(['tar','-xJOf',file,prefix+'pcic.h']).decode()
else:
    pci=pcic.read_text()
for macro,value in [('START','0x80000'),('RANGE_MASK','GENMASK(18, 0)')]:
    generated.append(re.search(r'^#define ATH11K_PCI_WINDOW_'+macro+r'\s+'+re.escape(value)+'$',pci,re.M)[0])
bus=out/'shadow-bus.c'
with tarfile.open(cache/'scion.tar.gz') as archive:
    bus.write_bytes(archive.extractfile('scion-kernel-'+cfg['scion']+'/wifi/lx/src/lx_bus.c').read())
cfg['checked'](bus,'aa64208cf4b4d98ed271cb536b033c9802a1146269975e108d0e213798c7984e')
part=patch.read_text().split('--- a/wifi/lx/src/lx_bus.c\n',1)[1]
sp.run(['patch','--batch','--silent','--fuzz=0',bus],check=True,text=True,
       input='--- lx_bus.c\n'+part.split('\n--- a/',1)[0].rstrip('\n')+'\n')
bus_code=bus.read_text()
for name in ('static u32\nwindow(', 'static bool\nrefused(', 'int\nlx_t733_confirm_mission(', 'static void\nbus_write32('):
    body=function(bus_code,name)
    if name.endswith('bus_write32('):
        # Host-only fence. iowrite32 below writes plain RAM.
        fence='__asm __volatile("dsb sy");'
        assert body.count(fence)==1 and 'lx_os_regs_begin(ab->mem, off)' in body
        body=body.replace(fence,'__atomic_thread_fence(__ATOMIC_SEQ_CST);')
    generated.append(body)
for name in ('static int t733_bind_shadow(', 'int ath11k_hal_srng_update_shadow_config(',
             'void ath11k_hal_srng_access_end(', 'void ath11k_hal_srng_shadow_update_hp_tp('):
    generated.append(function(code,name))
(out/'shadow-hal.h').write_text('\n'.join(generated)+'\n')
