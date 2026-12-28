"""PZC1 pixel-preserving pages: raw, LZ, zero-alpha triples, indexed, dedup, one-hop frame XOR."""
import argparse, collections, hashlib, json, struct, zlib
from pathlib import Path
PAGE=8190
HEAD=struct.Struct("<4s4I")
ENTRY=struct.Struct("<6I")
def lz(data):
    out=bytearray();lit=bytearray();last={};i=0;n=len(data)
    def flush():
        if lit:out.append(len(lit)-1);out.extend(lit);lit.clear()
    while i<n:
        key=data[i:i+3];p=last.get(key,-1);length=0
        if len(key)==3 and p>=0 and i-p<=65535:
            length=3
            while length<min(130,n-i) and data[p+length]==data[i+length]:length+=1
        if length>=4:
            flush();out.extend((128+length-3, (i-p)&255,(i-p)>>8))
            for j in range(i,i+length):last[data[j:j+3]]=j
            i+=length
        else:
            last[key]=i;lit.append(data[i]);i+=1
            if len(lit)==128:flush()
    flush();return bytes(out)
def sparse(data):
    triples=[data[i:i+3] for i in range(0,len(data),3)];out=bytearray();i=0
    while i<len(triples):
        zero=triples[i]==b'\0\0\0';j=i+1
        while j<len(triples) and j-i<128 and (triples[j]==b'\0\0\0')==zero:j+=1
        out.append((128 if zero else 0)+j-i-1)
        if not zero:out.extend(b''.join(triples[i:j]))
        i=j
    return bytes(out)
def indexed(data):
    values=list(struct.iter_unpack("<H",data));pal={};idx=[]
    for (v,) in values:
        if v not in pal:
            if len(pal)==256:return None
            pal[v]=len(pal)
        idx.append(pal[v])
    bits=6 if len(pal)<=64 else 8
    out=bytearray([len(pal)-1]);out.extend(struct.pack("<"+"H"*len(pal),*pal))
    acc=used=0
    for v in idx:
        acc|=v<<used;used+=bits
        if used>=8:out.append(acc&255);acc>>=8;used-=8
    if used:out.append(acc)
    return (3 if bits==6 else 4,bytes(out))
def encode(data,frame,alpha=False,delta=True,progress=lambda *a:None,cancel=lambda:False):
    if not frame or len(data)%frame or len(data)//frame>1024:raise ValueError("invalid frame geometry")
    blocks=(frame+PAGE-1)//PAGE;count=len(data)//frame*blocks
    entries=[];payload=bytearray();known={};previous={};stats=collections.Counter()
    for f in range(len(data)//frame):
        for b in range(blocks):
            i=f*blocks+b
            if cancel():raise ValueError("已取消；未发布半成品")
            if i%8==0:progress(i,count)
            raw=data[f*frame+b*PAGE:f*frame+min(frame,(b+1)*PAGE)]
            key=hashlib.sha256(raw).digest()
            if key in known and known[key][1]==raw:
                e=known[key][0];entries.append(e);previous[b]=(raw,e[4]);stats["dedup"]+=1;continue
            candidates=[(0,raw,0),(1,lz(raw),0)]
            if alpha and len(raw)%3==0:candidates.append((2,sparse(raw),0))
            if not alpha and len(raw)%2==0:
                q=indexed(raw)
                if q:candidates.append((*q,0))
            if delta and b in previous and previous[b][1]!=5:
                old=previous[b][0];candidates.append((5,lz(bytes(x^y for x,y in zip(raw,old))),i-blocks))
            mode,body,ref=min(candidates,key=lambda x:len(x[1]))
            e=(HEAD.size+count*ENTRY.size+len(payload),len(body),len(raw),zlib.crc32(raw),mode,ref)
            entries.append(e);payload.extend(body);previous[b]=(raw,mode);stats[str(mode)]+=1
            if mode!=5:known[key]=(e,raw)
    progress(count,count)
    result=HEAD.pack(b"PZC1",len(data),frame,PAGE,count)+b''.join(ENTRY.pack(*e) for e in entries)+payload
    return (result,dict(stats)) if len(result)<len(data) else (data,{"raw_file":1})
def analyze(root,cancel=lambda:False,progress=lambda *a:None):
    from PIL import Image
    total=pixels=transparent=partial=0;hashes=set();duplicate=0;files=0;errors=[]
    images=[]
    for p in Path(root).rglob("*"):
        if cancel():raise ValueError("已取消")
        if p.suffix.lower() in (".png",".webp",".jpg",".jpeg",".bmp") and p.is_file():images.append(p)
    for i,p in enumerate(sorted(images)):
        if cancel():raise ValueError("已取消")
        if i%8==0:progress(i,len(images),"分析图片 · "+p.name)
        try:
            with Image.open(p) as im:
                rgba=im.convert("RGBA");data=rgba.tobytes();hist=rgba.getchannel("A").histogram()
                h=hashlib.sha256(struct.pack("<II",*rgba.size)+data).digest()
                duplicate+=h in hashes;hashes.add(h);total+=p.stat().st_size;pixels+=rgba.width*rgba.height;transparent+=hist[0];partial+=sum(hist[1:255]);files+=1
        except (OSError,ValueError) as e:errors.append({"file":str(p),"error":str(e)})
    progress(len(images),max(1,len(images)),"素材分析完成")
    return dict(files=files,source_bytes=total,pixels=pixels,transparent_pixels=transparent,partial_alpha_pixels=partial,duplicate_frames=duplicate,errors=errors)
def compress_pack(root,progress=lambda *a:None,cancel=lambda:False):
    root=Path(root);files={}
    for p in (root/"backgrounds").glob("*.rgb565"):files[p]=(460*460*2,False)
    for p in (root/"actors").glob("*.pac"):
        data=p.read_bytes();magic,version,slot,ordinal,_=struct.unpack_from("<4s4H",data)
        if magic!=b"PAC1" or version!=1 or len(data)!=48:raise ValueError(p)
        for i,state in enumerate(("idle","music","sleep")):
            x,y,w,h,n,fps=struct.unpack_from("<6H",data,12+i*12)
            q=root/f"layers/ly-{slot}-{ordinal}-{state}.rgb565a8"
            if q.stat().st_size!=w*h*3*n:raise ValueError(q)
            files[q]=(w*h*3,True)
    for p in (root/"actors").glob("*.pad"):
        data=p.read_bytes();magic,version,slot,ordinal,count,*_=struct.unpack_from("<4s6H",data)
        record=20 if magic==b"PAD1" and version==1 else 26 if magic==b"PAD2" and version==2 else 0
        if not record or len(data)!=16+count*record:raise ValueError(p)
        for i in range(count):
            x,y,w,h,n,fps=struct.unpack_from("<6H",data,16+i*record)
            q=root/f"layers/ac-{slot}-{ordinal}-{i+1}.rgb565a8"
            if q.stat().st_size!=w*h*3*n:raise ValueError(q)
            files[q]=(w*h*3,True)
    before=after=0;modes=collections.Counter()
    for i,(p,(frame,alpha)) in enumerate(files.items()):
        if cancel():raise ValueError("已取消")
        raw=p.read_bytes();encoded,stats=encode(raw,frame,alpha)
        before+=len(raw);after+=len(encoded);modes.update(stats)
        p.write_bytes(encoded);progress(i+1,len(files),p.name)
    return dict(raw_bytes=before,stored_bytes=after,page_modes=dict(modes),pixel_exact=True)
def main():
    p=argparse.ArgumentParser();p.add_argument("root",type=Path);p.add_argument("--out",type=Path,required=True);a=p.parse_args()
    report=analyze(a.root);a.out.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding="utf-8");print(json.dumps(report,ensure_ascii=False))
if __name__=="__main__":main()
