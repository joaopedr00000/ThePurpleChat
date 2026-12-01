import sys
from zipfile import ZipFile
with ZipFile(sys.argv[1]) as z:
    for name in ("VitaPartyBridge","VitaPartyQuickMenu"):
        p=f"data/plugins/{name}.suprx"
        d=z.read(p)
        assert d[:4]==b"SCE\0" and len(d)>512, p
        print("Verified bundled experimental module:", p, len(d))
    assert "eboot2.bin" not in z.namelist()
