/* SPDX-License-Identifier: MIT */
#include "prism_pack_cursor.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { BYTES=100003, HEADER=56 };
typedef struct {
    FILE *file;
    prism_pack_cursor_t pos;
    unsigned seeks,skips;
} reader_t;
static unsigned char payload[BYTES];
static void position(reader_t *r,uint32_t off){
    if(prism_pack_cursor_matches(&r->pos,off)){r->skips++;return;}
    assert(!fseek(r->file,(long)off,SEEK_SET));
    prism_pack_cursor_position(&r->pos,off);r->seeks++;
}
static void read_part(reader_t *r,size_t n){
    unsigned char buf[32768];
    assert(n<=sizeof(buf)&&r->pos.valid);
    uint32_t at=r->pos.next;
    assert(at+n<=BYTES);
    int got=(int)fread(buf,1,n,r->file);
    assert(got==(int)n&&!memcmp(buf,payload+at,n));
    assert(!prism_pack_cursor_read_result(&r->pos,n,got,BYTES));
    assert(r->pos.next==(uint32_t)ftell(r->file));
}
static void frame(reader_t *r,uint32_t off,unsigned size,unsigned chunk){
    position(r,off);
    while(size){unsigned n=size<chunk?size:chunk;read_part(r,n);size-=n;}
}
int main(void){
    for(unsigned i=0;i<BYTES;i++)payload[i]=(unsigned char)((i*37u+(i>>8))%251);
    reader_t a={.file=tmpfile()},b={.file=tmpfile()};
    assert(a.file&&b.file);
    assert(fwrite(payload,1,BYTES,a.file)==BYTES&&fwrite(payload,1,BYTES,b.file)==BYTES);
    rewind(a.file);rewind(b.file);
    prism_pack_cursor_position(&a.pos,0);prism_pack_cursor_position(&b.pos,0);
    read_part(&a,HEADER);read_part(&b,HEADER);
    for(unsigned chunk=8192;chunk<=32768;chunk*=2){
        /* Loop of contiguous frames, independently interleaved handles. */
        const unsigned size=24179;
        for(unsigned cycle=0;cycle<100;cycle++){
            for(unsigned j=0;j<4;j++){
                frame(&a,HEADER+j*size,size,chunk);
                frame(&b,HEADER+j*size,size,chunk);
            }
        }
    }
    assert(a.skips==901&&a.seeks==299);
    assert(b.skips==a.skips&&b.seeks==a.seeks);
    /* Partial cancel: invalidate even though the physical offset is known;
     * next request must seek rather than re-use a cancelled position. */
    position(&a,HEADER);read_part(&a,128);
    assert(prism_pack_cursor_invalidate(&a.pos));
    assert(!prism_pack_cursor_matches(&a.pos,HEADER+128));
    unsigned seeks=a.seeks;
    position(&a,HEADER+128);assert(a.seeks==seeks+1);
    assert(b.pos.valid&&b.pos.next==HEADER+4*24179);
    /* Short read at file end, then EOF; advance by actual bytes. */
    position(&a,BYTES-3);
    unsigned char tail[16];int got=(int)fread(tail,1,sizeof(tail),a.file);
    assert(got==3&&!memcmp(tail,payload+BYTES-3,3));
    assert(!prism_pack_cursor_read_result(&a.pos,sizeof(tail),got,BYTES));
    assert(prism_pack_cursor_matches(&a.pos,BYTES));
    got=(int)fread(tail,1,sizeof(tail),a.file);
    assert(got==0&&prism_pack_cursor_read_result(&a.pos,sizeof(tail),got,BYTES));
    assert(!a.pos.valid);
    position(&a,HEADER);assert(prism_pack_cursor_read_result(&a.pos,8,-1,BYTES));
    position(&a,HEADER);assert(prism_pack_cursor_read_result(&a.pos,8,9,BYTES));
    prism_pack_cursor_position(&a.pos,UINT32_MAX-1);
    assert(prism_pack_cursor_read_result(&a.pos,8,8,UINT32_MAX));
    /* Closing/reopening never reuses the cursor. */
    (void)prism_pack_cursor_invalidate(&a.pos);
    assert(!prism_pack_cursor_matches(&a.pos,HEADER));
    fclose(a.file);fclose(b.file);
    puts("PASS PRAP cursor: two handles, 2400 frames, 8/16/32 KiB, byte identity, loops, partial cancel, EOF/error/overflow");
    return 0;
}
