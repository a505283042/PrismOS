/* SPDX-License-Identifier: MIT */
#include "prism_actor_runtime.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(int argc,char **argv){
    assert(argc==2);uint8_t b[PRISM_SCENE_SIZE];FILE *f=fopen(argv[1],"rb");assert(f);
    assert(fread(b,1,sizeof(b),f)==sizeof(b));assert(fgetc(f)==EOF);fclose(f);
    prism_scene_t scene;assert(prism_scene_parse(&scene,b,sizeof(b)));assert(!prism_scene_parse(&scene,b,sizeof(b)-1));
    uint8_t save=b[20],save_hi=b[21];b[20]=0;b[21]=0;assert(!prism_scene_parse(&scene,b,sizeof(b)));b[20]=save;b[21]=save_hi;
    assert(prism_scene_parse(&scene,b,sizeof(b)));
    prism_actor_t a,p;prism_actor_init(&a,&scene.actors[0],0);prism_actor_init(&p,&scene.actors[1],0);
    assert(a.def->fps==10&&p.def->fps==8);assert(prism_actor_tick(&a,100));assert(!prism_actor_tick(&p,100));assert(prism_actor_tick(&p,125));
    assert(prism_actor_select(&a,PR_SLEEP,1000));assert(a.def->clips[PR_SLEEP].count==21);
    assert(prism_actor_select(&p,PR_SLEEP,1000));assert(p.def->clips[PR_SLEEP].count==11);
    prism_actor_pause(&a,1200);assert(a.frame==2&&!prism_actor_tick(&a,5000));prism_actor_resume(&a,5000);assert(prism_actor_tick(&a,5100)&&a.frame==3);
    prism_actor_environment(&a,false,false,5200);assert(a.state==PR_IDLE);
    prism_actor_environment(&p,true,true,5200);assert(p.state==PR_MUSIC);
    prism_actor_interact(&a,5300);assert(a.state==PR_TAP&&a.frame==0);
    prism_actor_tick(&a,5400);assert(a.frame==1);
    prism_actor_interact(&a,5400);assert(a.frame==0); /* repeated tap restarts */
    uint64_t end=a.tap_until;
    prism_actor_environment(&a,true,true,5450);assert(a.state==PR_TAP);
    prism_actor_pause(&a,5450);prism_actor_environment(&a,true,true,end+1000);assert(a.state==PR_TAP);
    prism_actor_resume(&a,6450);assert(a.tap_until==end+1000);
    end=a.tap_until;prism_actor_environment(&a,false,true,end);assert(a.state==PR_SLEEP);
    prism_actor_environment(&a,true,true,end+1);assert(a.state==PR_MUSIC);
    for(unsigned i=0;i<1000;i++){uint64_t t=20000+i*1000;prism_actor_select(&a,(prism_state_t)(i%5),t);prism_actor_select(&p,(prism_state_t)(i%5),t);prism_actor_tick(&a,t+750);prism_actor_tick(&p,t+750);assert(a.frame<a.def->clips[a.state].count&&p.frame<p.def->clips[p.state].count);}
    printf("PASS: PRAC scene, 2 independent actors, malformed header rejection, tap/pause policy, 1000 state cycles; actor pixel buffers %u bytes\n",2*(prism_actor_max_bytes(a.def)+prism_actor_max_bytes(p.def)));
}
