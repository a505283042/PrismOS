"""Host tests: adaptive policy, request/presentation cadence and real actor time."""
import subprocess
import tempfile
import unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
UI=ROOT/"systems/zephyr/ui/launcher"
C=r"""
#include "prism_anim_governor.h"
#include "prism_actor_runtime.h"
#include <assert.h>

int main(void){
    prism_anim_governor_t g={0};
    prism_anim_pacer_t p={0};
    assert(prism_anim_target_fps(PR_ANIM_NORMAL,12)==12);
    assert(prism_anim_target_fps(PR_ANIM_PROTECT,12)==6);
    assert(prism_anim_target_fps(PR_ANIM_PROTECT,20)==6);
    assert(prism_anim_target_fps(PR_ANIM_PROTECT,7)==4);
    assert(prism_anim_target_fps(PR_ANIM_PROTECT,1)==1);
    assert(prism_anim_target_fps(PR_ANIM_WARNING,12)==0);
    assert(prism_anim_target_fps(PR_ANIM_CRITICAL,12)==0);
    prism_anim_begin(&g,PR_ANIM_NORMAL,1000);
    assert(prism_anim_update(&g,PR_ANIM_PROTECT,1010));
    prism_anim_presented(&p,1010);prism_anim_requested(&p,1010);
    assert(!prism_anim_can_request(&p,g.mode,12,1176));
    assert(prism_anim_can_request(&p,g.mode,12,1177));
    assert(!prism_anim_can_present(&p,g.mode,12,1176));
    assert(prism_anim_can_present(&p,g.mode,12,1177));
    /* Delayed worker does not retain credits for a subsequent burst. */
    prism_anim_requested(&p,2000);prism_anim_presented(&p,2000);
    assert(!prism_anim_can_request(&p,g.mode,12,2001));
    assert(prism_anim_update(&g,PR_ANIM_WARNING,2100));
    assert(!prism_anim_can_request(&p,g.mode,12,9999));
    assert(!prism_anim_can_present(&p,g.mode,12,9999));
    assert(prism_anim_update(&g,PR_ANIM_CRITICAL,2200));
    assert(!prism_anim_update(&g,PR_ANIM_NORMAL,2300));
    assert(!prism_anim_update(&g,PR_ANIM_NORMAL,2549));
    /* Renewed pressure cancels a pending upgrade. */
    assert(!prism_anim_update(&g,PR_ANIM_CRITICAL,2550));
    assert(!prism_anim_update(&g,PR_ANIM_NORMAL,2600));
    assert(!prism_anim_update(&g,PR_ANIM_PROTECT,2700));
    assert(!prism_anim_update(&g,PR_ANIM_PROTECT,2949));
    assert(prism_anim_update(&g,PR_ANIM_PROTECT,2950));
    assert(g.hold_ms==850 && g.protect_ms==1090);
    assert(!prism_anim_update(&g,PR_ANIM_NORMAL,3000));
    assert(prism_anim_update(&g,PR_ANIM_NORMAL,3250));
    prism_anim_end(&g,3300);
    assert(!g.active && g.mode==PR_ANIM_NORMAL && g.protect_ms==1390);
    uint64_t hold=g.hold_ms;
    prism_anim_begin(&g,PR_ANIM_NORMAL,9999);
    assert(g.hold_ms==hold);
    /* Real actor phase: reduced presentation samples the original clip
     * timeline, while hold uses existing actor pause/resume semantics. */
    prism_actor_def_t def={.fps=10};
    for(unsigned k=0;k<PRISM_STATES;k++)def.clips[k].count=20;
    prism_actor_t actor;
    prism_actor_init(&actor,&def,1000);
    assert(prism_actor_tick(&actor,1300)&&actor.frame==3);
    prism_actor_pause(&actor,1400);
    assert(actor.frame==4 && actor.paused);
    assert(!prism_actor_tick(&actor,9000)&&actor.frame==4);
    prism_actor_resume(&actor,9000);
    assert(!prism_actor_tick(&actor,9000)&&actor.frame==4);
    assert(prism_actor_tick(&actor,9100)&&actor.frame==5);
    prism_actor_interact(&actor,9200);
    prism_actor_pause(&actor,9400);
    prism_actor_resume(&actor,20000);
    assert(actor.tap_until==21800);
    prism_actor_environment(&actor,true,false,21000);
    assert(actor.state==PR_TAP);
    prism_actor_environment(&actor,true,false,21800);
    assert(actor.state==PR_MUSIC&&actor.frame==0);
    return 0;
}
"""
class AdaptiveAnimation(unittest.TestCase):
    def test_policy_pacing_and_actor_clock(self):
        with tempfile.TemporaryDirectory() as td:
            p=Path(td);(p/"test.c").write_text(C)
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-I",str(UI),
                            str(p/"test.c"),str(UI/"prism_actor_runtime.c"),"-o",str(p/"test")],check=True)
            subprocess.run([str(p/"test")],check=True)

if __name__=="__main__":
    unittest.main()
