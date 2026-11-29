#!/usr/bin/env python3
"""CycloneDX inventory of actual vendored and VitaSDK linked libraries.
Unknown versions are explicit; this is not a clean vulnerability verdict."""
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import subprocess

root = Path(__file__).resolve().parents[1]
sdk = Path(os.environ.get("VITASDK", "/usr/local/vitasdk"))
components = []
def component(name, files, version=None, provenance=None):
    files = sorted(set(p for p in files if p.is_file()))
    c = {"type": "library", "name": name, "bom-ref": name}
    if version:
        c["version"] = version
    c["properties"] = [
        {"name": "vd:version-status", "value": "identified" if version else "unknown"},
        {"name": "vd:provenance", "value": provenance or "VitaSDK portlib"},
    ]
    for p in files:
        digest = hashlib.sha256(p.read_bytes()).hexdigest()
        c["properties"].append({"name": "vd:sha256:" + p.name, "value": digest})
    if not files:
        c["properties"].append({"name": "vd:artifact-status", "value": "not found in this build environment"})
    components.append(c)

tls = root / "third_party/mbedtls"
tag = re.search(r'MBEDTLS_TAG="([^"]+)"', (root/"scripts/build_tls.sh").read_text())
component("mbedtls", list((tls/"lib").glob("*.a")), tag.group(1).lstrip("v") if tag else None, "vendored static archives; build script tag")
component("mlspp", list((root/"third_party/mlspp/lib").glob("*.a")), provenance="vendored source/static archive; upstream revision not established")
for name, file in [("stb_image", "stb_image.h"), ("qrcodegen","qrcodegen.c")]:
    p=root/"third_party"/file
    v=None
    if p.exists() and name=="stb_image":
        m=re.search(r'stb_image - v([0-9.]+)', p.read_text(errors="replace")[:2000])
        if m: v=m.group(1)
    component(name,[p],v,"vendored source")
for name, libs, pcs in [
    ("jansson",["jansson"],["jansson"]),("opus",["opus"],["opus"]),
    ("vita2d",["vita2d"],["vita2d"]),("freetype",["freetype"],["freetype2"]),
    ("libpng",["png","png16"],["libpng","libpng16"]),("libjpeg",["jpeg"],["libjpeg"]),
    ("libwebp",["webp","webpdemux"],["libwebp"]),("zlib",["z"],["zlib"]),
    ("bzip2",["bz2"],["bzip2"]),("pthread",["pthread"],["pthread"]),
    ("speexdsp",["speexdsp"],["speexdsp"]),("libsodium",["sodium"],["libsodium"])
]:
    paths=[p for lib in libs for p in sdk.glob("arm-vita-eabi/**/lib"+lib+".a")]
    version=None
    for pc in pcs:
        for f in sdk.glob("arm-vita-eabi/**/"+pc+".pc"):
            m=re.search(r'^Version:\s*(.+)$',f.read_text(errors="replace"),re.M)
            if m: version=m.group(1).strip();break
        if version: break
    component(name,paths,version)
commit=subprocess.check_output(["git","-c",f"safe.directory={root}","rev-parse","HEAD"],cwd=root,text=True).strip()
bom={"bomFormat":"CycloneDX","specVersion":"1.5","version":1,
     "metadata":{"component":{"type":"application","name":"ThePurpleChat","version":commit,"bom-ref":"thepurplechat"}},
     "components":components}
Path(sys.argv[1]).write_text(json.dumps(bom,indent=2)+"\n")
