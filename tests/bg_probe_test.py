import importlib.util
import struct
import tempfile
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
spec=importlib.util.spec_from_file_location('probe','scripts/bg_install_probe.py')
p=importlib.util.module_from_spec(spec);spec.loader.exec_module(p)
def sfo(fields):
    keys=b'';values=b'';entries=[]
    for k,v in fields.items():
        value=v+b'\0';pad=(-len(value))%4
        entries.append(struct.pack('<HHIII',len(keys),0x0204,len(value),len(value)+pad,len(values)))
        keys+=k.encode()+b'\0';values+=value+b'\0'*pad
    ko=20+16*len(entries);vo=ko+len(keys)
    return struct.pack('<5I',0x46535000,0x101,ko,vo,len(entries))+b''.join(entries)+keys+values
with tempfile.TemporaryDirectory() as d:
    src=Path(d)/'a.vpk';dst=Path(d)/'b.vpk'
    with ZipFile(src,'w',compression=ZIP_DEFLATED) as z:
        z.writestr('sce_sys/param.sfo',sfo({'TITLE_ID':p.MAIN,'CONTENT_ID':p.content(p.MAIN)}))
        z.writestr('sce_sys/param2.sfo',sfo({'TITLE_ID':p.BG,'CONTENT_ID':p.content(p.BG),'INSTALL_DIR_ADDCONT':p.MAIN,'INSTALL_DIR_SAVEDATA':p.MAIN}))
        z.writestr('eboot.bin',b'SCE\0'+b'A'*1234)
        z.writestr('eboot2.bin',b'SCE\0'+bytes(range(256))*17)
        z.writestr('data/test',b'other data'*701)
    p.main(src,dst)
    with ZipFile(src) as a,ZipFile(dst) as b:
        assert a.read('eboot.bin')==b.read('eboot.bin')
        assert a.read('eboot2.bin')==b.read('eboot2.bin')
        assert p.PROBE_MAIN in b.read('sce_sys/param.sfo')
