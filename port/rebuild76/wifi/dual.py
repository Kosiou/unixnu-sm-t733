"""Preserve the installed 76b profile, then add one separate opt-in kernel using UniXNU's FAT writer."""
from pathlib import Path
from radio_versions import CURRENT, RADIO, SYSTEM_PATCH, SWAP_PATCH, WLAN_PATCH, board_options
import json, os, shutil, subprocess as sp, sys, tempfile, tomllib

if not __debug__:
    sys.exit('Assertions required')
os.umask(0o077)
verify_existing = sys.argv[1:2] == ['--verify-existing']
if verify_existing:
    del sys.argv[1]
root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root/'core/scripts'))
from unixnu.payload import check_args, write_volume
build = root/'device/build'
from radio_versions import TAG
from source_inputs import LOCK
if sys.argv[1:] != [TAG] or CURRENT < 87:
    sys.exit('usage: dual.py [--verify-existing] ' + TAG)
version = CURRENT
candidate = build/f'wpss{version:02d}'
radio=version in RADIO
probe_arg = 't733-wlan=1' if radio else f't733-wpss-probe={version}'
build_arg = f't733-build=76b-wpss{version:02d}'
work, = (candidate/'gts7fewifi').glob('*/gts7fewifi')
old = root/'private/76b'
stock = old/'payload.img'
layout = tomllib.loads((root/'device/package/data-layout.toml').read_text())
u = layout['userdata']
assert (u['fat_offset'],u['fat_bytes']) == (8948<<20,512<<20)
assert u['fat_offset'] + u['fat_bytes'] == u['image_bytes'] < layout['persistent_data']['offset']
assert json.loads((candidate/'logs/inputs.json').read_bytes())['main'] == sp.check_output(
    ['git','-C',root,'rev-parse','HEAD'],text=True).strip()
trial = work/'payload/payload.img'
dest = candidate/'dual.img'
if verify_existing:
    assert dest.is_file() and not dest.is_symlink()
    assert sp.check_output(['sha256sum',dest],text=True).split()[0] == (candidate/'verified').read_text().strip()
else:
    assert not dest.exists() and not dest.is_symlink()
assert stock.stat().st_size == trial.stat().st_size == 512*1024**2
orig = json.loads((old/'kernel.json').read_text())
generated = json.loads((work/'kernel/kernel.json').read_text())
assert orig['components'] == generated['components']
assert orig['codeless_components'] == generated['codeless_components']
for name in ['early_security_initializers', 'module_entrypoints']:
    assert orig[name].keys() == generated[name].keys()
for name in ['abi_qualified','runtime_qualified','loadable','instruction_relocation_complete']:
    assert orig[name] == generated[name]
def patches(p):
    manifest = json.loads((p/'tree/.cache/xnu-patch-selection.json').read_text())
    return manifest['xnu_commit'], [Path(entry[0]).name for entry in manifest['patches']]
commit,expected_patches=LOCK['xnu_commit'],LOCK['patches']
if version>=33:
    assert SYSTEM_PATCH in expected_patches
    source=work/'tree/.cache/xnu-work/bsd/kern/kern_exec.c'
    assert source.read_bytes().count(b'vfs_setmntsystem(cache_mount);')==1
if version>=36:
    assert SWAP_PATCH in expected_patches
    owner=source.read_bytes()
    assert owner.count(b'os_atomic_store(&native_owner_data_status, error, release);')==1
    assert owner.count(b'os_atomic_load(&native_owner_data_status, acquire) == 0;')==1
    vm=work/'tree/.cache/xnu-work/osfmk/vm/vm_compressor_backing_store.c'
    assert vm.read_bytes().count(b'native_t733_swap_volume_ready()')==3
if version>=40:
    assert WLAN_PATCH in expected_patches
    client=(work/'tree/.cache/xnu-work/iokit/Kernel/IOUserClient.cpp').read_bytes()
    assert client.count(b't733_wlan_registry_compat(NULL, "IONetworkInterface")')==1
    assert client.count(b't733_wlan_registry_compat(object, className)')==1
    assert b'OSDynamicCast(IOServiceCompatibility, object)' in client
assert (commit,expected_patches)==patches(work)

print('Same XNU revision,',len(expected_patches),'expected patches in order and',len(generated['components']),'components')

def unpack(image, path):
    sp.run(['fsck.fat','-n',image],check=True,stdout=sp.DEVNULL)
    path.mkdir()
    sp.run(['mcopy','-s','-i',image,'::/EFI',path],check=True)
    return path/'EFI/UniXNU'

def compare(a,b):
    sp.run(['cmp','--',a,b],check=True)

def config(path):
    return tomllib.loads((path/'unixnu.toml').read_text())

def filelist(path):
    return sorted(f.relative_to(path) for f in path.rglob('*') if f.is_file())

with tempfile.TemporaryDirectory(dir=candidate) as td:
    tmp = Path(td)
    src = unpack(stock,tmp/'stage')
    new = unpack(trial,tmp/'trial')
    assert filelist(src)==filelist(new)
    base = config(src)
    assert base['boot']['default']=='xnu' and base['entry'][0]['id']=='xnu'
    assert base['entry'][0]['title']=='Boot UniXNU'
    entry, = [e for e in config(new)['entry'] if e['id']=='xnu-wpss-probe']
    assert entry['type']=='xnu' and entry['initrd']==base['entry'][0]['initrd']
    assert entry['path']=='Payloads/kernel.macho'
    assert set(entry)=={'id','title','type','path','initrd','args'}
    assert entry['title']=='T733 WiFi passive'
    args=entry['args'].split()
    assert args.count(probe_arg)==1
    assert args.count(build_arg)==1
    if version>=20: assert args.count('t733-usb-return=1')==1
    normalized=[v for v in args if v!=probe_arg and not (version>=20 and v=='t733-usb-return=1')]
    if version>=46:
        for option in ('t733-pen=2' if version>=48 else 't733-pen=1','t733-blank-boost=1'):
            assert normalized.count(option)==1
            normalized.remove(option)
    if version>=50:
        original=(src/'Payloads/kernel.macho').read_bytes()
        for key,value in board_options(version):
            assert normalized.count(key+'='+value)==1
            normalized.remove(key+'='+value)
            assert not any(v.startswith(key) for v in normalized)
            assert key.encode()+b'\0' not in original
    normalized[normalized.index(build_arg)]='t733-build=system-t733-76b-linux-02'
    assert normalized==base['entry'][0]['args'].split()
    assert check_args(args)==entry['args']
    entry['path']='Payloads/wpss.macho'
    for p in [src,new]:
        compare(p/entry['initrd'], root/'rebuild76/data.dbr')
        compare(p/'Payloads/kernel.macho.trustcache',root/'rebuild76/trust.bundle')
        compare(p/'Payloads/kernel.macho.gpuaddon',root/'rebuild76/system.addon')
    compare(src/'Payloads/kernel.macho',old/'kernel.macho')
    compare(new/'Payloads/kernel.macho',work/'kernel/kernel.macho')
    symbols=sp.check_output(['llvm-nm',new/'Payloads/kernel.macho'],text=True)
    if version>=36:
        assert '_native_t733_swap_volume_ready' in symbols.split()
    assert ('_t733_wpss_start' in symbols)==(version<22)
    if version>=20:
        assert all(sym in symbols for sym in ('_t733_return_commit','_return_worker','_native_ufs_shutdown_complete','_reboot_kernel','_cchmac','_ccsha256_di'))
        kernel=(new/'Payloads/kernel.macho').read_bytes()
        key=(candidate/'return.key').read_bytes()
        assert len(key)==32 and kernel.count(key)==1 and key not in (old/'kernel.macho').read_bytes()
        assert b'T733 RETURN accepted' in kernel and b'T733 RETURN SDAM status=' in kernel
        assert b'T733 WPSS19' not in kernel
        import radio_build
        assert (work/'tree/.cache/xnu-work/bsd/dev/Return.h').read_bytes()==radio_build.return_header(version)
        if radio:
            # An independent private key archive survives clean source clones.
            history=root/'private/return-keys'
            assert history.is_dir() and not history.is_symlink()
            for i in range(20,version):
                previous=history/f'wpss{i}.key'
                assert previous.is_file() and not previous.is_symlink()
                assert not previous.stat().st_mode & 0o077
                prior=previous.read_bytes()
                assert len(prior)==32 and key!=prior
            assert not (candidate/'return.key').is_symlink()
            from runpy import run_path
            packed,_=run_path(str(Path(__file__).parent.parent/'sensors/adsp_image.py'))['read_private']()
            assert packed not in (src/'Payloads/kernel.macho').read_bytes()
            assert not (candidate/'return.key').stat().st_mode & 0o077
            assert not any(a.startswith('t733-wpss-probe') for a in args)
            radio_build.verify(work,build,kernel,symbols)
            if version>=32:assert b'T733 WLAN return_ready=%u' in kernel
            if version>=31:
                assert b'T733 WLAN step=%u warnings=%u errors=%u unknown=%u closed=%u early=%u wire=%u pending=%u' in kernel
                assert b'failed to connect to HTC:' in kernel
            print('PASS reserved bank, gated USB and full local wireless driver including stock firmware')
        del kernel
    for suffix in ('','.adt','.trustcache','.gpuaddon'):
        fresh=new/('Payloads/kernel.macho'+suffix)
        staged=src/(entry['path']+suffix)
        if radio and suffix=='.adt':
            from wlan_adt import paired_tree,parse,WLAN
            original=(src/('Payloads/kernel.macho'+suffix)).read_bytes()
            assert WLAN not in parse(original)
            staged.write_bytes(paired_tree(fresh.read_bytes()))
            assert WLAN in parse(staged.read_bytes())
            assert (src/('Payloads/kernel.macho'+suffix)).read_bytes()==original
        else:
            shutil.copyfile(fresh,staged)
    menu=src/'unixnu.toml'
    first, other=menu.read_text().split('[[entry]]\n',2)[1:]
    prefix=menu.read_text().split('[[entry]]\n',1)[0]
    block=''.join(f'{k} = {json.dumps(v)}\n' for k,v in entry.items())
    menu.write_text(prefix+'[[entry]]\n'+first+'[[entry]]\n'+block+'[[entry]]\n'+other)
    expected=config(src)
    assert expected['entry'].pop(1)==entry and expected==base
    image=dest if verify_existing else tmp/'dual.img'
    if not verify_existing:
        write_volume(tmp/'stage',image,'T733ESP',512)
    back=unpack(image,tmp/'readback')
    assert filelist(src)==filelist(back)
    for p in filelist(src):
        compare(src/p,back/p)
    assert image.stat().st_size==stock.stat().st_size
    if not verify_existing:
        image.rename(dest)
        (candidate/'verified').write_text(sp.check_output(['sha256sum',dest],text=True).split()[0]+'\n')
    print('PASS full FAT readback. Default 76b preserved. Second entry:',entry['title'])
