#!/usr/bin/env python3
"""PRAP/1 compiler: pack a prepared PRAC/PRSC theme without changing its source."""
import argparse
import json
import shutil
import struct
import tempfile
from pathlib import Path
from prepare_scene_layers import prac, safe, source_file, check_asti, HEADER, RECORD

PACK_HEADER = struct.Struct('<4sHHBBHI')
CLIP = struct.Struct('<HHHH')
HEADER_SIZE = PACK_HEADER.size + 5 * CLIP.size

def actor_prefixes(source):
    path = source/'scene.prsc'
    if not path.exists():
        return ['a0', 'a1']
    data = source_file(source,'scene.prsc').read_bytes()
    if len(data)<HEADER.size:
        raise ValueError('invalid PRSC')
    magic,ver,w,h,n,res,flags=HEADER.unpack_from(data)
    if (magic,ver,w,h,res,flags)!=(b'PRSC',1,460,460,0,0) or not 3<=n<=8 or len(data)!=HEADER.size+n*RECORD.size:
        raise ValueError('invalid PRSC')
    prefixes={}
    for i in range(n):
        kind,slot,mask,opacity,x,y,w,h,color,day,night=RECORD.unpack_from(data,HEADER.size+i*RECORD.size)
        if kind==2:
            prefix=day.split(b'\0',1)[0].decode('ascii')
            if day!=prefix.encode().ljust(48,b'\0') or any(night) or slot not in (0,1) or slot in prefixes:
                raise ValueError('invalid actor layer')
            prefixes[slot]=safe(prefix)
    if set(prefixes)!={0,1} or len({v.casefold() for v in prefixes.values()})!=2:
        raise ValueError('two distinct actor prefixes required')
    return [prefixes[k] for k in range(2)]

def compile_packs(source,out):
    source=Path(source).resolve();out=Path(out).resolve()
    if not source.is_dir() or out.exists() or out.is_relative_to(source):
        raise ValueError('output must be new and outside source')
    actors=prac(source);prefixes=actor_prefixes(source)
    out.parent.mkdir(parents=True,exist_ok=True)
    tmp=Path(tempfile.mkdtemp(prefix='.prap-',dir=out.parent))
    report={'schema':'PRAP/1','files':[]}
    try:
        for k,prefix in enumerate(prefixes):
            clips=actors[k]['clips']
            size=HEADER_SIZE+sum((16+w*h*3)*n for w,h,n in clips)
            if size>0x7fffffff:raise ValueError('pack size exceeds signed seek range')
            dest=tmp/(prefix+'.prap');dest.parent.mkdir(parents=True,exist_ok=True)
            with dest.open('wb') as dst:
                dst.write(PACK_HEADER.pack(b'PRAP',1,HEADER_SIZE,5,k,0,size))
                for w,h,n in clips:dst.write(CLIP.pack(w,h,n,0))
                for state,(w,h,n) in enumerate(clips):
                    for frame in range(n):
                        src=source_file(source,f'{prefix}_{state}_{frame:03}.asti')
                        check_asti(src,w,h,4)
                        with src.open('rb') as f:shutil.copyfileobj(f,dst,65536)
                if dst.tell()!=size:raise ValueError('source changed while compiling')
            report['files'].append({'path':prefix+'.prap','bytes':size,'frames':sum(c[2] for c in clips)})
        (tmp/'pack.report.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf8')
        tmp.rename(out)
        return report
    finally:
        if tmp.exists():shutil.rmtree(tmp)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source',required=True)
    p.add_argument('--out',required=True)
    args=p.parse_args()
    print(json.dumps(compile_packs(args.source,args.out),indent=2))
if __name__=='__main__':main()
