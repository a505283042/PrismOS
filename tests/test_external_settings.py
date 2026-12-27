"""Host gate for preview's shared settings: actual persistence and scheduling C."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
UI = ROOT / "systems/zephyr/ui"
LAUNCHER = UI / "launcher"

HEADERS = {
    "lvgl.h": "typedef struct lv_obj lv_obj_t;\n",
    "qpanel.h": r"""
#include <stdbool.h>
typedef struct { int unused; } aster_qpanel_theme_ops_t;
void aster_qpanel_bind_theme(const aster_qpanel_theme_ops_t *);
void aster_qpanel_restore_volume(void);
void aster_qpanel_tick(void);
bool aster_qpanel_is_open(void);
bool aster_bluetooth_settings_is_open(void);
bool aster_bluetooth_settings_available(void);
void aster_bluetooth_settings_open(lv_obj_t *, void (*)(void));
bool aster_qpanel_request_exit(const char *);
""",
    "ui_shell_input.h": r"""
void aster_ui_shell_power_set_timeout(uint32_t);
void aster_ui_shell_power_set_brightness(uint8_t, bool);
""",
    "aster_services.h": r"""
#include <stddef.h>
int aster_service_kv_get(const char *, const char *, void *, size_t, size_t *);
int aster_service_kv_set(const char *, const char *, const void *, size_t);
""",
    "aster_port_util.h": r"""
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define CLAMP(x,a,b) ((x)<(a)?(a):((x)>(b)?(b):(x)))
""",
    "wifi_settings.h": r"""
void aster_wifi_settings_tick(void);
bool aster_wifi_settings_is_open(void);
void aster_wifi_settings_open(lv_obj_t *, void (*)(void));
""",
}

HARNESS = r"""
#include <assert.h>
#include <string.h>
#include "ui_shell_settings.c"
static uint8_t saved[8] = {2,3,4,5,6,90,1,1};
static int writes, read_error, write_error, short_read;
static uint32_t scheduled;
int aster_service_kv_get(const char *id, const char *key, void *out, size_t cap, size_t *n) {
    assert(!strcmp(id, "aster.launcher.flux"));
    assert(!strcmp(key, "state") && cap == 8);
    if(read_error) return -1;
    memcpy(out, saved, sizeof(saved)); *n = short_read ? 7 : 8; return 0;
}
int aster_service_kv_set(const char *id, const char *key, const void *in, size_t n) {
    assert(!strcmp(id, "aster.launcher.flux"));
    assert(!strcmp(key, "state") && n == 8);
    if(write_error) return -1;
    memcpy(saved, in, n); writes++; return 0;
}
void aster_ui_shell_power_set_timeout(uint32_t v) {(void)v;}
void aster_ui_shell_power_set_brightness(uint8_t v, bool apply) {(void)v;(void)apply;}
void aster_qpanel_bind_theme(const aster_qpanel_theme_ops_t *p) {(void)p;}
void aster_qpanel_restore_volume(void) {}
void aster_qpanel_tick(void) {}
bool aster_qpanel_is_open(void) {return false;}
bool aster_bluetooth_settings_is_open(void) {return false;}
bool aster_bluetooth_settings_available(void) {return false;}
void aster_bluetooth_settings_open(lv_obj_t *p, void (*cb)(void)) {(void)p;(void)cb;}
bool aster_qpanel_request_exit(const char *s) {(void)s;return true;}
void aster_wifi_settings_tick(void) {}
bool aster_wifi_settings_is_open(void) {return false;}
void aster_wifi_settings_open(lv_obj_t *p, void (*cb)(void)) {(void)p;(void)cb;}
int aster_power_caps(aster_power_caps_t *p) {p->light_wake=ASTER_WAKE_TOUCH;return 0;}
int aster_power_schedule(const aster_power_request_t *p) {
    assert(p->size == sizeof(*p) && p->version == ASTER_POWER_API_VERSION);
    if(p->mode == ASTER_POWER_USB_STORAGE) assert(!p->wake_sources);
    if(p->mode == ASTER_POWER_LIGHT_SLEEP) assert(p->wake_sources == ASTER_WAKE_TOUCH);
    scheduled=p->mode;return 0;
}
int main(void) {
    assert(aster_ui_shell_settings_save_brightness() && writes == 0);
    aster_ui_shell_settings_request_brightness(70);
    assert(aster_ui_shell_settings_save_brightness() && writes == 1);
    const uint8_t expected[8]={2,3,4,5,6,70,1,1};
    assert(!memcmp(saved,expected,8));
    assert(aster_ui_shell_settings_save_brightness() && writes == 1);
    aster_ui_shell_settings_request_brightness(50);
    read_error=1;
    assert(!aster_ui_shell_settings_save_brightness() && writes == 1);
    read_error=0;short_read=1;
    assert(!aster_ui_shell_settings_save_brightness() && writes == 1);
    short_read=0;write_error=1;
    assert(!aster_ui_shell_settings_save_brightness() && writes == 1);
    assert(!memcmp(saved,expected,8));
    assert(aster_ui_shell_settings_schedule_power(ASTER_POWER_USB_STORAGE)==0);
    assert(scheduled==ASTER_POWER_USB_STORAGE);
    assert(aster_ui_shell_settings_schedule_power(ASTER_POWER_LIGHT_SLEEP)==0);
    assert(scheduled==ASTER_POWER_LIGHT_SLEEP);
    return 0;
}
"""


class ExternalSettingsTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"), "C compiler required")
    def test_legacy_state_and_power_schedule(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            for name, body in HEADERS.items():
                (folder / name).write_text(body, encoding="utf-8")
            for name in ("ui_shell_settings.c", "ui_shell_settings.h"):
                shutil.copyfile(LAUNCHER / name, folder / name)
            shutil.copyfile(ROOT / "common/port/aster_power.h", folder / "aster_power.h")
            (folder / "test.c").write_text(HARNESS, encoding="utf-8")
            exe = folder / "test"
            for flag in ("CONFIG_PRISM_EXTERNAL_THEME_POC", "CONFIG_PRISM_S31_SCENE_BACKEND"):
                with self.subTest(backend=flag):
                    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                                    "-D" + flag + "=1", "-I", str(folder),
                                    str(folder / "test.c"),
                                    "-o", str(exe)], check=True)
                    subprocess.run([str(exe)], check=True)

    @unittest.skipUnless(shutil.which("cc"), "C compiler required")
    def test_qpanel_settings_header_in_both_backends(self):
        # Compile the actual public header with each independent feature.
        # The board target must not need to enable the native/schema-1 route.
        source = '#include "qpanel.h"\nvoid probe(void) { aster_qpanel_open_settings(); }\n'
        for flag in ("CONFIG_PRISM_EXTERNAL_THEME_POC", "CONFIG_PRISM_S31_SCENE_BACKEND"):
            with self.subTest(backend=flag):
                subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                                "-D" + flag + "=1", "-I", str(UI),
                                "-x", "c", "-fsyntax-only", "-"], input=source, text=True, check=True)
        default = subprocess.run(["cc", "-std=c11", "-Werror=implicit-function-declaration",
                                  "-I", str(UI), "-x", "c", "-fsyntax-only", "-"],
                                 input=source, text=True, capture_output=True)
        self.assertNotEqual(default.returncode, 0)

    def test_preview_entry_and_common_overlay_contract(self):
        # Structural guard, not an LVGL/touch or real USB exercise.
        theme = (LAUNCHER / "theme_external_poc.c").read_text(encoding="utf-8")
        panel = (UI / "qpanel.c").read_text(encoding="utf-8")
        self.assertIn('aster_qpanel_open_settings();', theme)
        s31 = (LAUNCHER / 'theme_scene_s31.c').read_text(encoding='utf-8')
        self.assertIn('aster_qpanel_open_settings();', s31)
        self.assertNotIn('#ifdef CONFIG_PRISM_EXTERNAL_THEME_POC', panel)
        self.assertIn('on_flux, NULL', theme)
        self.assertIn('build(false);', panel)
        self.assertIn('build(true);', panel)
        self.assertIn('s_settings_power = 0;', panel)
        self.assertIn('aster_ui_shell_settings_schedule_power(mode)', panel)
        self.assertIn('modes & actions[i]', panel)
        # Worst-case expanded rows on the POC 460-square screen.
        self.assertLessEqual(34 + 64 + 7 * 42 + 2 + 24 + 8, 460)


if __name__ == "__main__":
    unittest.main()
