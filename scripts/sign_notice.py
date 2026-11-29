#!/usr/bin/env python3
"""Sign a predefined startup advisory using an offline Ed25519 key."""
import argparse, pathlib, subprocess, tempfile, time
p=argparse.ArgumentParser()
p.add_argument("level", choices=("clear","advisory","warning"))
p.add_argument("--private-key", required=True, type=pathlib.Path)
p.add_argument("--hours", type=int, default=24)
p.add_argument("--output", type=pathlib.Path, default=pathlib.Path("notices/current.signed"))
a=p.parse_args()
if not 1<=a.hours<=48: p.error("Validity must be 1–48 hours")
repo=pathlib.Path(__file__).resolve().parents[1]
if a.private_key.resolve().is_relative_to(repo): p.error("Keep the private key outside the repository")
now=int(time.time())
level={"clear":0,"advisory":1,"warning":2}[a.level]
payload=f"TPC-NOTICE-1\n{level}\n{now:010d}\n{now+a.hours*3600:010d}\n".encode("ascii")
with tempfile.TemporaryDirectory() as tmp:
    src=pathlib.Path(tmp)/"payload"; src.write_bytes(payload)
    sig=subprocess.check_output(["openssl","pkeyutl","-sign","-rawin","-inkey",str(a.private_key),"-in",str(src)])
if len(sig)!=64: raise SystemExit("Expected 64-byte Ed25519 signature")
a.output.parent.mkdir(parents=True,exist_ok=True)
a.output.write_bytes(payload+sig.hex().encode("ascii")+b"\n")
print(a.output)
