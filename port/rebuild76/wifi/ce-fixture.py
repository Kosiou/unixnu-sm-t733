"""Derive a host test vector from the compiled WCN6750 target and Linux 7.0.14 ring layout."""
from pathlib import Path
import re, struct, subprocess as sp
def build(source,driver,out,checked):
    for name,h in {
        'hal.c':'96a976547c6b56ff8ddb76c9b873b3d218c78e84333a5baffc094ec3ff81884e',
        'hal.h':'acc729053c09f6120f13e6fa452ffa5223e7b98680fe15c5f38486240780a509',
        'ce.c':'4e97917f2478531f00377d7ecaabed601021284b9c79635a8216651222aa129e',
        'hw.c':'b84c11bfa5ec3ea12b6908c30453a9c2b8efc09226c2091d3203ae8ac6a7a1df',
        'core.c':'89f618dc1986bd1e218b38c4555a4dd19c160c3ad38681dfb9f85324a983266f'
    }.items():checked(source/name,h)
    raw=driver.read_bytes()
    assert struct.unpack_from('<II',raw)==(0xfeedfacf,0x100000c)
    sym=sp.check_output(['llvm-nm',driver],text=True)
    def rows(name,count,stride,take):
        addr=int(re.search(r'^([0-9a-f]+) s _ath11k_target_'+name+'_wlan_qca6390$',sym,re.M)[1],16)
        # Mach-O object, LC_SEGMENT_64. Read only the file-backed const section.
        assert struct.unpack_from('<I',raw,32)[0]==25
        for k in range(struct.unpack_from('<I',raw,32+64)[0]):
            section,seg,vm,size,off=struct.unpack_from('<16s16sQQI',raw,32+72+k*80)
            if vm<=addr and addr+count*stride*4<=vm+size:
                assert section.rstrip(b'\0')==b'__const' and seg.rstrip(b'\0')==b'__TEXT'
                return [struct.unpack_from('<%dI'%take,raw,off+addr-vm+i*stride*4) for i in range(count)]
        raise ValueError(name)
    pipes=rows('ce_config',9,6,5)
    services=rows('service_to_ce_map',14,3,3)
    def fields(file,anchor):
        text=(source/file).read_text().split(anchor,1)[1].split('\n};',1)[0]
        return {k:int(v,0) for k,v in re.findall(r'\.(\w+)\s*=\s*(0x[0-9a-fA-F]+|[0-9]+),',text)},text
    reg,_=fields('hw.c','struct ath11k_hw_regs wcn6750_regs = {')
    _,host=fields('ce.c','struct ce_attr ath11k_host_ce_config_qca6390[] = {')
    _,rings=fields('hal.c','struct hal_srng_config hw_srng_config_template[] = {')
    defs={k:int(v,0) for k,v in re.findall(r'^#define\s+(HAL_\w+)[ \t]+(0x[0-9a-fA-F]+|[0-9]+)\b',(source/'hal.h').read_text(),re.M)}
    # hal.c computes HP + stride * ring, plus four bytes for a destination TP.
    # WCN6750 has no separate CE mapping. LMAC rings are excluded.
    reo,tcl,wbm=[defs['HAL_SEQ_WCSS_UMAC_'+unit+'_REG'] for unit in ['REO','TCL','WBM']]
    def r(key):return reg['hal_'+key]
    def h(key):return defs['HAL_'+key]
    non_ce=[
        (reo+r('reo1_ring_hp'),r('reo2_ring_hp')-r('reo1_ring_hp')),
        (reo+r('reo_tcl_ring_hp'),0),(reo+r('sw2reo_ring_hp'),0),
        (reo+r('reo_cmd_ring_hp'),0),(reo+r('reo_status_hp'),0),
        (tcl+h('TCL1_RING_HP'),h('TCL2_RING_HP')-h('TCL1_RING_HP')),
        (tcl+h('TCL_RING_HP'),0),(tcl+h('TCL_STATUS_RING_HP'),0),
        (wbm+h('WBM_IDLE_LINK_RING_HP'),0),(wbm+h('WBM_RELEASE_RING_HP'),0),
        (wbm+h('WBM0_RELEASE_RING_HP'),h('WBM1_RELEASE_RING_HP')-h('WBM0_RELEASE_RING_HP'))]
    shadow=[]
    cases=[]
    def case(start,stride,number,delta):
        cases.append((start,stride,number,int(bool(delta))))
        shadow.append(start+number*stride+delta)
    for part in rings.split('{ /* ')[1:]:
        if part.startswith('CE_') or re.search(r'\.lmac_ring\s*=\s*true',part):continue
        start,stride=non_ce.pop(0)
        n=int(re.search(r'\.max_rings\s*=\s*(\d+)',part)[1])
        delta=h('OFFSET_FROM_HP_TO_TP') if 'HAL_SRNG_DIR_DST' in part else 0
        for i in range(n):case(start,stride,i,delta)
    assert not non_ce and len(shadow)==20
    entries=re.findall(r'\.src_nentries\s*=\s*(\d+).*?\.dest_nentries\s*=\s*(\d+)',host,re.S)
    assert len(entries)==9
    def ce(i,side,offset,delta=0):
        a,b=[r('seq_wcss_umac_ce%d_%s_reg'%(j,side)) for j in (0,1)]
        case(a+h(offset),b-a,i,delta)
    for i,(src,dst) in enumerate(entries):
        if int(src):ce(i,'src','CE_DST_RING_HP')
        if int(dst):
            ce(i,'dst','CE_DST_RING_HP')
            ce(i,'dst','CE_DST_STATUS_RING_HP',h('OFFSET_FROM_HP_TO_TP'))
    assert len(shadow)==30 and len(set(shadow))==30
    data=bytearray(b'\x10\x03\0WIN')
    for tag,values in [(17,pipes),(18,services),(20,[(v,) for v in shadow])]:
        body=bytes([len(values)])+b''.join(struct.pack('<%dI'%len(row),*row) for row in values)
        data+=struct.pack('<BH',tag,len(body))+body
    (out/'ce-fixture.h').write_text('// Generated Linux test vector only\nstatic const unsigned char linux_cfg[]={'+','.join(map(str,data))+'};\n')
    (out/'shadow-cases.h').write_text('// Linux SRNG setup inputs, host test only\n'+
        ''.join('{%d,%d,%d,%d},\n'%row for row in cases))
    print('Linux WCN6750 fixture:',len(data),'bytes,',len(shadow),'shadow registers')
    return shadow
