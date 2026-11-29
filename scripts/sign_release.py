#!/usr/bin/env python3
"""Sign the exact VPK release manifest with an offline Ed25519 key."""
import argparse
import hashlib
import pathlib
import re
import subprocess

p = argparse.ArgumentParser()
p.add_argument("vpk", type=pathlib.Path)
p.add_argument("version", help="APP_VER, e.g. 01.15")
p.add_argument("--private-key", type=pathlib.Path, required=True)
a = p.parse_args()
if a.vpk.name not in ("VitaDiscord-standard.vpk", "VitaDiscord-voice-experimental.vpk"):
    p.error("Unexpected VPK filename")
if not re.fullmatch(r"[0-9]{2}\.[0-9]{2}", a.version):
    p.error("Invalid version")
if not 0 < a.vpk.stat().st_size <= 24 * 1024 * 1024:
    p.error("Invalid size")
repo = pathlib.Path(__file__).resolve().parents[1]
if a.private_key.resolve().is_relative_to(repo):
    p.error("Keep the signing private key outside the repository")
data = a.vpk.read_bytes()
manifest = a.vpk.with_name(a.vpk.name + ".manifest")
sig = a.vpk.with_name(a.vpk.name + ".sig")
manifest.write_bytes(("VitaDiscord-release-v1\napp=VDSC00001\n"
    f"version={a.version}\nasset={a.vpk.name}\nsize={len(data)}\n"
    f"sha256={hashlib.sha256(data).hexdigest()}\n").encode("ascii"))
subprocess.run(["openssl", "pkeyutl", "-sign", "-rawin", "-inkey", str(a.private_key),
                "-in", str(manifest), "-out", str(sig)], check=True)
if sig.stat().st_size != 64:
    raise SystemExit("Expected a raw Ed25519 signature of 64 bytes")
print(manifest, sig)
