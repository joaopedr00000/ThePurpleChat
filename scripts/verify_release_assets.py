#!/usr/bin/env python3
"""Verify approved assets, or restore them from a verified previous VPK.
Usage: python scripts/verify_release_assets.py output.vpk [--reference approved.vpk]
No publication or GitHub upload is performed.
"""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import hashlib, argparse, tempfile, os

manifest = Path(__file__).with_name("approved_assets.sha256")
expected = {name: digest for digest,name in (line.split("  ",1) for line in manifest.read_text().splitlines() if line)}
def check(z):
    if z.testzip(): raise SystemExit("Invalid VPK CRC")
    names=z.namelist()
    if len(names)!=len(set(names)): raise SystemExit("Duplicate VPK entries")
    wrong=[name for name,digest in expected.items() if name not in names or hashlib.sha256(z.read(name)).hexdigest()!=digest]
    return wrong

p=argparse.ArgumentParser()
p.add_argument("vpk",type=Path)
p.add_argument("--reference",type=Path)
a=p.parse_args()
if a.reference:
    with ZipFile(a.reference) as ref:
        wrong=check(ref)
        if wrong: raise SystemExit("Unapproved reference: "+", ".join(wrong))
        replacement={n:ref.read(n) for n in expected}
    fd,temp=tempfile.mkstemp(suffix=".vpk",dir=a.vpk.parent)
    os.close(fd)
    try:
        with ZipFile(a.vpk) as src, ZipFile(temp,"w",ZIP_DEFLATED) as dst:
            if src.testzip() or len(src.namelist())!=len(set(src.namelist())): raise SystemExit("Invalid input VPK")
            for info in src.infolist():
                if info.filename not in replacement: dst.writestr(info,src.read(info.filename))
            for n,v in replacement.items(): dst.writestr(n,v)
        with ZipFile(temp) as out:
            if check(out): raise SystemExit("Asset restoration failed")
        os.replace(temp,a.vpk)
    finally:
        if os.path.exists(temp): os.unlink(temp)
with ZipFile(a.vpk) as z:
    wrong=check(z)
    if wrong: raise SystemExit("Do not publish: "+", ".join(wrong))
print("All 12 approved assets verified")
