/* SPDX-License-Identifier: MIT */
/* Reuse real pthread/file adapter, not a mocked prefetch implementation. */
#define main ring_fixture_main
#include "s31_audio_prefetch_host.c"
#undef main
#include "aster_audio_decoder.h"
#include <string.h>

static uint64_t hash_pcm(uint64_t hash,const int32_t *pcm,size_t count){
    for(size_t i=0;i<count;i++){hash^=(uint32_t)pcm[i];hash*=UINT64_C(1099511628211);}
    return hash;
}
typedef struct{
    uint64_t hash,frames;
    uint32_t channels;
    int32_t windows[5][1024];
    int lengths[5];
} result_t;
static result_t exercise_decoder(const char *path,unsigned codec,bool buffered){
    fail_worker_start=!buffered;
    result_t out={.hash=UINT64_C(14695981039346656037)};
    aster_audio_decoder_t *d=NULL;aster_audio_decoder_info_t info,initial;
    aster_audio_prefetch_window_t w;
    bool abort=false;
    assert(!aster_audio_decoder_open(path,cancel,&abort,&d));assert(d);
    aster_audio_decoder_info(d,&initial);info=initial;
    assert(info.codec==codec);out.channels=info.channels;out.frames=info.frames;
    assert(info.frames>10000);
    assert(aster_audio_prefetch_window(&w)&&w.active==buffered);
    uint32_t generation=w.generation;
    int32_t pcm[1024];uint64_t count=0;
    for(;;){
        int n=aster_audio_decoder_read(d,pcm,512);assert(n>=0);
        if(!n)break;
        count+=(unsigned)n;out.hash=hash_pcm(out.hash,pcm,(size_t)n*info.channels);
    }
    assert(count==info.frames);
    aster_audio_decoder_info(d,&info);
    if(buffered && codec==ASTER_AUDIO_CODEC_MP3){
        assert(info.direct_reads==initial.direct_reads);
        assert(info.index_reads==initial.index_reads);
        assert(aster_audio_prefetch_window(&w)&&w.generation==generation&&w.read_count>0);
    }
    assert(!aster_audio_decoder_close(d));assert(!allocations&&!open_files);
    assert(aster_audio_prefetch_window(&w)&&!w.active);
    /* New session, deliberately cold seek to near end before linear decode. */
    assert(!aster_audio_decoder_open(path,cancel,&abort,&d));
    uint64_t positions[]={out.frames-777,0,out.frames/3,1152,out.frames-111};
    for(unsigned i=0;i<5;i++){
        assert(!aster_audio_decoder_seek(d,positions[i]));
        int n=aster_audio_decoder_read(d,out.windows[i],512);assert(n>0);
        out.lengths[i]=n;
        assert(aster_audio_prefetch_window(&w)&&w.active==buffered);
    }
    abort=true;assert(aster_audio_decoder_read(d,pcm,512)==-ECANCELED);
    assert(!aster_audio_decoder_close(d));assert(!allocations&&!open_files);
    assert(aster_audio_prefetch_window(&w)&&!w.active);
    return out;
}
int main(int argc,char **argv){
    assert(argc==3);unsigned codec=(unsigned)atoi(argv[2]);
    result_t direct=exercise_decoder(argv[1],codec,false);
    result_t buffered=exercise_decoder(argv[1],codec,true);
    assert(direct.hash==buffered.hash&&direct.frames==buffered.frames&&direct.channels==buffered.channels);
    for(unsigned i=0;i<5;i++){
        assert(direct.lengths[i]==buffered.lengths[i]);
        assert(!memcmp(direct.windows[i],buffered.windows[i],(size_t)direct.lengths[i]*direct.channels*sizeof(int32_t)));
    }
    printf("PASS codec=%u frames=%llu direct/prefetch PCM hash equal, seek/cancel/cleanup\n",codec,(unsigned long long)direct.frames);
    return 0;
}
