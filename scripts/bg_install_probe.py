#!/usr/bin/env python3
"""Repack a BG VPK with fresh title IDs only; installation diagnosis, not a release."""
import copy
import hashlib
import struct
import sys
from zipfile import ZipFile

MAIN, BG = b"VDSC00001", b"TPCBG0010"
PROBE_MAIN, PROBE_BG = b"TPCT00129", b"TPCT00130"

def require(ok, message):
    if not ok:
        raise ValueError(message)

def fields(blob):
    require(len(blob) >= 20 and blob[:4] == b'\0PSF', 'bad SFO')
    _, _, ko, vo, count = struct.unpack_from('<5I', blob)
    require(20+16*count <= ko <= vo <= len(blob), 'bad SFO bounds')
    out = {}
    for i in range(count):
        key, fmt, size, maxsize, pos = struct.unpack_from('<HHIII', blob, 20+16*i)
        end = blob.find(b'\0', ko+key, vo)
        require(ko <= ko+key < vo and end >= ko+key, 'bad key')
        name = blob[ko+key:end].decode('ascii')
        require(name not in out and size <= maxsize and vo+pos+maxsize <= len(blob), 'bad field')
        out[name] = (vo+pos, size, fmt)
    return out

def patch(blob, changes):
    f = fields(blob)
    out = bytearray(blob)
    for key, old, new in changes:
        require(key in f, 'missing '+key)
        pos, n, fmt = f[key]
        require(fmt == 0x0204 and len(old) == len(new), 'bad type/length '+key)
        require(blob[pos:pos+n].rstrip(b'\0') == old, 'unexpected '+key)
        out[pos:pos+len(new)] = new
    return bytes(out)

def content(tid):
    return b'HB0001-'+tid+b'_00-0000000000000000'

def main(src, dst):
    mainpath, bgpath = 'sce_sys/param.sfo', 'sce_sys/param2.sfo'
    with ZipFile(src) as original:
        require(original.testzip() is None, 'source ZIP corrupt')
        names = original.namelist()
        require(len(names)==len(set(names)), 'duplicate member')
        require(not any(n.startswith('sce_sys/package/') for n in names), 'package metadata requires independent regeneration')
        patched = {
            mainpath: patch(original.read(mainpath), [('TITLE_ID',MAIN,PROBE_MAIN), ('CONTENT_ID',content(MAIN),content(PROBE_MAIN))]),
            bgpath: patch(original.read(bgpath), [('TITLE_ID',BG,PROBE_BG), ('CONTENT_ID',content(BG),content(PROBE_BG)), ('INSTALL_DIR_ADDCONT',MAIN,PROBE_MAIN), ('INSTALL_DIR_SAVEDATA',MAIN,PROBE_MAIN)]),
        }
        with ZipFile(dst, 'w') as probe:
            for info in original.infolist():
                data = patched[info.filename] if info.filename in patched else original.read(info)
                probe.writestr(copy.copy(info), data)
        with ZipFile(dst) as probe:
            require(probe.testzip() is None and probe.namelist()==names, 'probe ZIP mismatch')
            for name in names:
                actual = probe.read(name)
                expected = patched[name] if name in patched else original.read(name)
                require(actual == expected, 'unexpected change '+name)
            for name in ('eboot.bin','eboot2.bin'):
                print(name, hashlib.sha256(probe.read(name)).hexdigest(), '(identical to original)')
    print('Installation-only comparison: TPCT00129/TPCT00130; never launch this probe.')

if __name__ == '__main__':
    main(*sys.argv[1:])
