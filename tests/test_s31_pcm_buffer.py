"""Host regression for the S31 decoded PCM ring and real decoder lifecycle."""
import os
import subprocess
import shutil
import tempfile
import unittest
import wave
from pathlib import Path
from test_audio_media import COMMON, SESSION
from test_waveshare import ROOT

RING = r"""
#include "aster_pcm_ring.h"
#include <assert.h>
int main(void) {
    int32_t storage[14], src[14], dst[14];
    aster_pcm_ring_t q;
    aster_pcm_ring_init(&q,storage,7);
    unsigned next=0, expected=0;
    for(unsigned i=0;i<10000;i++) {
        unsigned count=i%8;
        for(unsigned j=0;j<count*2;j++)src[j]=(int32_t)(next+j);
        unsigned n=aster_pcm_push(&q,src,count);
        next+=2*n;
        n=aster_pcm_pop(&q,dst,(i*3)%8);
        for(unsigned j=0;j<2*n;j++)assert(dst[j]==(int32_t)expected++);
        assert(aster_pcm_readable(&q)+aster_pcm_writable(&q)==7);
    }
    unsigned n=aster_pcm_pop(&q,dst,7);
    for(unsigned j=0;j<2*n;j++)assert(dst[j]==(int32_t)expected++);
    assert(expected==next);
    return 0;
}
"""

class PCMBuffer(unittest.TestCase):
    def test_non_power_of_two_wrap(self):
        with tempfile.TemporaryDirectory() as td:
            p=Path(td); (p/'ring.c').write_text(RING)
            subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',
                            '-I'+str(ROOT/'common/audio'),str(p/'ring.c'),'-o',str(p/'ring')],check=True)
            subprocess.run([str(p/'ring')],check=True)

    def test_native_hires_lifecycle(self):
        self._lifecycle(False)

    @unittest.skipUnless(shutil.which('ffmpeg'), 'ffmpeg required for FLAC case')
    def test_native_hires_flac_dual_prefetch(self):
        self._lifecycle(True)

    def test_dma_first_lifecycle(self):
        self._lifecycle(False, 1)

    def test_dma_first_task_failure_retry(self):
        self._lifecycle(False, 2)

    @unittest.skipUnless(shutil.which('ffmpeg'), 'ffmpeg required for FLAC case')
    def test_dma_first_flac(self):
        self._lifecycle(True, 1)

    @unittest.skipUnless(shutil.which("ffmpeg"), "ffmpeg required for FLAC case")
    def test_pcm_psram_request(self):
        self._lifecycle(True, 1, "psram")

    @unittest.skipUnless(shutil.which("ffmpeg"), "ffmpeg required for FLAC case")
    def test_pcm_internal_8k_request(self):
        self._lifecycle(True, 1, "internal-8k")

    def _lifecycle(self, flac, dma_mode=0, stack_mode=None):
        # Real 24-bit WAV decoder exercises the same PCM producer used by FLAC.
        # 70000 frames exceeds the 49152-frame ring, including actual wrap.
        session='#include "aster_audio_qos.h"\n'+SESSION.replace('48000','96000').replace('4800','9600').replace('12000','70000')
        session=session.replace('delay_ms(10);return (int)n;', 'delay_ms(2);return (int)n;')
        session=session.replace('delay_ms(5);atomic_fetch_add(&speaker_frames','delay_ms(2);atomic_fetch_add(&speaker_frames')
        session=session.replace('i<300;', 'i<1500;')
        session=session.replace('wait_state(ASTER_MEDIA_PLAYING);assert(!aster_media_pause());',
            's=wait_state(ASTER_MEDIA_PLAYING);assert(s.pcm_active && s.pcm_capacity_frames==49152 && s.pcm_live_bytes==397312);aster_audio_qos_snapshot_t q;aster_audio_qos_snapshot(&q);assert(q.active);assert(!aster_media_pause());',1)
        session=session.replace('aster_media_snapshot_t paused=wait_state(ASTER_MEDIA_PAUSED),s;',
            'aster_media_snapshot_t paused=wait_state(ASTER_MEDIA_PAUSED);')
        session=session.replace('int main(int argc,char **argv){','int main(int argc,char **argv){\n aster_media_snapshot_t s;')
        session=session.replace('delay_ms(25);assert(!aster_media_snapshot(&s));assert(s.frame==paused.frame && !opened);','delay_ms(25);assert(!aster_media_snapshot(&s));assert(s.frame==paused.frame && !opened);aster_audio_qos_snapshot(&q);assert(!q.active);')
        session=session.replace('!s.decoder_bytes);','!s.decoder_bytes && !s.pcm_live_bytes && !s.pcm_active);')
        session=session.replace('static bool opened;', 'static bool opened;static atomic_bool fail_write;')
        session=session.replace('assert(opened);delay_ms(2);return (int)n;', 'assert(opened);if(atomic_load(&fail_write))return -ENOMEM;delay_ms(2);return (int)n;')
        session=session.replace('c->rates=ASTER_AUDIO_RATE_96000;', 'c->rates=ASTER_AUDIO_RATE_96000;')
        # A controllable allocator failure must fall back before any PCM is read.
        common=COMMON.replace('static size_t allocations;', '#include <stdatomic.h>\nstatic atomic_size_t allocations;\nstatic bool fail_ring;').replace('static uint64_t file_bytes_read;', 'static atomic_uint_fast64_t file_bytes_read;')
        common=common.replace('(void)region;void *p=malloc(n);','(void)region;if(fail_ring && n==384*1024)return NULL;void *p=malloc(n);')
        session=session.replace(' return 0;\n}', '''
 fail_write=true;
 assert(!aster_media_play(argv[1],ASTER_AUDIO_OUTPUT_WIRED));
 s=wait_state(ASTER_MEDIA_ERROR);
 assert(s.error==-ENOMEM && s.error_stage==ASTER_MEDIA_ERR_WRITE && !s.pcm_live_bytes);
 aster_audio_qos_snapshot(&q);assert(!q.active);
 fail_write=false;
 fail_ring=true;
 assert(!aster_media_play(argv[1],ASTER_AUDIO_OUTPUT_WIRED));
 s=wait_state(ASTER_MEDIA_PLAYING);
 assert(s.pcm_fallback && s.pcm_fallback_reason==1 && !s.pcm_active && !s.pcm_live_bytes);aster_audio_qos_snapshot(&q);assert(!q.active);
 assert(!aster_media_stop());s=wait_state(ASTER_MEDIA_IDLE);
 assert(!allocations && !s.pcm_live_bytes);aster_audio_qos_snapshot(&q);assert(!q.active);
 return 0;
}''')
        if dma_mode:
            session=session.replace('struct task {', '''static unsigned test_opens, test_closes, test_pcm_starts, test_writes;
bool prism_dma_early_admit(uint32_t rate, size_t stack) {assert(rate==96000 && stack==12288);return true;}
struct task {''',1)
            session=session.replace('(void)cfg;struct task *t=calloc', '''if (!strcmp(cfg->name,"aster_pcm_decode")) {
    ++test_pcm_starts;
    if (test_pcm_starts==1) {assert(test_opens==1 && test_closes==0);if (DMA_TEST_MODE==2) return -ENOMEM;}
    if (DMA_TEST_MODE==2 && test_pcm_starts==2) assert(test_closes==1);
 }
 struct task *t=calloc''',1)
            session=session.replace('opened=true;return 0;', 'opened=true;test_opens++;return 0;',1)
            session=session.replace('assert(opened);opened=false;return 0;', 'assert(opened);opened=false;test_closes++;return 0;',1)
            session=session.replace('assert(opened);if(atomic_load(&fail_write))', '''assert(opened);if (++test_writes==1) {
    aster_media_snapshot_t snap;assert(!aster_media_snapshot(&snap));
    assert(snap.pcm_active && snap.pcm_buffered_frames+512>=snap.pcm_prime_frames);
 } if(atomic_load(&fail_write))''',1)
        if stack_mode:
            common=common.replace('fopen(path,"rb")','fopen(!strcmp(path,"/SD:/music/test.flac") ? getenv("ASTER_TEST_FLAC") : path,"rb")')
            session=session.replace('if (!strcmp(cfg->name,"aster_pcm_decode")) {', '''if (!strcmp(cfg->name,"aster_pcm_decode")) {
    assert(cfg->measure_stack);
#ifdef ASTER_S31_PCM_STACK_PSRAM
    assert(cfg->stack_preference==ASTER_OS_STACK_PSRAM && cfg->stack_bytes==12288);
#else
    assert(cfg->stack_preference==ASTER_OS_STACK_INTERNAL && cfg->stack_bytes==8192);
#endif
    out->stack_actual=cfg->stack_preference;''',1)
            session=session.replace('struct task *t=calloc(1,sizeof(*t));assert(t);','if(strcmp(cfg->name,"aster_pcm_decode")) assert(cfg->stack_preference==ASTER_OS_STACK_INTERNAL && !cfg->measure_stack);\n struct task *t=calloc(1,sizeof(*t));assert(t);',1)
        clock='\n#include <time.h>\nuint32_t aster_os_cycle_us(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint32_t)((uint64_t)t.tv_sec*1000000+t.tv_nsec/1000);}\n'
        if flac:
            # The compressed prefetch API requires a real blocking WAIT_FOREVER join.
            session=session.replace('(void)ms;struct task *t=out->handle;if(!atomic_load(&t->done))return -EAGAIN;', 'struct task *t=out->handle;if(ms==ASTER_OS_WAIT_FOREVER){while(!atomic_load(&t->done))delay_ms(1);}else if(!atomic_load(&t->done))return -EAGAIN;')
            clock += '\nuint64_t aster_os_uptime_ms(void){return aster_os_cycle_us()/1000;}\n'
            session += '\nint aster_os_mutex_destroy(aster_os_mutex_t *m){pthread_mutex_destroy(m->handle);free(m->handle);m->handle=NULL;return 0;}\n'
        with tempfile.TemporaryDirectory() as td:
            p=Path(td); (p/'test.c').write_text(common+clock+session)
            wav=p/'test.wav'
            with wave.open(str(wav),'wb') as w:
                w.setnchannels(2);w.setsampwidth(3);w.setframerate(96000)
                w.writeframes(bytes(70000*6))
            audio=wav
            if flac:
                audio=p/'test.flac'
                subprocess.run(['ffmpeg','-v','error','-i',str(wav),'-c:a','flac',str(audio)],check=True,timeout=20)
            cmd=['cc','-std=c11','-D_POSIX_C_SOURCE=200809L','-DASTER_S31_PCM_BUFFER=1','-DASTER_S31_AUDIO_QOS=1',
                 '-O1','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-misleading-indentation']
            cmd+=['-I'+str(ROOT/path) for path in ('common/audio','common/port','contract/include','third_party/dr_libs')]
            cmd+=[str(p/'test.c')]+[str(ROOT/'common/audio'/n) for n in ('aster_audio_decoder.c','aster_audio_output.c','aster_media.c','aster_audio_qos.c')]
            if dma_mode:
                cmd += ['-DASTER_S31_DMA_AWARE_ALLOC=1', f'-DDMA_TEST_MODE={dma_mode}']
            if stack_mode:
                cmd += ['-DASTER_S31_AUDIO_TASK_PLACEMENT=1']
                if stack_mode == 'psram': cmd += ['-DASTER_S31_PCM_STACK_PSRAM=1']
            if flac:
                cmd += ['-DASTER_S31_AUDIO_PREFETCH=1',str(ROOT/'common/audio/aster_audio_prefetch.c')]
            cmd += [str(ROOT/'common/port/aster_power.c'),'-pthread','-lm','-o',str(p/'test')]
            result=subprocess.run(cmd,capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stderr)
            args=[str(p/'test'), '/SD:/music/test.flac' if stack_mode else str(audio)]
            subprocess.run(args,check=True,timeout=25,env={**os.environ, 'ASTER_TEST_FLAC':str(audio)})

if __name__=='__main__':
    unittest.main()
