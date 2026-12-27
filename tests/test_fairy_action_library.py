"""PAD decoder, scheduler and actual native renderer; no device timing claims."""
import shutil,subprocess,tempfile,unittest,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"tools"))
from make_fairy_action_fixture import actions
from test_fairy_streaming_library import HARNESS
# Reuse exact test I/O plumbing; replace main with PAD scenario.
C=HARNESS[:HARNESS.index("int main(")]+r'''
int main(int argc,char **argv) {
    assert(argc==2);root=argv[1];
    char data[16384];size_t n=read_file("manifest.json",data,sizeof(data));
    prism_scene_manifest_t m,scratch;assert(prism_scene_parse_scratch(data,n,&m,&scratch));assert(prism_board_library_base(&m));
    uint8_t pad[36];prism_action_catalog_t cat[2];prism_action_state_t b[2];
    for(unsigned i=0;i<2;i++){
        char path[60];snprintf(path,sizeof(path),"actors/a-%u-1.pad",i+1);
        assert(read_file(path,pad,sizeof(pad))==sizeof(pad));
        assert(prism_action_parse(pad,sizeof(pad),i+1,1,&cat[i]));
        pad[28]=101;assert(!prism_action_parse(pad,sizeof(pad),i+1,1,&cat[i]));
        prism_action_reset(&b[i],123+i);
    }
    bool sig=false;
    assert(!prism_action_tick(&b[0],&cat[0],0,true,true,false,&sig));
    for(unsigned t=200;t<=1000;t+=200)assert(!prism_action_tick(&b[0],&cat[0],t,true,false,false,&sig));
    for(unsigned t=1200;t<2000;t+=200)assert(!prism_action_tick(&b[0],&cat[0],t,true,true,false,&sig));
    assert(prism_action_tick(&b[0],&cat[0],2000,true,true,false,&sig)==1&&sig);
    assert(prism_action_tick(&b[1],&cat[1],2000,true,true,true,&sig)==1&&!sig);
    /* PAD2: low idle/tap, high tap, music, peer/night. */
    uint8_t v2[16+4*26]={ 'P','A','D','2',2,0,1,0,1,0,4,0,1,0,100,0 };
    const unsigned event[4]={PRISM_EV_IDLE,PRISM_EV_TAP,PRISM_EV_PLAY,PRISM_EV_PEER|PRISM_EV_NIGHT};
    const unsigned cond[4]={5,5,9,6},priority[4]={1,9,8,10};
    for(unsigned i=0;i<4;i++){
        uint8_t *p=v2+16+i*26;
        const unsigned values[13]={0,0,2,2,8,10,100,1,2,2,event[i],cond[i],priority[i]};
        for(unsigned k=0;k<13;k++){p[k*2]=values[k]&255;p[k*2+1]=values[k]>>8;}
    }
    prism_action_catalog_t c2;prism_action_state_t state;prism_action_reset(&state,42);
    assert(prism_action_parse(v2,sizeof(v2),1,1,&c2));
    v2[40]=16;assert(!prism_action_parse(v2,sizeof(v2),1,1,&c2));v2[40]=1;
    assert(!prism_behavior_tick(&state,&c2,0,false,false,true,0,&sig));
    for(unsigned t=200;t<1000;t+=200)assert(!prism_behavior_tick(&state,&c2,t,false,false,true,0,&sig));
    assert(prism_behavior_tick(&state,&c2,1000,false,false,true,0,&sig)==1&&sig);
    assert(prism_behavior_tick(&state,&c2,1100,false,false,false,PRISM_EV_TAP,&sig)==1&&!sig);
    assert(prism_behavior_tick(&state,&c2,1200,false,false,true,PRISM_EV_TAP,&sig)==2&&sig);
    assert(state.cooldown[0]>0);
    assert(prism_behavior_tick(&state,&c2,1300,false,false,true,PRISM_EV_TAP,&sig)==2&&!sig);
    assert(prism_behavior_tick(&state,&c2,1400,false,true,true,PRISM_EV_PLAY,&sig)==3&&sig);
    assert(!prism_behavior_tick(&state,&c2,1500,true,true,true,PRISM_EV_NIGHT,&sig));
    assert(prism_behavior_tick(&state,&c2,1600,true,false,true,PRISM_EV_PEER,&sig)==4&&!sig);
    assert(!prism_behavior_tick(&state,&c2,1700,false,false,true,PRISM_EV_DAWN,&sig));
    puts("PASS: PAD2 context, event, priority, cooldown, pressure and one-hop signal");
    const prism_board_scene_io_t io={NULL,alloc,release,read_range,checkpoint};
    prism_board_scene_t s;uint32_t choices[2]={1,1};assert(prism_board_scene_init(&s,&m,&io));
    assert(prism_board_scene_render(&s,0,600,PRISM_WEATHER_UNKNOWN,false,choices,0)==1);
    for(unsigned i=0;i<2;i++){prism_scene_sprite_t a;assert(prism_action_sprite(&cat[i],1,&a));assert(prism_board_scene_action(&s,i+1,1,&a,0));}
    assert(prism_board_scene_render(&s,1,600,PRISM_WEATHER_UNKNOWN,false,choices,0)==1);
    assert(pixel(s.canvas[1],320,300)==0x07e1);assert(pixel(s.canvas[1],360,300)==0x07e2);
    assert(pixel(s.canvas[0],320,300)==color(1,1,0));
    assert(prism_board_scene_render(&s,0,600,PRISM_WEATHER_UNKNOWN,true,choices,0)==1);
    assert(pixel(s.canvas[0],320,300)==0x07e1);
    assert(prism_action_tick(&b[0],&cat[0],2200,true,true,false,&sig)==1);
    uint32_t elapsed=b[0].elapsed_ms;
    assert(prism_action_tick(&b[0],&cat[0],10000,true,false,false,&sig)==1&&b[0].elapsed_ms==elapsed);
    for(unsigned t=10200;t<=10600;t+=200)assert(prism_action_tick(&b[0],&cat[0],t,true,true,false,&sig)==1);
    assert(!prism_action_tick(&b[0],&cat[0],10800,true,true,false,&sig));
    assert(!prism_action_tick(&b[1],&cat[1],10800,false,true,false,&sig));
    prism_board_scene_action_recover(&s);
    assert(prism_board_scene_render(&s,0,600,PRISM_WEATHER_UNKNOWN,false,choices,0)==1);
    assert(pixel(s.canvas[0],320,300)==color(1,1,0));
    assert(prism_board_scene_render(&s,1,1300,PRISM_WEATHER_UNKNOWN,false,choices,0)==1);
    assert(pixel(s.canvas[1],320,300)==color(1,1,2));
    assert(peak<PRISM_BOARD_SCENE_LIMIT);prism_board_scene_drop(&s);assert(live==0);
    puts("PASS: PAD validation, one-hop response, pressure pause, full duration, base fallback, night and bounded cleanup");
}
'''
class ActionTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"),"host compiler required")
    def test_native(self):
        with tempfile.TemporaryDirectory() as t:
            t=Path(t);pack=actions(t);h=t/"h.c";h.write_text(C);exe=t/"h"
            theme=ROOT/"common/theme";gfx=ROOT/"common/gfx"
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-Wno-unused-function","-I",str(theme),"-I",str(gfx),str(h),str(theme/"prism_scene_board.c"),str(theme/"prism_theme_scene.c"),str(gfx/"prism_2d.c"),"-o",str(exe)],check=True)
            subprocess.run([str(exe),str(pack)],check=True)
if __name__=="__main__":unittest.main()
