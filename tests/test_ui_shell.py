"""用原 UI Shell 和独立桩验证主题注册、调度、安全切换及回退。"""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
UI = ROOT / "systems/zephyr/ui/launcher"

STUBS = {
    "aster_device.h": """#include <stdbool.h>
enum { ASTER_DEVICE_METHOD_display_flush_drain_checked };
bool aster_device_has(int);
int aster_device_display_flush_drain_checked(void);
void aster_device_display_flush_drain(void);
""",
    "ui_lvgl.h": """void aster_ui_lvgl_request_frame(void);
void aster_ui_lvgl_pump(void);
""",
    "aster_power.h": """#include <stdbool.h>
bool aster_power_pending(void);
bool aster_power_activity_closing(void);
""",
    "aster_services.h": """#include <stddef.h>
int aster_service_kv_get(const char *,const char *,void *,size_t,size_t *);
int aster_service_kv_set(const char *,const char *,const void *,size_t);
void aster_service_logf(unsigned,const char *,...);
""",
    "aster_port_util.h": "#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))\n",
    "ui_shell_lifecycle.h": "#include <stdbool.h>\nbool aster_ui_shell_boot_busy(void);\n",
    "ui_shell_input.h": """#include <stdbool.h>
bool aster_ui_shell_input_contacts_down(void);
bool aster_ui_shell_power_is_off(void);
""",
    "ui_shell_settings.h": """#include "qpanel.h"
void aster_ui_shell_settings_bind_panel(const aster_qpanel_theme_ops_t *);
bool aster_ui_shell_settings_pages_open(void);
void aster_ui_shell_settings_request_exit(void);
""",
    "ui_shell_state.h": """#include <stdbool.h>
bool aster_ui_shell_storage_mounted(void);
""",
}

FIXTURE = r"""
#include <assert.h>
#include <string.h>
#include <stdbool.h>
#include <stddef.h>
#include "ui_shell.h"
#include "ui_theme.h"
static bool fvis,evis,yvis,fail,contacts,off,pages,power,closing,exit_open,boot_busy;
static bool available,preparing,prep_fail,drain_fail,frame_fail,kv_fail;
static unsigned frames,writes,drains,cancels;
static char stored[32];
static const aster_qpanel_theme_ops_t *panel;
static int init(void){return 0;}
static void request(void){}
static void page(int p){(void)p;}
static void tick(void){}
static uint32_t wait(void){return 37;}
static void palette(aster_qpanel_palette_t *p){p->bg=1;}
static void check_single(void){assert((int)fvis+(int)evis+(int)yvis<=1);}
static bool fshow(void){fvis=true;check_single();return true;}
static void fhide(aster_ui_hide_reason_t r){(void)r;fvis=false;}
static bool fv(void){return fvis;}
#define THEME_COMMON .init=init,.request_show=request,.show_page=page,.step_page=page, \
 .tick=tick,.idle_wait_ms=wait,.palette=palette
const aster_ui_theme_t aster_ui_theme_flux={.id="flux",.name="FLUX",THEME_COMMON,.show=fshow,.hide=fhide,.is_visible=fv,.can_switch=fv};
#ifdef CONFIG_PRISM_EXTERNAL_THEME_POC
static bool eshow(void){evis=true;check_single();return !fail;}
static void ehide(aster_ui_hide_reason_t r){(void)r;evis=false;}
static bool ev(void){return evis;}
#ifdef CONFIG_PRISM_STORYBOOK_POC
#define EXT_ID "prism.scene"
const aster_ui_theme_t prism_ui_theme_scene_engine=
#else
#define EXT_ID "prism.preview"
const aster_ui_theme_t prism_ui_theme_external_poc=
#endif
{.id=EXT_ID,.name="Scene",THEME_COMMON,.show=eshow,.hide=ehide,.is_visible=ev,.can_switch=ev};
#endif
#ifdef PRISM_FAIRY_EXPERIMENT
static bool yshow(void){yvis=true;check_single();return !fail;}
static void yhide(aster_ui_hide_reason_t r){(void)r;yvis=false;}
static bool yv(void){return yvis;}
static int prepare(void){return prep_fail?-1:preparing?0:1;}
static void cancel(void){cancels++;}
bool aster_ui_theme_fairy_available(void){return available;}
const aster_ui_theme_t aster_ui_theme_fairy={.id="fairy",.name="Fairy",THEME_COMMON,
 .show=yshow,.hide=yhide,.is_visible=yv,.can_switch=yv,.prepare=prepare,.cancel_prepare=cancel};
#endif
bool aster_device_has(int m){(void)m;return true;}
int aster_device_display_flush_drain_checked(void){drains++;return drain_fail?-1:0;}
void aster_device_display_flush_drain(void){assert(0);}
void aster_ui_lvgl_request_frame(void){}
void aster_ui_lvgl_pump(void){frames++;if(frame_fail)aster_ui_shell_theme_report_display_error();}
bool aster_power_pending(void){return power;}
bool aster_power_activity_closing(void){return closing;}
bool aster_ui_shell_input_contacts_down(void){return contacts;}
bool aster_ui_shell_boot_busy(void){return boot_busy;}
bool aster_ui_shell_power_is_off(void){return off;}
bool aster_ui_shell_settings_pages_open(void){return pages;}
bool aster_qpanel_exit_is_open(void){return exit_open;}
bool aster_ui_shell_storage_mounted(void){return true;}
void aster_ui_shell_settings_bind_panel(const aster_qpanel_theme_ops_t *p){panel=p;}
void aster_ui_shell_settings_request_exit(void){}
void aster_launcher_slider_stats(aster_launcher_slider_stats_t *o){o->value=42;}
void aster_service_logf(unsigned l,const char *s,...){(void)l;(void)s;}
int aster_service_kv_get(const char *o,const char *k,void *data,size_t cap,size_t *bytes){
 (void)o;(void)k;if(!stored[0])return -1;*bytes=strlen(stored)+1;assert(*bytes<=cap);memcpy(data,stored,*bytes);return 0;}
int aster_service_kv_set(const char *o,const char *k,const void *data,size_t bytes){
 (void)o;(void)k;assert(frames && bytes<=sizeof(stored));writes++;if(kv_fail)return -1;memcpy(stored,data,bytes);return 0;}
static void select_theme(const char *id){assert(aster_ui_shell_theme_request_id(id));aster_ui_shell_pump_idle();check_single();}
int main(int argc,char **argv){
 (void)argc;(void)argv;(void)fail;(void)available;(void)preparing;(void)prep_fail;(void)cancels;
 strcpy(stored,"probe");
 assert(!aster_ui_shell_init());aster_ui_shell_show();aster_ui_shell_bind_panel();aster_ui_shell_pump_idle();
 assert(fvis && !strcmp(stored,"flux") && !aster_ui_shell_theme_request_id("probe"));
 unsigned expected=1;
#ifdef CONFIG_PRISM_EXTERNAL_THEME_POC
 expected++;
#endif
 assert(panel->count()==(int)expected);
#ifdef CONFIG_PRISM_EXTERNAL_THEME_POC
 if(argc>1){
  const unsigned before=writes;
  if(!strcmp(argv[1],"frame")){frame_fail=true;select_theme(EXT_ID);assert(evis && writes==before);
   aster_ui_theme_stats_t stats={0};aster_ui_shell_theme_stats(&stats);assert(stats.fault);select_theme("flux");assert(evis);}
  else if(!strcmp(argv[1],"kv")){kv_fail=true;select_theme(EXT_ID);assert(evis && writes==before+1 && !strcmp(stored,"flux"));}
  else assert(0);
  return 0;
 }
#endif
#ifdef PRISM_FAIRY_EXPERIMENT
 available=true;assert(panel->count()==(int)expected+1);
 preparing=true;select_theme("fairy");assert(fvis && !yvis);
 aster_ui_shell_theme_cancel_pending();aster_ui_shell_pump_idle();assert(cancels);
 preparing=false;prep_fail=true;select_theme("fairy");assert(fvis && !yvis);
 prep_fail=false;select_theme("fairy");assert(yvis && !fvis && !strcmp(stored,"flux"));
 aster_ui_shell_hide();assert(!yvis);aster_ui_shell_show();assert(yvis);
 aster_ui_shell_hide();fail=true;aster_ui_shell_show();aster_ui_shell_pump_idle();assert(fvis && !yvis);fail=false;
#endif
#ifdef CONFIG_PRISM_EXTERNAL_THEME_POC
 contacts=true;select_theme(EXT_ID);assert(fvis);contacts=false;
 boot_busy=true;aster_ui_shell_pump_idle();assert(fvis);boot_busy=false;
 off=true;aster_ui_shell_pump_idle();assert(fvis);off=false;
 pages=true;aster_ui_shell_pump_idle();assert(fvis);pages=false;
 exit_open=true;aster_ui_shell_pump_idle();assert(fvis);exit_open=false;
 power=true;aster_ui_shell_pump_idle();assert(fvis);power=false;
 closing=true;aster_ui_shell_pump_idle();assert(fvis);closing=false;
 aster_ui_shell_theme_set_blocked(true);aster_ui_shell_pump_idle();assert(fvis);
 aster_ui_shell_theme_set_blocked(false);aster_ui_shell_pump_idle();assert(evis && !fvis);
#ifdef PRISM_FAIRY_EXPERIMENT
 select_theme("fairy");assert(yvis && !evis);available=false;assert(panel->count()==(int)expected+1);
 select_theme(EXT_ID);assert(evis && !yvis && panel->count()==(int)expected);
#endif
 select_theme("flux");assert(fvis && !evis);
 fail=true;select_theme(EXT_ID);assert(fvis && !evis);fail=false;
 select_theme(EXT_ID);assert(evis);aster_ui_shell_hide();fail=true;aster_ui_shell_show();aster_ui_shell_pump_idle();assert(fvis && !evis);fail=false;
 drain_fail=true;select_theme(EXT_ID);assert(fvis && !evis);
 aster_ui_theme_stats_t stats={0};aster_ui_shell_theme_stats(&stats);assert(stats.fault);
#else
 select_theme("flux");assert(fvis);
#endif
 return 0;
}
"""


class UiShellTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"), "缺少 C 编译器")
    def test_switch_transaction(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            for name, source in STUBS.items():
                (directory / name).write_text(source, encoding="utf-8")
            # 将真实实现复制到桩目录，使引号 include 先匹配桩，而非固件头。
            for name in ("ui_shell.c", "ui_shell.h", "ui_theme.h", "launcher.h"):
                shutil.copyfile(UI / name, directory / name)
            fixture = directory / "fixture.c"
            fixture.write_text(FIXTURE, encoding="utf-8")
            binary = directory / "fixture"
            for flags in ([], ["-DPRISM_FAIRY_EXPERIMENT=1"],
                          ["-DCONFIG_PRISM_EXTERNAL_THEME_POC=1"],
                          ["-DCONFIG_PRISM_EXTERNAL_THEME_POC=1", "-DPRISM_FAIRY_EXPERIMENT=1"],
                          ["-DCONFIG_PRISM_EXTERNAL_THEME_POC=1", "-DCONFIG_PRISM_STORYBOOK_POC=1"],
                          ["-DCONFIG_PRISM_EXTERNAL_THEME_POC=1", "-DCONFIG_PRISM_STORYBOOK_POC=1", "-DPRISM_FAIRY_EXPERIMENT=1"]):
                subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", *flags,
                                "-I", str(directory), "-I", str(UI.parent),
                                str(directory / "ui_shell.c"), str(fixture), "-o", str(binary)], check=True)
                subprocess.run([str(binary)], check=True)
                if "-DCONFIG_PRISM_EXTERNAL_THEME_POC=1" in flags:
                    for scenario in ("frame", "kv"):
                        subprocess.run([str(binary), scenario], check=True)


if __name__ == "__main__":
    unittest.main()
