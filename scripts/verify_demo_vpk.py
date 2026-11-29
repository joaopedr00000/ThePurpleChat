import sys,zipfile
with zipfile.ZipFile(sys.argv[1]) as z:
    names=set(z.namelist())
    for p in ("sample.jpg","sample.wav","sample.mp4",*(f"avatar{i}.jpg" for i in range(1,6))):
        assert "data/demo/"+p in names,p
    sfo=z.read("sce_sys/param.sfo")
    assert b"TPCD00001" in sfo and b"VDSC00001" not in sfo
    assert "eboot.bin" in names
print("Demo title ID and local assets verified")
