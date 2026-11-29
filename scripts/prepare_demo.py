#!/usr/bin/env python3
"""Generate original synthetic offline sample media; no remote downloads."""
from pathlib import Path
import subprocess, math, wave, struct
out=Path("assets/demo")
out.mkdir(parents=True,exist_ok=True)
def ff(*args):
    subprocess.run(["ffmpeg","-hide_banner","-loglevel","error","-y",*args],check=True)
def jpg(name,w,h,fn):
    p=out/(name+".ppm")
    with p.open("wb") as f:
        f.write(f"P6\n{w} {h}\n255\n".encode())
        f.write(bytes(v for y in range(h) for x in range(w) for v in fn(x,y)))
    ff("-i",str(p),"-frames:v","1","-threads","1",str(out/(name+".jpg")))
    p.unlink()
colors=[(109,85,220),(52,154,193),(236,126,88),(186,92,161),(63,167,122)]
for i,c in enumerate(colors,1):
    def person(x,y,c=c):
        if (x-64)**2+(y-43)**2<24**2 or ((x-64)/44)**2+((y-104)/38)**2<1:
            return (230,235,250)
        return tuple(min(255,v+y//9) for v in c)
    jpg(f"avatar{i}",128,128,person)
def scene(x,y):
    # Stylized handheld and purple landscape, original artwork.
    if 45<x<435 and 48<y<224:
        if 111<x<369 and 62<y<210:
            return (64+x//8,38+y//4,130+y//3)
        if (x-80)**2+(y-126)**2<17**2 or (x-399)**2+(y-126)**2<17**2:return (155,166,188)
        return (26,30,45)
    return (30+y//5,23+y//8,62+x//7)
jpg("sample",480,272,scene)
with wave.open(str(out/"sample.wav"),"wb") as f:
    f.setnchannels(1);f.setsampwidth(2);f.setframerate(16000)
    f.writeframes(b"".join(struct.pack("<h",int(2300*math.sin(2*math.pi*(330+110*(i//8000%3))*i/16000)*min(1,i/1600,(48000-i)/1600))) for i in range(48000)))
ff("-loop","1","-framerate","15","-i",str(out/"sample.jpg"),"-i",str(out/"sample.wav"),"-t","3","-c:v","libx264","-profile:v","baseline","-level","3.0","-pix_fmt","yuv420p","-threads","1","-c:a","aac","-ac","1","-ar","48000","-movflags","+faststart",str(out/"sample.mp4"))
