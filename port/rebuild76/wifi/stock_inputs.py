"""Check the exact local Samsung files and assemble them in a private temporary directory."""
import subprocess as sp
def stage(here,tmp,version):
    if not __debug__: raise SystemExit("Assertions required")
    vendor=here/'T733XXS9DYF1'
    sp.run(['sha256sum','--strict','--quiet','-c','SHA256SUMS'],cwd=vendor,check=True)
    fw=vendor/'firmware'
    blobs=[(fw/f'wpss.b{i:02d}').read_bytes() for i in range(8)]
    mdt=(fw/'wpss.mdt').read_bytes()
    assert mdt==blobs[0]+blobs[1] and len(mdt)<=8192
    content=b''.join(blobs)
    (tmp/'stock.bin').write_bytes(content)
    (tmp/'FirmwareInfo.h').write_text(
        'static constexpr uint32_t mdtSize=%d,stockSize=%d,blobSizes[8]={%s};' %
        (len(mdt),len(content),','.join(str(len(b)) for b in blobs)))
    (tmp/'stock.S').write_text('.section __TEXT,__const\n.p2align 12\n.globl _wpss_stock\n_wpss_stock:\n.incbin "stock.bin"\n')
    if version>=18:
        import hashlib
        data=(fw/'qca6750/regdb.bin').read_bytes()
        assert len(data)==24278 and hashlib.sha256(data).hexdigest()=='3a40ca784b6045fd4faba3768ad95c44a2275323855386132439af4eeb90ad40'
        (tmp/'regdb.bin').write_bytes(data)
        with (tmp/'stock.S').open('a') as f:
            f.write('.p2align 4\n.globl _wpss_regdb\n_wpss_regdb:\n.incbin "regdb.bin"\n')
    if version==20:
        bdf=(fw/'qca6750/bdwlan.elf').read_bytes()
        assert len(bdf)==59900 and hashlib.sha256(bdf).hexdigest()=='36a818689bbfb794253223f04e0ccfa80a9fb7bfc0077f856be412f71180bcec'
        (tmp/'bdf.bin').write_bytes(bdf)
        with (tmp/'stock.S').open('a') as f:
            f.write('.p2align 4\n.globl _wpss_bdf\n_wpss_bdf:\n.incbin "bdf.bin"\n')
    sp.run(['clang','--target=arm64-apple-ios17.0','-c','stock.S','-o','stock.o'],cwd=tmp,check=True)
