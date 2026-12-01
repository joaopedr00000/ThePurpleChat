import struct,sys
from verify_version import expected_version
expected = expected_version()
from zipfile import ZipFile
with ZipFile(sys.argv[1]) as z:
    assert z.testzip() is None
    assert len(z.namelist()) == len(set(z.namelist()))
    assert z.read('eboot.bin')[:4] == b'SCE\0'
    assert 'eboot2.bin' not in z.namelist() and 'sce_sys/param2.sfo' not in z.namelist()
    d=z.read('sce_sys/param.sfo')
    assert d[:4]==b'\0PSF'
    _,_,ko,vo,n=struct.unpack_from('<5I',d)
    assert 20+16*n<=ko<=vo<=len(d)
    kv={}
    for i in range(n):
        k,f,l,m,v=struct.unpack_from('<HHIII',d,20+16*i)
        e=d.find(b'\0',ko+k,vo)
        assert e>=ko+k and l<=m and vo+v+l<=len(d)
        kv[d[ko+k:e].decode()]=d[vo+v:vo+v+l].rstrip(b'\0')
    assert kv['TITLE_ID']==b'VDSC00001'
    assert kv['CATEGORY']==b'gd',kv['CATEGORY']
    assert kv['APP_VER']==expected.encode('ascii'), (kv['APP_VER'], expected)
    print(f'Verified standard upgrade package: VDSC00001 gd {expected}, no secondary app')
