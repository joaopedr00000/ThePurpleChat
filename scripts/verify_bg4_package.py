#!/usr/bin/env python3
"""Verify the experimental VPK contains a correctly identified BG pair."""
import struct
import sys
from verify_version import expected_version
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
        raw = data[val_off + v:val_off + v + length]
        if fmt == 0x0404:
            require(length == 4 and maxlen == 4, "Invalid DWORD: " + name)
            result[name] = struct.unpack('<I', raw)[0]
        else:
            result[name] = raw.rstrip(b'\0').decode('ascii', errors='replace')
    return result

expected = expected_version()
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
    for manifest, tid, attr in ((main, 'VDSC00001', 16814080), (bg, 'TPCBG0010', 528384)):
        require(manifest.get('CONTENT_ID') == 'HB0001-' + tid + '_00-0000000000000000', "Invalid content ID: " + tid)
        require(manifest.get('ATTRIBUTE') == attr, "Invalid ATTRIBUTE: " + tid)
        require(manifest.get('ATTRIBUTE2') == 0, "Unexpected enlarged memory request: " + tid)
        require(manifest.get('APP_VER') == expected, "Incorrect version: " + tid)
        require(manifest.get('PARENTAL_LEVEL') == 1, "Incorrect parental level: " + tid)
    require(main.get('ATTRIBUTE_MINOR') == 17, "Incorrect launcher minor attribute")
    require(main.get('PSP2_DISP_VER') == '03.600' and main.get('PSP2_SYSTEM_VER') == 56623104, "Incorrect launcher firmware fields")
    expected_bg_keys = {'APP_VER','ATTRIBUTE','ATTRIBUTE2','CATEGORY','CONTENT_ID','INSTALL_DIR_ADDCONT','INSTALL_DIR_SAVEDATA','PARENTAL_LEVEL','REGION_DENY','SAVEDATA_MAX_SIZE','STITLE','TITLE','TITLE_ID','VERSION'}
    require(set(bg) == expected_bg_keys, "Unexpected secondary SFO fields: " + str(sorted(set(bg)^expected_bg_keys)))
    require(bg.get('REGION_DENY') == 0 and bg.get('SAVEDATA_MAX_SIZE') == 1048576 and bg.get('VERSION') == '01.00', "Incorrect service storage/version metadata")
    print("Verified experimental VPK pair VDSC00001/TPCBG0010, distinct content IDs, no enlarged memory")
