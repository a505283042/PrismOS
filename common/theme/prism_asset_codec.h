/* SPDX-License-Identifier: MIT
 * PZC1: independent bounded pages; no allocation or IO in decoder. */
#ifndef PRISM_ASSET_CODEC_H
#define PRISM_ASSET_CODEC_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#define PZC_PAGE 8190u
#define PZC_HEAD 20u
#define PZC_ENTRY 24u
#define PZC_SCRATCH (PZC_PAGE*3u)
typedef struct {uint32_t raw,frame,count,physical;} pzc_meta_t;
typedef struct {uint32_t offset,stored,raw,crc,mode,ref;} pzc_entry_t;
static inline uint32_t pzc_u32(const uint8_t *p){
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static inline uint32_t pzc_per_frame(const pzc_meta_t *m){return (m->frame+PZC_PAGE-1)/PZC_PAGE;}
static inline bool pzc_header(const uint8_t *p,uint32_t raw,uint32_t physical,pzc_meta_t *m){
    if(memcmp(p,"PZC1",4)||pzc_u32(p+4)!=raw||pzc_u32(p+12)!=PZC_PAGE)return false;
    uint32_t frame=pzc_u32(p+8),count=pzc_u32(p+16);
    if(!frame||frame>raw||frame>460u*460u*3u||raw%frame||raw/frame>1024u||
       !count||count!=(uint64_t)(raw/frame)*((frame+PZC_PAGE-1)/PZC_PAGE)||
       (uint64_t)PZC_HEAD+(uint64_t)count*PZC_ENTRY>=physical||physical>=raw)return false;
    *m=(pzc_meta_t){raw,frame,count,physical};return true;
}
static inline uint32_t pzc_page_bytes(const pzc_meta_t *m,uint32_t i){
    uint32_t left=m->frame-i%pzc_per_frame(m)*PZC_PAGE;
    return left>PZC_PAGE?PZC_PAGE:left;
}
static inline bool pzc_entry(const pzc_meta_t *m,uint32_t i,const uint8_t *p,pzc_entry_t *e){
    if(i>=m->count)return false;
    *e=(pzc_entry_t){pzc_u32(p),pzc_u32(p+4),pzc_u32(p+8),pzc_u32(p+12),pzc_u32(p+16),pzc_u32(p+20)};
    return e->raw==pzc_page_bytes(m,i)&&e->stored&&e->stored<=e->raw&&
        e->offset>=PZC_HEAD+m->count*PZC_ENTRY&&e->offset<=m->physical&&e->stored<=m->physical-e->offset&&
        e->mode<=5&&(e->mode==0?e->stored==e->raw:e->stored<e->raw)&&
        (e->mode==5?(i>=pzc_per_frame(m)&&e->ref==i-pzc_per_frame(m)):e->ref==0);
}
static inline uint32_t pzc_crc(const uint8_t *p,size_t n){
    static const uint32_t t[16]={0,0x1db71064,0x3b6e20c8,0x26d930ac,0x76dc4190,0x6b6b51f4,0x4db26158,0x5005713c,0xedb88320,0xf00f9344,0xd6d6a3e8,0xcb61b38c,0x9b64c2b0,0x86d3d2d4,0xa00ae278,0xbdbdf21c};
    uint32_t c=~0u;while(n--){c^=*p++;c=(c>>4)^t[c&15];c=(c>>4)^t[c&15];}return ~c;
}
static inline bool pzc_lz(const uint8_t *in,size_t n,uint8_t *out,size_t raw){
    size_t a=0,b=0;while(a<n){unsigned k=in[a++];size_t len=(k&127u)+1;
        if(k<128){if(len>n-a||len>raw-b)return false;memcpy(out+b,in+a,len);a+=len;b+=len;}
        else{len+=2;if(n-a<2||len>raw-b)return false;unsigned d=in[a]|(unsigned)in[a+1]<<8;a+=2;
            if(!d||d>b)return false;
            for(size_t j=0;j<len;j++){out[b]=out[b-d];b++;}
        }}return b==raw;
}
static inline bool pzc_decode(unsigned mode,const uint8_t *in,size_t n,uint8_t *out,size_t raw){
    if(mode==0){if(n!=raw)return false;memcpy(out,in,n);return true;}
    if(mode==1||mode==5)return pzc_lz(in,n,out,raw);
    if(mode==2){size_t a=0,b=0;if(raw%3)return false;
        while(a<n){unsigned k=in[a++];size_t len=((k&127u)+1)*3u;if(len>raw-b)return false;
            if(k>=128)memset(out+b,0,len);
            else{if(len>n-a)return false;memcpy(out+b,in+a,len);a+=len;}b+=len;
        }return b==raw;}
    if(mode==3||mode==4){
        if(n<2||raw%2)return false;
        unsigned count=(unsigned)in[0]+1,bits=mode==3?6:8;
        if(count>(1u<<bits))return false;
        size_t base=1+count*2,pixels=raw/2,need=(pixels*bits+7)/8;
        if(base>n||n-base!=need)return false;
        for(size_t i=0;i<pixels;i++){size_t bit=i*bits,pos=base+bit/8;
            unsigned v=in[pos]>>(bit%8);
            if(bit%8+bits>8){if(pos+1>=n)return false;v|=(unsigned)in[pos+1]<<(8-bit%8);}
            v&=(1u<<bits)-1;if(v>=count)return false;
            out[i*2]=in[1+v*2];out[i*2+1]=in[2+v*2];
        }return true;
    }return false;
}
#endif
