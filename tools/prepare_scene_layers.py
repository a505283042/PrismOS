#!/usr/bin/env python3
"""Compile editable JSON into local PRSC/1. Never modifies the source theme.

No Pillow required for a manifest that references existing ASTI or shadow
primitives. Pillow is needed only for explicitly supplied overlay PNGs.
"""
import argparse
import json
import re
import shutil
import struct
import tempfile
from pathlib import Path

HEADER=struct.Struct('<4sHHHBBI')
RECORD=struct.Struct('<BBBBhhHHI48s48s')
KINDS={'background':1,'actor':2,'image':3,'shadow':4}
VISIBILITY={'day':1,'night':2,'both':3}
BUDGET=768*1024

def require(ok,msg):
    if not ok:raise ValueError(msg)

def number(value,lo,hi,label):
    require(type(value) is int and lo<=value<=hi,f'{label}: expected integer {lo}..{hi}')
    return value

def pair(value,lo,hi,label):
    require(isinstance(value,list) and len(value)==2,f'{label}: expected pair')
    return [number(v,lo,hi,label) for v in value]

def safe(value):
    require(isinstance(value,str) and 0<len(value.encode('utf-8'))<48 and
            re.fullmatch(r'[A-Za-z0-9_./-]+',value) and
            all(p not in ('','.','..') for p in value.split('/')),'invalid relative asset name')
    return value

def source_file(root,name):
    p=(root/name).resolve()
    require(p.is_relative_to(root.resolve()) and p.is_file(),f'missing or unsafe asset: {name}')
    return p

def check_asti(path,w,h,cf):
    size=16+w*h*(3 if cf==4 else 2)
    require(path.stat().st_size==size,f'wrong size: {path.name}')
    with path.open('rb') as f:raw=f.read(16)
    require(struct.unpack('<4sHHHBBI',raw)==(b'ASTI',1,w,h,cf,0,size-16),f'bad ASTI: {path.name}')

def prac(source):
    raw=source_file(source,'scene.prac').read_bytes()
    require(len(raw)==128 and struct.unpack_from('<4sHHHBB',raw)==(b'PRAC',1,460,460,2,5),'invalid PRAC/1')
    result=[]
    for k in range(2):
        off=12+k*58;x,y,fps=struct.unpack_from('<hhB',raw,off)
        require(0<=x<=460 and 0<=y<=460 and 1<=fps<=20 and raw[off+5:off+8]==b'\0'*3,'invalid actor')
        clips=[]
        for state in range(5):
            w,h,count,ax,ay=struct.unpack_from('<HHHhh',raw,off+8+10*state)
            require(1<=w<=256 and 1<=h<=256 and 1<=count<=256 and -460<=ax<=460 and -460<=ay<=460,'invalid clip')
            clips.append((w,h,count))
        result.append({'position':[x,y],'clips':clips})
    return result

def default_layout(actors,shadows=False):
    layers=[{'type':'background','day':'day.asti','night':'night.asti'}]
    if shadows:
        for k,a in enumerate(actors):
            x,y=a['position'];w,h=(64,12) if k==0 else (34,8)
            layers.append({'type':'shadow','position':[x-w//2,y-h+3],'size':[w,h],
                           'color':'#16291f','opacity':55 if k==0 else 45})
    layers.extend({'type':'actor','slot':k,'position':a['position'],'prefix':f'a{k}'} for k,a in enumerate(actors))
    return {'schema':'prismos-scene/1','screen':[460,460],'layers':layers}

def png_to_asti(path,dest,w,h):
    from PIL import Image
    require(path.stat().st_size<=8*1024*1024,'PNG exceeds 8 MiB')
    with Image.open(path) as im:
        require(im.format=='PNG' and im.size==(w,h),'overlay PNG dimensions must equal size')
        rgba=im.convert('RGBA')
        buf=bytearray(w*h*2)
        for i,(r,g,b,a) in enumerate(rgba.getdata()):
            struct.pack_into('<H',buf,2*i,((r>>3)<<11)|((g>>2)<<5)|(b>>3))
        buf.extend(rgba.getchannel('A').tobytes())
    dest.write_bytes(struct.pack('<4sHHHBBI',b'ASTI',1,w,h,4,0,len(buf))+buf)

def compile_layout(source,out,layout=None,layout_root=None,shadows=False):
    source=Path(source).resolve();out=Path(out).resolve()
    require(source.is_dir() and not out.exists() and not out.is_relative_to(source),'output must be a new directory outside source')
    actors=prac(source)
    if layout is None:layout=default_layout(actors,shadows)
    require(isinstance(layout,dict) and set(layout)=={'schema','screen','layers'} and
            layout['schema']=='prismos-scene/1' and layout['screen']==[460,460],'invalid layout schema')
    layers=layout['layers']
    require(isinstance(layers,list) and 3<=len(layers)<=8,'3..8 layers required')
    raw=bytearray(HEADER.pack(b'PRSC',1,460,460,len(layers),0,0));seen=set();overlay=0
    out.parent.mkdir(parents=True,exist_ok=True);tmp=Path(tempfile.mkdtemp(prefix='.scene-',dir=out.parent))
    try:
        for i,l in enumerate(layers):
            require(isinstance(l,dict) and l.get('type') in KINDS,f'layer {i}: invalid type')
            kind=KINDS[l['type']];allowed={'type','visibility','opacity','position','size'}
            allowed|={1:{'day','night'},2:{'slot','prefix'},3:{'day','night','day_png','night_png'},4:{'color'}}[kind]
            require(set(l)<=allowed,f'layer {i}: unknown fields')
            require((i==0)==(kind==1),'one background must be layer zero')
            require(l.get('visibility','both') in VISIBILITY,'invalid visibility')
            mask=VISIBILITY[l.get('visibility','both')];opacity=number(l.get('opacity',255),1,255,'opacity')
            slot=255;color=0;day=night=''
            if kind==1:
                x,y=pair(l.get('position',[0,0]),0,0,'background position')
                w,h=pair(l.get('size',[460,460]),460,460,'background size')
                require(mask==3 and opacity==255,'background must be fully visible')
                day,night=safe(l['day']),safe(l['night'])
                for a in (day,night):
                    require(a.endswith('.asti'),'background ASTI required');check_asti(source_file(source,a),w,h,3)
            elif kind==2:
                require('size' not in l,'actor size uses PRAC clip size')
                slot=number(l['slot'],0,1,'slot');require(slot not in seen,'duplicate actor');seen.add(slot)
                x,y=pair(l.get('position',actors[slot]['position']),0,460,'actor position')
                w=h=0;day=safe(l['prefix']);require(not day.endswith('.asti'),'actor prefix must omit suffix')
                for state,(cw,ch,count) in enumerate(actors[slot]['clips']):
                    for frame in range(count):check_asti(source_file(source,f'{day}_{state}_{frame:03}.asti'),cw,ch,4)
            else:
                x,y=pair(l['position'],-459,459,'layer position');w,h=pair(l['size'],1,460,'layer size')
                require(x+w>0 and y+h>0,'layer entirely outside canvas')
                if kind==4:
                    value=l.get('color','#16291f')
                    require(isinstance(value,str) and re.fullmatch(r'#[0-9a-fA-F]{6}',value),'invalid shadow color')
                    color=int(value[1:],16)
                else:
                    overlay+=w*h*3;require(overlay<=BUDGET,'overlay pixel budget exceeded')
                    paths=[]
                    for key,bit in (('day',1),('night',2)):
                        png_key=key+'_png'
                        if not mask&bit:
                            require(key not in l and png_key not in l,'asset specified for invisible variant');paths.append('');continue
                        require((key in l)!=(png_key in l),f'{key}: select exactly one ASTI or PNG')
                        if key in l:
                            a=safe(l[key]);require(a.endswith('.asti'),'image ASTI required');check_asti(source_file(source,a),w,h,4)
                        else:
                            require(layout_root is not None,'PNG requires a layout file')
                            a=f'layer_{i:02d}_{key}.asti'
                            p=source_file(Path(layout_root),safe(l[png_key]))
                            png_to_asti(p,tmp/a,w,h)
                        paths.append(a)
                    day,night=paths
            raw.extend(RECORD.pack(kind,slot,mask,opacity,x,y,w,h,color,day.encode(),night.encode()))
        require(seen=={0,1},'exactly two distinct actor slots required')
        (tmp/'scene.prsc').write_bytes(raw)
        (tmp/'scene.layers.json').write_text(json.dumps(layout,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
        report={'layers':len(layers),'manifest_bytes':len(raw),'overlay_pixel_bytes':overlay,
                'source_preserved':True,'files_to_copy':['scene.prsc']+sorted(p.name for p in tmp.glob('*.asti'))}
        (tmp/'scene.report.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
        tmp.rename(out)
        return report
    finally:
        if tmp.exists():shutil.rmtree(tmp)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source',required=True,help='existing prepared fairy directory')
    p.add_argument('--out',required=True,help='new patch directory; source is untouched')
    group=p.add_mutually_exclusive_group()
    group.add_argument('--layout',type=Path,help='editable JSON layout with back-to-front layers')
    group.add_argument('--shadows',action='store_true',help='add two simple foot shadows using PRAC positions')
    a=p.parse_args()
    layout=json.loads(a.layout.read_text(encoding='utf-8-sig')) if a.layout else None
    print(json.dumps(compile_layout(a.source,a.out,layout,a.layout.resolve().parent if a.layout else None,a.shadows),indent=2))

if __name__=='__main__':main()
