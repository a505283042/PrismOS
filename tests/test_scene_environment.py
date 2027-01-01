"""PEN/1 and PEN/2 exact decoding, bounds, deterministic particles and PAD2 events."""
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
    prism_env_particle_t a[PRISM_ENV_MAX],c[PRISM_ENV_MAX];
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_CLEAR,0,a)==0);
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_RAIN,0,a)==4);
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_RAIN,200,c)==4);
    assert(memcmp(a,c,4*sizeof(*a)));
    assert(prism_environment_frame(&e,true,PRISM_WEATHER_CLEAR,200,a)==8);
    for(unsigned i=0;i<8;i++)assert(a[i].x+a[i].w<=460&&a[i].y+a[i].h<=460);
    b[14]=24;assert(prism_environment_parse(b,sizeof(b),&e));
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_RAIN,0,a)==24);
    assert(prism_environment_frame(&e,true,PRISM_WEATHER_CLEAR,0,a)==8);
    b[38]=21;assert(!prism_environment_parse(b,sizeof(b),&e));assert(e.count==3);b[38]=4;
    b[23]=0xff;assert(!prism_environment_parse(b,sizeof(b),&e));
    /* Same kind may occur in disjoint PEN2 profiles, but never overlap. */
    b[23]=0;memcpy(b,"PEN2",4);b[4]=2;
    uint8_t *second=b+12+24;memcpy(second,b+12,24);put(b+12+4,1);put(second+4,2);
    second[20]=0x99;
    assert(prism_environment_parse(b,sizeof(b),&e));
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_RAIN,0,a)==24);
    assert(prism_environment_frame(&e,true,PRISM_WEATHER_RAIN,0,c)==24);
    assert(a[0].color!=c[0].color);
    put(second+4,3);assert(!prism_environment_parse(b,sizeof(b),&e));assert(e.count==3);
    put(b+8,0);assert(prism_environment_parse(b,12,&e));assert(e.count==0);
    prism_action_catalog_t cat={.count=1,.interval=10,.chance=0};
    cat.clips[0]=(prism_action_clip_t){.frames=3,.fps=10,.weight=100,.repeats=1,.events=PRISM_EV_RAIN,.conditions=15,.priority=6};
    prism_action_state_t state;prism_action_reset(&state,1);bool sig;
    assert(!prism_behavior_tick(&state,&cat,0,false,false,false,PRISM_EV_RAIN,&sig));
    assert(prism_behavior_tick(&state,&cat,100,false,false,true,PRISM_EV_RAIN,&sig)==1);
    prism_environment_default(&e);
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_UNKNOWN,200,a)==0);
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_RAIN,200,a)==22);
    assert(prism_environment_frame(&e,true,PRISM_WEATHER_SNOW,200,a)==24);
    assert(prism_environment_frame(&e,false,PRISM_WEATHER_CLEAR,200,a)==18);
    assert(prism_environment_cloud_budget(&e)==12);
    unsigned expected[6][2]={{18,24},{22,22},{20,18},{22,24},{24,24},{18,18}};
    for(unsigned w=1;w<=6;w++)for(unsigned n=0;n<2;n++){
        unsigned count=prism_environment_frame(&e,n,(prism_scene_weather_t)w,400,a);
        assert(count==expected[w-1][n]);
        for(unsigned i=0;i<count;i++){
            assert(a[i].x+a[i].w<=460&&a[i].y+a[i].h<=460);
            assert(a[i].variant<3&&a[i].opacity<=255);
        }
        assert(prism_environment_frame(&e,n,(prism_scene_weather_t)w,400,c)==count);
        assert(!memcmp(a,c,count*sizeof(*a)));
    }
    prism_cloud_mask_t mask;prism_cloud_mask_default(&mask);
    assert(mask.count[0]==4&&mask.count[1]==4);
    uint8_t pcl[24]={'P','C','L','1',2,0,0,0};
    put(pcl+8,0);put(pcl+10,0);put(pcl+12,100);put(pcl+14,100);
    put(pcl+16,100);put(pcl+18,0);put(pcl+20,100);put(pcl+22,100);
    assert(prism_cloud_mask_parse(pcl,sizeof(pcl),&mask)&&mask.count[0]==2&&mask.count[1]==0);
    put(pcl+16,99);assert(!prism_cloud_mask_parse(pcl,sizeof(pcl),&mask)&&mask.rect[0][1].x==100);
    put(pcl+16,461);assert(!prism_cloud_mask_parse(pcl,sizeof(pcl),&mask));
    prism_action_catalog_t c3={.count=2,.interval=20,.chance=60};
    c3.clips[0]=(prism_action_clip_t){.weight=30,.events=PRISM_EV_IDLE,.cooldown=15};
    c3.clips[1]=(prism_action_clip_t){.weight=0,.events=PRISM_EV_IDLE,.cooldown=15};
    prism_action_upgrade_default(&c3);
    assert(c3.interval==7&&c3.chance==90&&c3.clips[0].cooldown==6&&c3.clips[1].cooldown==15);
    c3.interval=10;c3.chance=70;prism_action_upgrade_default(&c3);assert(c3.interval==10&&c3.chance==70);
    static uint8_t pixels[PRISM_CLOUD_PIXEL_FILE]={'P','C','L','2',0xcc,1,0xcc,1};
    pixels[8]=0xe4; /* 00,01,10,11 */
    assert(prism_cloud_pixel_mask_valid(pixels,sizeof(pixels)));
    assert(!prism_cloud_pixel_mask_valid(pixels,sizeof(pixels)-1));
    assert(prism_cloud_pixel_alpha(pixels+8,0,0)==0);
    assert(prism_cloud_pixel_alpha(pixels+8,1,0)==85);
    assert(prism_cloud_pixel_alpha(pixels+8,2,0)==170);
    assert(prism_cloud_pixel_alpha(pixels+8,3,0)==255);
    assert(prism_cloud_pixel_alpha(pixels+8,460,0)==0);
    uint8_t src[4]={255,240,150,120},dst[4]={0};
    prism_cloud_mask_tile(dst,src,4,1,pixels+8,0,0);
    assert(dst[0]==0&&dst[1]==80&&dst[2]==100&&dst[3]==120);
    prism_cloud_plane_t planes[2];
    assert(prism_cloud_pixel_parse(pixels,sizeof(pixels),planes));
    assert(prism_cloud_plane_alpha(&planes[0],3,0)==255);
    uint8_t crop[24]={'P','C','L','3',10,0,20,0,5,0,2,0,0,0,0,0,0,0,0,0,0xe4,3,0xff,0};
    assert(prism_cloud_pixel_parse(crop,sizeof(crop),planes));
    assert(prism_cloud_plane_alpha(&planes[0],11,20)==85);
    assert(prism_cloud_plane_alpha(&planes[0],14,20)==255);
    assert(prism_cloud_plane_alpha(&planes[0],10,21)==255);
    assert(prism_cloud_plane_alpha(&planes[0],15,20)==0);
    assert(prism_cloud_plane_alpha(&planes[1],10,20)==0);
    assert(!prism_cloud_pixel_parse(crop,sizeof(crop)-1,planes));
    crop[4]=255;crop[5]=1;assert(!prism_cloud_pixel_parse(crop,sizeof(crop),planes));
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
