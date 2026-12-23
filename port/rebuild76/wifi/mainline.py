"""Prepare and read back a private FAT with one current WPSS kernel. No device I/O."""
from pathlib import Path
from radio_versions import CURRENT, RADIO, SYSTEM_PATCH, SWAP_PATCH, WLAN_PATCH, board_options
import json, os, subprocess as sp, sys, tempfile, tomllib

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
    sys.exit('usage: mainline.py [--verify-existing] ' + TAG)
version = CURRENT
candidate = build/f'wpss{version:02d}'
assert version in RADIO
work, = (candidate/'gts7fewifi').glob('*/gts7fewifi')
layout = tomllib.loads((root/'device/package/data-layout.toml').read_text())
u = layout['userdata']
assert (u['fat_offset'],u['fat_bytes']) == (8948<<20,512<<20)
assert u['fat_offset'] + u['fat_bytes'] == u['image_bytes'] < layout['persistent_data']['offset']
assert json.loads((candidate/'logs/inputs.json').read_bytes())['main'] == sp.check_output(
    ['git','-C',root,'rev-parse','HEAD'],text=True).strip()
trial = work/'payload/payload.img'
dest = candidate/'mainline.img'
if verify_existing:
    assert dest.is_file() and not dest.is_symlink()
    assert sp.check_output(['sha256sum',dest],text=True).split()[0] == (candidate/'verified').read_text().strip()
else:
    assert not dest.exists() and not dest.is_symlink()
assert trial.is_file() and not trial.is_symlink() and trial.stat().st_size == u['fat_bytes']
generated = json.loads((work/'kernel/kernel.json').read_text())
for name in ('components','codeless_components','abi_qualified','runtime_qualified','loadable','instruction_relocation_complete'):
    assert LOCK[name] == generated[name], name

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
    new = unpack(trial,tmp/'stage')
    menu = new/'unixnu.toml'
    parsed = config(new)
    assert parsed['boot'] == {'default':'xnu','timeout':-1}
    entry, = [e for e in parsed['entry'] if e['id']=='xnu']
    assert parsed['entry'][0] == entry
    assert [e['id'] for e in parsed['entry'] if e['type']=='xnu' and e['id']!='install']==['xnu']
    assert set(entry) == {'id','title','type','path','initrd','args'}
    assert entry['type']=='xnu' and entry['path']=='Payloads/kernel.macho'
    assert entry['initrd']=='Payloads/scratch-data.img'
    args=entry['args'].split()
    required = ['t733-usb-return=1','t733-wlan=1','t733-pen=2','t733-blank-boost=1',
                't733-build='+TAG, *(k+'='+v for k,v in board_options(version))]
    for option in required:
        key = option.partition('=')[0]
        assert [a for a in args if a.partition('=')[0]==key] == [option]
    assert check_args(args)==entry['args']
    assert not any(a.startswith(('t733-wpss-probe','sheng-data-reset')) for a in args)
    # Do not ship an installation or data-reset action in the paired image.
    blocks=menu.read_text().split('[[entry]]\n')
    assert len(blocks)==len(parsed['entry'])+1
    keep=[blocks[0]]
    expected=[]
    for e,block in zip(parsed['entry'],blocks[1:]):
        if e['id']=='install':
            continue
        if e['type']=='xnu':
            assert e['path']==entry['path'] and e['initrd']==entry['initrd']
        assert e['id']!='xnu-wpss-probe' and 'sheng-data-reset' not in block
        expected.append(e)
        keep.append(block)
    parsed['entry']=expected
    menu.write_text('[[entry]]\n'.join(keep))
    assert config(new)==parsed
    payload=new/'Payloads'
    compare(new/entry['initrd'],root/'rebuild76/data.dbr')
    compare(payload/'kernel.macho.trustcache',root/'rebuild76/trust.bundle')
    compare(payload/'kernel.macho.gpuaddon',root/'rebuild76/system.addon')
    compare(payload/'kernel.macho',work/'kernel/kernel.macho')
    assert list(payload.glob('*.macho'))==[payload/'kernel.macho']
    symbols=sp.check_output(['llvm-nm',payload/'kernel.macho'],text=True)
    assert '_native_t733_swap_volume_ready' in symbols.split()
    assert '_t733_wpss_start' not in symbols
    assert all(sym in symbols for sym in ('_t733_return_commit','_return_worker','_native_ufs_shutdown_complete','_reboot_kernel','_cchmac','_ccsha256_di'))
    kernel=(payload/'kernel.macho').read_bytes()
    secret=candidate/'return.key'
    assert secret.is_file() and not secret.is_symlink() and not secret.stat().st_mode & 0o077
    key=secret.read_bytes()
    assert len(key)==32 and kernel.count(key)==1
    assert b'T733 RETURN accepted' in kernel and b'T733 RETURN SDAM status=' in kernel
    assert b'T733 WPSS19' not in kernel
    import radio_build
    assert (work/'tree/.cache/xnu-work/bsd/dev/Return.h').read_bytes()==radio_build.return_header(version)
    history=root/'private/return-keys'
    assert history.is_dir() and not history.is_symlink()
    for prior in history.glob('*.key'):
        assert prior.is_file() and not prior.is_symlink() and not prior.stat().st_mode & 0o077
        previous=prior.read_bytes()
        assert len(previous)==32 and key!=previous
    radio_build.verify(work,build,kernel,symbols)
    assert b'T733 WLAN return_ready=%u' in kernel
    assert b'T733 WLAN step=%u warnings=%u errors=%u unknown=%u closed=%u early=%u wire=%u pending=%u' in kernel
    assert b'failed to connect to HTC:' in kernel
    del kernel
    from wlan_adt import paired_tree,parse,WLAN
    adt=payload/'kernel.macho.adt'
    adt.write_bytes(paired_tree(adt.read_bytes()))
    assert WLAN in parse(adt.read_bytes())
    image=dest if verify_existing else tmp/'mainline.img'
    if not verify_existing:
        write_volume(tmp/'stage',image,'T733ESP',512)
    back=unpack(image,tmp/'readback')
    assert filelist(new)==filelist(back)
    for p in filelist(new):
        compare(new/p,back/p)
    assert image.stat().st_size==u['fat_bytes']
    if not verify_existing:
        image.rename(dest)
        with (candidate/'verified').open('x') as stamp:
            stamp.write(sp.check_output(['sha256sum',dest],text=True).split()[0]+'\n')
    print('PASS single-kernel FAT readback',TAG)
