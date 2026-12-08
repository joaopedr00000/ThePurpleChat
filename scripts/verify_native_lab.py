import sys,struct
from zipfile import ZipFile
def sfo(d):
 assert d[:4]==b'\0PSF'
 _,_,ko,vo,n=struct.unpack_from('<5I',d)
 out={}
 for i in range(n):
  k,f,l,m,v=struct.unpack_from('<HHIII',d,20+16*i)
  key=d[ko+k:d.index(b'\0',ko+k,vo)].decode()
  out[key]=d[vo+v:vo+v+l].rstrip(b'\0') if f!=0x404 else struct.unpack_from('<I',d,vo+v)[0]
 return out
with ZipFile(sys.argv[1]) as z:
 assert z.testzip() is None and len(z.namelist())==len(set(z.namelist()))
 for f in ('eboot.bin','eboot2.bin'):assert z.read(f)[:4]==b'SCE\0'
 a,b=sfo(z.read('sce_sys/param.sfo')),sfo(z.read('sce_sys/param2.sfo'))
 assert a['TITLE_ID']==b'TPCBG0011' and a['CATEGORY']==b'gdc'
 assert b['TITLE_ID']==b'TPCBG0012' and b['CATEGORY']==b'gdd'
 assert a['ATTRIBUTE']==16814080 and b['ATTRIBUTE']==528384
 assert a['APP_VER']==b['APP_VER']==b'01.69'
 for k in ('INSTALL_DIR_ADDCONT','INSTALL_DIR_SAVEDATA'):assert b[k]==b'TPCBG0011'
 assert not any(x.startswith('data/plugins/') for x in z.namelist())
 pcm=z.read("data/sounds/message.pcm")
 assert 1920<=len(pcm)<=48000*2*3 and len(pcm)%1920==0
 peak=max(abs(x[0]) for x in struct.iter_unpack("<h",pcm))
 assert peak>=1024, "Message notification has insufficient PCM amplitude"
 print("Verified message PCM bytes/peak",len(pcm),peak)
 print("Verified independent native background pair, no SceShell plugins")
