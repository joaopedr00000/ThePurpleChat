#!/usr/bin/env python3
"""Verify the experimental VPK contains a correctly identified BG pair."""
import struct
import sys
from zipfile import ZipFile

def require(condition, message):
    if not condition:
        raise SystemExit(message)

def read_sfo(data):
    require(len(data) >= 20 and data[:4] == b'\x00PSF', "Invalid SFO header")
    _, _, key_off, val_off, count = struct.unpack_from('<5I', data)
    require(20 + count * 16 <= key_off <= val_off <= len(data), "Invalid SFO tables")
    result = {}
    for i in range(count):
        k, fmt, length, maxlen, v = struct.unpack_from('<HHIII', data, 20 + i * 16)
        start = key_off + k
        end = data.find(b'\0', start, val_off)
        require(key_off <= start < val_off and end >= start, "Invalid SFO key")
        require(length <= maxlen and val_off + v + length <= len(data), "Invalid SFO value")
        name = data[start:end].decode('ascii')
        require(name not in result, "Duplicate SFO key")
        result[name] = data[val_off + v:val_off + v + length].rstrip(b'\0').decode('ascii', errors='replace')
    return result

with ZipFile(sys.argv[1]) as z:
    require(z.testzip() is None, "Invalid ZIP")
    require(len(z.namelist()) == len(set(z.namelist())), "Duplicate VPK member")
    for name in ('eboot.bin', 'eboot2.bin'):
        require(z.read(name)[:4] == b'SCE\0', "Invalid SELF: " + name)
    main = read_sfo(z.read('sce_sys/param.sfo'))
    bg = read_sfo(z.read('sce_sys/param2.sfo'))
    require(main.get('TITLE_ID') == 'VDSC00001' and main.get('CATEGORY') == 'gdc', "Incorrect launcher ID/category")
    require(bg.get('TITLE_ID') == 'TPCBG0010' and bg.get('CATEGORY') == 'gdd', "Incorrect service ID/category")
    for name in ('INSTALL_DIR_ADDCONT', 'INSTALL_DIR_SAVEDATA'):
        require(bg.get(name) == 'VDSC00001', "Incorrect service pairing: " + name)
    print("Verified experimental launcher and service pair VDSC00001/TPCBG0010")
