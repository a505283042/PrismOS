"""Exercise the actual native import against a deterministic mock worker.
No target hardware, WAMR, SD driver or JPEG driver is required."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RT = ROOT / "systems/espidf/components/aster_runtime"
RENDER = ROOT / "systems/espidf/components/aster_render"
STUBS = {
    "files.h": r"""
#include <stdint.h>
#include <stdbool.h>
typedef void *wasm_exec_env_t;
typedef void *wasm_module_inst_t;
typedef struct {const char *name; void *fn; const char *signature; void *attachment;} NativeSymbol;
wasm_module_inst_t wasm_runtime_get_module_inst(wasm_exec_env_t);
bool wasm_runtime_get_app_addr_range(wasm_module_inst_t,uint32_t,uint64_t*,uint64_t*);
void *wasm_runtime_addr_app_to_native(wasm_module_inst_t,uint32_t);
int aster_idf_resolve_path(wasm_exec_env_t,uint32_t,uint32_t,bool,char[256]);
""",
    "imgdec.h": r"""
#include <stdint.h>
#include <stdbool.h>
typedef struct {uint32_t fmt,src_w,src_h,file_size,out_w,out_h;bool unsupported,too_big;char why[48];} aster_imgdec_info_t;
int aster_imgdec_probe(const char*,aster_imgdec_info_t*,unsigned,unsigned);
int aster_imgdec_render_monitored(const char*,void*,uint32_t,uint32_t,uint32_t*,uint32_t*,bool,bool(*)(void*),void*);
""",
    "aster_idf_runtime.h": "#include <stdbool.h>\nbool aster_idf_image_progress(void *);\n",
    "esp_timer.h": "#include <stdint.h>\nint64_t esp_timer_get_time(void);\n",
    "sdkconfig.h": "#define CONFIG_IDF_TARGET_ESP32S31 1\n",
    "esp_heap_caps.h": "#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\nvoid *heap_caps_malloc(size_t,unsigned);\nvoid heap_caps_free(void*);\n",
    "freertos/FreeRTOS.h": "#define pdPASS 1\n#define pdMS_TO_TICKS(n) (n)\n",
    "freertos/task.h": "int xTaskCreate(void(*)(void*),const char*,unsigned,void*,unsigned,void*);\nvoid vTaskDelete(void*);\nvoid vTaskDelay(unsigned);\n",
    "aster_os.h": "#include <stdint.h>\nuint32_t aster_os_uptime32(void);\nvoid aster_os_sleep_ms(uint32_t);\n",
    "aster/aster.h": '#include <aster/error.h>\n#include <aster/img.h>\n',
}
C = r"""
#include <assert.h>
#include <stdlib.h>
#include "images.c"
static _Alignas(8) uint8_t memory[4096];
static void (*queued)(void*);
static unsigned allocs, frees, resolved, decodes, fail_create, pressure, now, cancel_during_decode;
wasm_module_inst_t wasm_runtime_get_module_inst(wasm_exec_env_t e){return e;}
bool wasm_runtime_get_app_addr_range(wasm_module_inst_t i,uint32_t o,uint64_t*a,uint64_t*b){
    (void)i;(void)a;if(o>=sizeof(memory))return false;*b=sizeof(memory);return true;
}
void *wasm_runtime_addr_app_to_native(wasm_module_inst_t i,uint32_t o){(void)i;return memory+o;}
int aster_idf_resolve_path(wasm_exec_env_t e,uint32_t p,uint32_t n,bool w,char real[256]){
    (void)e;(void)p;(void)n;(void)w;resolved++;strcpy(real,"/SD:/test.jpg");return 0;
}
int aster_imgdec_probe(const char*p,aster_imgdec_info_t*i,unsigned a,unsigned b){
    (void)p;(void)i;(void)a;(void)b;return ASTER_ENOTSUP;
}
int aster_imgdec_render_monitored(const char*p,void*d,uint32_t a,uint32_t b,uint32_t*w,uint32_t*h,bool n,bool(*f)(void*),void*c){
    (void)p;(void)d;(void)a;(void)b;(void)w;(void)h;(void)n;(void)f;(void)c;return ASTER_ENOTSUP;
}
bool aster_idf_image_progress(void*p){(void)p;return true;}
int64_t esp_timer_get_time(void){return (int64_t)now*1000;}
uint32_t aster_os_uptime32(void){return now;}
void aster_os_sleep_ms(uint32_t n){now+=n;}
void *heap_caps_malloc(size_t n,unsigned c){(void)c;allocs++;return malloc(n);}
void heap_caps_free(void*p){if(p){frees++;free(p);}}
int xTaskCreate(void(*fn)(void*),const char*n,unsigned s,void*c,unsigned p,void*h){
    (void)n;(void)s;(void)c;(void)p;(void)h;
    if(fail_create)return 0;
    assert(!queued);queued=fn;return pdPASS;
}
void vTaskDelete(void*p){(void)p;}
void vTaskDelay(unsigned n){now+=n;}
bool aster_audio_prefetch_window(aster_audio_prefetch_window_t *out){
    *out=(aster_audio_prefetch_window_t){0};return true;
}
aster_resource_budget_t aster_resource_schedule(aster_resource_kind_t kind,uint32_t n){
    return aster_resource_policy(kind,true,pressure,n);
}
int aster_hifi_cover_render_controlled(const char*p,uint32_t off,uint32_t len,
    uint16_t*o,uint16_t*d,uint32_t cw,uint32_t ch,int near,uint32_t*w,uint32_t*h,uint32_t*f,
    aster_cover_gate_t gate,void*ctx){
    (void)p;(void)off;(void)len;(void)near;assert(cw>=2&&ch>=2);decodes++;
    if(cancel_during_decode) cancel_job();
    if(!gate(true,ctx))return ASTER_ECANCELLED;
    for(int k=0;k<4;k++){o[k]=0x1234;d[k]=0x2345;}
    *w=*h=2;*f=1;return ASTER_OK;
}
int aster_hifi_cover_render(const char*p,uint32_t off,uint32_t len,uint16_t*o,uint16_t*d,
    uint32_t cw,uint32_t ch,int near,uint32_t*w,uint32_t*h,uint32_t*f){
    (void)p;(void)off;(void)len;(void)o;(void)d;(void)cw;(void)ch;(void)near;
    (void)w;(void)h;(void)f;return ASTER_ENOTSUP;
}
static int request(unsigned token,unsigned op){
    aster_img_cover_render_args_t a={.size=sizeof(a),.version=3,.dst_off=256,
        .dst_span=32,.dim_off=512,.dim_span=32,.cap_w=4,.cap_h=4,.reserved=token,.reserved2=op};
    memcpy(memory+16,&a,sizeof(a));return render(NULL,1024,7,16,sizeof(a));
}
static void work(void){void(*f)(void*)=queued;assert(f);queued=NULL;f(NULL);}
int main(void){
    memset(memory,0xAB,sizeof(memory));
    assert(request(1,1)==ASTER_EAGAIN && queued && resolved==1);
    assert(request(2,1)==ASTER_EBUSY);
    assert(request(2,2)==ASTER_ESTATE);
    assert(request(1,2)==ASTER_EAGAIN);
    assert(memory[256]==0xAB && memory[512]==0xAB && !allocs);
    work();assert(decodes==1 && allocs==1 && frees==0);
    assert(memory[256]==0xAB); /* worker never writes guest */
    pressure=ASTER_QOS_PROTECT;
    assert(request(1,2)==ASTER_EAGAIN && memory[256]==0xAB);
    pressure=ASTER_QOS_NORMAL;
    assert(request(1,2)==ASTER_OK && frees==1);
    assert(((uint16_t*)(memory+256))[3]==0x1234 && ((uint16_t*)(memory+512))[3]==0x2345);
    assert(request(1,2)==ASTER_ESTATE);
    assert(request(3,1)==ASTER_EAGAIN);
    assert(request(3,3)==ASTER_OK && request(4,1)==ASTER_EBUSY);
    work();assert(allocs==frees && decodes==1);
    assert(request(4,1)==ASTER_EAGAIN);work();
    aster_idf_image_cancel_all();assert(allocs==frees);
    assert(request(5,1)==ASTER_EAGAIN);
    pressure=ASTER_QOS_WARNING;work();
    assert(request(5,2)==ASTER_ECANCELLED && allocs==frees);
    pressure=0;fail_create=1;
    assert(request(6,1)==ASTER_ENOMEM && atomic_load(&cover_state)==PR_COVER_IDLE);
    fail_create=0;assert(request(7,1)==ASTER_EAGAIN);
    aster_idf_image_cancel_all();work();assert(allocs==frees);
    assert(request(8,1)==ASTER_EAGAIN);cancel_during_decode=1;work();
    assert(allocs==frees && atomic_load(&cover_state)==PR_COVER_IDLE);
    aster_img_cover_render_args_t bad={.size=sizeof(bad),.version=3,.dst_off=16,
        .dst_span=32,.dim_off=512,.dim_span=32,.cap_w=4,.cap_h=4,.reserved=9,.reserved2=1};
    memcpy(memory+16,&bad,sizeof(bad));
    assert(render(NULL,1024,7,16,sizeof(bad))==ASTER_EINVAL);
    return 0;
}
"""

class AsyncCover(unittest.TestCase):
    def test_native_import_lifecycle(self):
        with tempfile.TemporaryDirectory() as td:
            p=Path(td)
            for name,content in STUBS.items():
                dest=p/name
                dest.parent.mkdir(parents=True,exist_ok=True)
                dest.write_text(content)
            for name in ("images.c","prism_cover_mailbox.h"):
                shutil.copy(RT/name,p/name)
            (p/"test.c").write_text(C)
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror",
                "-DPRISM_ASYNC_COVER=1","-DPRISM_AUDIO_PRIORITY_LOAD=1",
                "-DASTER_S31_AUDIO_QOS=1","-I",str(p),"-I",str(RENDER),
                "-I",str(ROOT/"common/audio"),"-I",str(ROOT/"contract/include"),
                str(p/"test.c"),"-o",str(p/"test")],check=True)
            subprocess.run([str(p/"test")],check=True)

if __name__=="__main__":
    unittest.main()
