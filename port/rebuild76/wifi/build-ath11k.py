"""Rebuild and audit the isolated Scion ath11k object. No device or partition access."""
from pathlib import Path
import hashlib,os,subprocess as sp,tempfile,tarfile,shutil,sys
here=Path(__file__).resolve().parent
root=here.parents[1]
scion='be1eaeee74525541faaa20f8f4ca77609293f0f6'
xnu='12139d769d5cfce6d2e0c1363d7c4befeff8b5fd'
files={
 'linux-7.0.14.tar.xz':('https://cdn.kernel.org/pub/linux/kernel/v7.x/linux-7.0.14.tar.xz','de9999b784d2293f00d39c62d8f92a08ab8a54bc4e80ffd250a0c09cb07a0f98'),
 'freebsd-15.1-src.txz':('https://download.freebsd.org/releases/amd64/15.1-RELEASE/src.txz','cf5762da53fd52e1eaf0f9ceee9bf58cbe314c821031d0d9ffa76823185a89e1'),
 'scion.tar.gz':('https://codeload.github.com/Scion-Project/scion-kernel/tar.gz/'+scion,'2210832b5fff57e07446083294f741656ff9f36589ff7d643688d815607cbbc7')}
for key,digest in [('lx','1a511f2988adf26a051410443491e192d2e98d81a33dba36dc57057e3f5b4c03'),
                   ('qmi','a9c358f7a797a534c84c77b7f05f43f507345160e72ad366ff739213214f0648'),
                   ('sta','52626084f0b5a7eb236b17f4d26f14bcb73ade581d4d9dacb1fbd6c1abe236c4')]:
    name='bsd/sys/hakios.'+key+'.h'
    files['headers/'+name]=(f'https://raw.githubusercontent.com/Scion-Project/xnu/{xnu}/'+name,digest)
def digest(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def checked(p,want):
    if digest(p)!=want:raise ValueError('Bad hash '+p.name)
def symbols(p,flag):
    return set(sp.check_output(['llvm-nm',flag,'--format=just-symbols',p],text=True).splitlines())
def main():
    os.umask(0o077)
    ld=Path(os.environ['UNIXNU_TOOLCHAIN'])/'CommandLineTools/usr/bin/ld'
    if not os.access(ld,os.X_OK):raise SystemExit('Missing cctools ld64')
    with tempfile.TemporaryDirectory() as t:
        tmp=Path(t)
        cache=Path(sys.argv[1]).resolve() if len(sys.argv)==2 else tmp
        for name,(url,want) in files.items():
            src=cache/name
            if not src.is_file():
                src.parent.mkdir(parents=True,exist_ok=True)
                sp.run(['curl','-fsSL','--max-time','300','--retry','2',url,'-o',src],check=True)
            checked(src,want)
            if name=='scion.tar.gz':
                with tarfile.open(src) as tar:tar.extractall(tmp,filter='data')
            elif name.startswith('headers/'):
                if src!=tmp/name:
                    (tmp/name).parent.mkdir(exist_ok=True,parents=True)
                    shutil.copyfile(src,tmp/name)
        repo=tmp/('scion-kernel-'+scion)
        work=repo/'xnu-deps/build/ath11k'
        work.mkdir(parents=True,exist_ok=True)
        for name in list(files)[:2]:
            src=tmp/name if (tmp/name).exists() else cache/name
            (work/name).symlink_to(src)
        script=repo/'tools/mk-ath11k.sh'
        checked(script,'7d5abc0c9d35a24054114c2f6943c7de636cb3434375e715a8d702126fae5bd2')
        code=script.read_text().replace('source "$ROOT/xnu-env.sh"','XNU_SRC=$ROOT/../headers')
        code=code.replace('LD=$ROOT/xnu-deps/host/bin/ld64','LD='+str(ld))
        code=code.replace('arm64-apple-ios16.5','arm64-apple-ios17.0').replace(' & done','; done')
        script.write_text(code)
        sp.run(['bash',script,'fetch'],cwd=repo,check=True)
        linux=work/'src/ath11k/qmi.c'
        bus=repo/'wifi/lx/src/lx_bus.c'
        checked(linux,'3c560fd52bde408aa2f879902bdad973b52aeac588999ef49e54e0b1436e6d67')
        hal=linux.with_name('hal.c')
        checked(hal,'96a976547c6b56ff8ddb76c9b873b3d218c78e84333a5baffc094ec3ff81884e')
        checked(bus,'aa64208cf4b4d98ed271cb536b033c9802a1146269975e108d0e213798c7984e')
        checked(repo/'wifi/lx/src/lx_80211.c','96eff7bc65a5654fb7493a2dca9b3f388ba126c68f694a7473258a296814dd2f')
        patch=here/'ath11k-t733.patch'
        sp.run(['patch','--batch','--fuzz=0','-p1','-i',patch],cwd=repo,check=True)
        if 'bar_addr_va =' in linux.read_text() or 'bus.mission = mode ==' in bus.read_text():
            raise ValueError('Unsafe register timing')
        if 't733_bind_shadow(ab, srng, srng_config, ring_num)' not in hal.read_text():
            raise ValueError('Missing deferred WCN6750 shadow pointer binding')
        sp.run(['bash',script],cwd=repo,check=True)
        out=work/'out'
        if (out/'stubs.txt').read_text().strip():raise ValueError('Unexpected unresolved driver calls')
        obj=out/'ath11k.o'
        missing=sorted(s for s in symbols(obj,'-u') if s.startswith(('_hakios_','_lx_os_','_qmi_')))
        dst=here/'ath11k-host'
        dst.mkdir(exist_ok=True)
        if len(missing)!=44 or not {'_lx_os_tx_feedback','_lx_os_join_channel_allowed','_lx_os_wlfw_quiesce','_lx_os_map_registers','_lx_os_regs_begin','_lx_os_regs_end'}<=set(missing):raise ValueError('Unexpected imports')
        shutil.copyfile(obj,dst/obj.name)
        (dst/'source.patch.sha256').write_text(digest(patch)+'\n')
        (dst/'missing-wpss.txt').write_text(''.join(x+'\n' for x in missing))
        (dst/'SHA256SUMS').write_text(digest(obj)+'  ath11k.o\n')
        print(f'Isolated object only. {len(missing)} imports need wpss adapters.')
if __name__=='__main__':main()
