"""PEN/1 exact decoding, bounds, deterministic particles and PAD2 events."""
import subprocess,tempfile,unittest,shutil
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
C=r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "prism_scene_board.h"
static void put(uint8_t *p,unsigned v){p[0]=v;p[1]=v>>8;}
int main(void){
    uint8_t b[12+3*24]={'P','E','N','1',1,0,1,0,3,0,0,0};
    unsigned types[3]={PRISM_ENV_RAIN,PRISM_ENV_STAR,PRISM_ENV_HALO};
    for(unsigned i=0;i<3;i++){
        uint8_t *p=b+12+i*24;
        unsigned v[10]={types[i],4,i?2:3,i?2:16,2,160,0,0,460,460};
        for(unsigned j=0;j<10;j++)put(p+j*2,v[j]);
        p[20]=0x44;p[21]=0x88;p[22]=0xff;
    }
    prism_environment_t e={0};assert(prism_environment_parse(b,sizeof(b),&e));
    prism_env_particle_t a[12],c[12];
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_CLEAR,0,a)==0);
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_RAIN,0,a)==4);
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_RAIN,200,c)==4);
    assert(memcmp(a,c,4*sizeof(*a)));
    assert(prism_environment_frame(&e,true,PRISM_WEATHER_CLEAR,200,a)==8);
    for(unsigned i=0;i<8;i++)assert(a[i].x+a[i].w<=460&&a[i].y+a[i].h<=460);
    b[14]=12;assert(prism_environment_parse(b,sizeof(b),&e));
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_RAIN,0,a)==12);
    assert(prism_environment_frame(&e,true,PRISM_WEATHER_CLEAR,0,a)==8);
    b[38]=12;assert(!prism_environment_parse(b,sizeof(b),&e));assert(e.count==3);b[38]=4;
    b[23]=0xff;assert(!prism_environment_parse(b,sizeof(b),&e));
    prism_action_catalog_t cat={.count=1,.interval=10,.chance=0};
    cat.clips[0]=(prism_action_clip_t){.frames=3,.fps=10,.weight=100,.repeats=1,.events=PRISM_EV_RAIN,.conditions=15,.priority=6};
    prism_action_state_t state;prism_action_reset(&state,1);bool sig;
    assert(!prism_behavior_tick(&state,&cat,0,false,false,false,PRISM_EV_RAIN,&sig));
    assert(prism_behavior_tick(&state,&cat,100,false,false,true,PRISM_EV_RAIN,&sig)==1);
    prism_environment_default(&e);
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_UNKNOWN,200,a)==0);
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_RAIN,200,a)==10);
    assert(prism_environment_frame(&e,true,PRISM_WEATHER_SNOW,200,a)==12);
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_CLEAR,200,a)==5);
    puts("PASS: automatic fallback and no fabricated weather");
    puts("PASS: PEN bounds, weather/day-night, deterministic motion, weather behavior, QoS");
}
'''
class EnvironmentTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"),"host compiler required")
    def test_native(self):
        with tempfile.TemporaryDirectory() as t:
            p=Path(t);(p/"h.c").write_text(C);theme=ROOT/"common/theme";gfx=ROOT/"common/gfx"
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-I",str(theme),"-I",str(gfx),str(p/"h.c"),str(theme/"prism_theme_scene.c"),str(theme/"prism_scene_board.c"),str(gfx/"prism_2d.c"),"-o",str(p/"h")],check=True)
            subprocess.run([str(p/"h")],check=True)
if __name__=="__main__":unittest.main()
