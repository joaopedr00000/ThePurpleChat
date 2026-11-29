#!/usr/bin/env python3
"""Decode the committed notification samples once at build time, not on Vita."""
from pathlib import Path
import subprocess, hashlib
root=Path(__file__).resolve().parent.parent
out=root/"assets/sounds"
out.mkdir(parents=True,exist_ok=True)
for name in ("mute","unmute","message","join","leave","ring","ringback"):
    source=out/(name+".mp3")
    target=out/(name+".pcm")
    if not source.is_file():
        raise SystemExit("Missing approved sample: "+str(source)+" (no synthetic fallback)")
    if name=="ringback" and hashlib.sha256(source.read_bytes()).hexdigest()!="7b9a1d76822c6684e1cc6c4bbae58b24ee92acc6969113e81a7fe0240788fa7f":
        raise SystemExit("Outgoing call sample differs from the approved original")
    subprocess.run(["ffmpeg","-v","error","-y","-i",str(source),"-ac","1","-ar","48000","-c:a","pcm_s16le","-f","s16le",str(target)],check=True)
    data=target.read_bytes()
    if not data or len(data)%2:
        raise SystemExit("Invalid PCM: "+name)
    target.write_bytes(data+bytes((-len(data))%1920))
    print(name, target.stat().st_size)
