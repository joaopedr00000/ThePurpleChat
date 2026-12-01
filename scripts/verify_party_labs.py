import sys
import hashlib
from zipfile import ZipFile
with ZipFile(sys.argv[1]) as z:
    for name in ("VitaPartyBridge","VitaPartyQuickMenu"):
        p=f"data/plugins/{name}.suprx"
        d=z.read(p)
        assert d[:4]==b"SCE\0" and len(d)>512, p
        print("Verified bundled experimental module:", p, len(d))
    sums=z.read("data/plugins/QMR-SHA256SUMS").decode().splitlines()
    assert len(sums)==2
    for name,size in (("QuickMenuReborn.suprx",14234),("qmr_plugin.rco",7728)):
        data=z.read("data/plugins/"+name)
        assert len(data)==size and any(line==hashlib.sha256(data).hexdigest()+"  "+name for line in sums),name
        print("Verified bundled QMR dependency:",name,len(data))
    assert z.read("data/plugins/QuickMenuReborn.suprx")[:4]==b"SCE\0"
    core=z.read("data/plugins/VitaPartyVoice.suprx")
    assert core[:4]==b"SCE\0" and 512<len(core)<16*1024*1024
    print("Verified real voice core:",len(core))
    assert "eboot2.bin" not in z.namelist()
