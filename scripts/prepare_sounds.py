#!/usr/bin/env python3
"""Decode user supplied notification samples once at build time, not on Vita."""
from pathlib import Path
import subprocess, math, struct
root=Path(__file__).resolve().parent.parent
out=root/"assets/sounds"
out.mkdir(parents=True,exist_ok=True)
for name in ("mute","unmute","message","join","leave","ring","ringback"):
    source=out/(name+".mp3")
    target=out/(name+".pcm")
    if source.exists():
        subprocess.run(["ffmpeg","-v","error","-y","-i",str(source),"-ac","1","-ar","48000","-c:a","pcm_s16le","-f","s16le",str(target)],check=True)
    elif name=="ringback":
        # Original temporary ringback: soft dual-tone, then a pause.
        rate=48000
        samples=[]
        for i in range(rate*3):
            t=i/rate
            env=max(0,min(1,t/.025,(.8-t)/.025)) if t<.8 else 0
            samples.append(int(2200*env*(math.sin(2*math.pi*440*t)+math.sin(2*math.pi*480*t))))
        target.write_bytes(struct.pack("<"+"h"*len(samples),*samples))
    else:
        raise SystemExit("Missing sample: "+str(source))
    data=target.read_bytes()
    if not data or len(data)%2: raise SystemExit("Invalid PCM: "+name)
    target.write_bytes(data+bytes((-len(data))%1920))
    print(name, target.stat().st_size)
