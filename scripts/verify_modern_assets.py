#!/usr/bin/env python3
"""Fail a build if the approved modern artwork or outgoing-call sound is missing or changed."""
from pathlib import Path
from zipfile import ZipFile
import hashlib, sys
root=Path(__file__).resolve().parent
manifest=dict((name,digest) for digest,name in (line.split("  ",1) for line in (root/"approved_assets.sha256").read_text().splitlines() if line))
names=[name for name in manifest if name.startswith("sce_sys/") or name=="data/sounds/ringback.pcm"]
if len(names)!=6:
    raise SystemExit("Incomplete branding manifest")
with ZipFile(sys.argv[1]) as z:
    if z.testzip() or len(z.namelist())!=len(set(z.namelist())):
        raise SystemExit("Invalid VPK")
    for name in names:
        if name not in z.namelist() or hashlib.sha256(z.read(name)).hexdigest()!=manifest[name]:
            raise SystemExit("Approved asset missing or changed: "+name)
        print("Verified:",name)
