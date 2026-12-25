#!/usr/bin/env python3
"""Local-only Studio -> PRAC/ASTI experimental theme. Requires Pillow."""
import argparse, io, json, struct, zipfile, re, shutil, tempfile
from pathlib import Path, PurePosixPath
from PIL import Image
STATES=('idle','music','sleep','tap','action')
def require(v,msg):
    if not v:raise ValueError(msg)
def safe(s):
    p=PurePosixPath(s)
    require(isinstance(s,str) and re.fullmatch(r'[A-Za-z0-9_./-]+',s) and not p.is_absolute() and p.as_posix()==s and not {'..','.'}.intersection(p.parts),'unsafe resource path')
    return s
class Pack:
    def __init__(self,p):
        self.p=Path(p);self.z=None
        if self.p.is_file():
            self.z=zipfile.ZipFile(self.p)
            entries=[i for i in self.z.infolist() if not i.is_dir()]
            require(len(entries)<=4096 and len(set(i.filename for i in entries))==len(entries),'invalid zip directory')
            for i in entries:safe(i.filename);require(i.file_size<=8*1024*1024,'oversized zip entry')
            names=[i.filename for i in entries if PurePosixPath(i.filename).name=='theme.json'];require(len(names)==1,'expected one theme.json')
            self.prefix=names[0][:-10]
        else:require(self.p.is_dir(),'missing pack')
    def read(self,s):
        safe(s)
        if self.z:return self.z.read(self.prefix+s)
        p=(self.p/s).resolve();require(p.is_relative_to(self.p.resolve()) and p.is_file() and p.stat().st_size<=8*1024*1024,'invalid file '+s);return p.read_bytes()
    def close(self):
        if self.z:self.z.close()
def image(pack,path,mode,size):
    with Image.open(io.BytesIO(pack.read(path))) as im:
        require(im.format=='PNG' and im.mode==mode and im.size==size,'invalid frame '+path)
        im.load();return im.copy()
def asti(im):
    rgba=im.convert('RGBA');w,h=im.size
    data=bytearray(w*h*2)
    for i,(r,g,b,a) in enumerate(rgba.getdata()):
        v=((r>>3)<<11)|((g>>2)<<5)|(b>>3);struct.pack_into('<H',data,i*2,v)
    cf=3
    if im.mode=='RGBA':data.extend(rgba.getchannel('A').tobytes());cf=4
    return struct.pack('<4sHHHBBI',b'ASTI',1,w,h,cf,0,len(data))+data
def integer(v,lo,hi):
    require(type(v) is int and lo<=v<=hi,'integer coordinate out of bounds');return v
def pair(v,lo,hi):
    require(isinstance(v,list) and len(v)==2,'expected pair');return [integer(x,lo,hi) for x in v]
def convert(p,out):
    out=Path(out).resolve();require(not out.exists(),'output already exists')
    source=Path(p).resolve();require(not(source.is_dir() and out.is_relative_to(source)),'output must be outside source')
    pack=Pack(p);temp=None
    try:
        m=json.loads(pack.read('theme.json'))
        require(m['schema']=='prismos-animation-studio/1' and m['screen']==[460,460] and m['pixel_format']=='RGBA8888 PNG','invalid Studio schema/profile')
        require(set(m['layers'])=={'person','pet'},'experiment needs two actors')
        require(set(m['backgrounds'])=={'day','night'},'two backgrounds required')
        out.parent.mkdir(parents=True,exist_ok=True);temp=Path(tempfile.mkdtemp(prefix='.fairy-',dir=out.parent))
        for k in ('day','night'):(temp/(k+'.asti')).write_bytes(asti(image(pack,m['backgrounds'][k],'RGB',(460,460))))
        header=bytearray(struct.pack('<4sHHHBB',b'PRAC',1,460,460,2,5));report={'schema':'PRAC/1','actors':{}}
        for slot,key in enumerate(('person','pet')):
            l=m['layers'][key];require(l['visible'] is True,'both actors must be visible')
            x,y=pair(l['position'],0,460);fps=l['fps'];require(isinstance(fps,(int,float)) and not isinstance(fps,bool) and fps==int(fps) and 1<=fps<=20,'integer FPS 1..20 required')
            header.extend(struct.pack('<hhB3x',x,y,int(fps)));count=0;largest=0
            for state,name in enumerate(STATES):
                action=l['state_actions'].get(name,l['state_actions'].get('idle'));require(action in l['actions'],'missing mapped action '+name)
                a=l['actions'][action];ax,ay=pair(a['anchor'],-460,460);seq=a['frames'];require(1<=len(seq)<=256,'frame count outside 1..256')
                w,h=pair(seq[0]['size'],1,256)
                header.extend(struct.pack('<HHHhh',w,h,len(seq),ax,ay))
                for i,f in enumerate(seq):
                    require(f['size']==[w,h],'action canvas differs between frames')
                    (temp/f'a{slot}_{state}_{i:03}.asti').write_bytes(asti(image(pack,f['file'],'RGBA',(w,h))))
                count+=len(seq);largest=max(largest,w*h*3)
            report['actors'][key]={'role':l['role'],'fps':int(fps),'mapped_frames':count,'max_frame_bytes':largest}
        require(len(header)==128,'internal PRAC header size')
        (temp/'scene.prac').write_bytes(header);(temp/'prepare_report.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf8');temp.rename(out);temp=None
        print(json.dumps(report,ensure_ascii=False,indent=2))
    finally:
        pack.close()
        if temp:shutil.rmtree(temp,ignore_errors=True)
def main():
    a=argparse.ArgumentParser();a.add_argument('source');a.add_argument('--out',required=True);v=a.parse_args();convert(v.source,v.out)
if __name__=='__main__':main()
