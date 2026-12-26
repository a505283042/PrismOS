"""S31 opt-in build wiring and actual ESP-IDF VFS -> shared JSON parser contract.

The VFS regression runs the firmware's port.c with its existing private host
SD-root hook; it is not a physical ESP-IDF/SDMMC or LCD test.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from test_external_theme_layout import VALID

ROOT = Path(__file__).resolve().parents[1]
RENDER = ROOT / "systems/espidf/components/aster_render"
UI = ROOT / "systems/espidf/components/aster_ui"
THEME = ROOT / "common/theme"

HARNESS = r"""
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <errno.h>
#include "aster_storage.h"
#include "prism_theme_layout.h"

bool fail_dma;
void lv_init(void) {}
int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *mode = argv[1];
    struct fs_dirent entry = {0};
    int rc = fs_stat(PRISM_LAYOUT_FILE, &entry);
    if (!strcmp(mode, "missing")) {
        assert(rc == -ENOENT);
        return 0;
    }
    assert(!rc);
    if (!strcmp(mode, "folder")) {
        assert(entry.type == FS_DIR_ENTRY_DIR);
        return 0;
    }
    assert(entry.type == FS_DIR_ENTRY_FILE);
    if (!strcmp(mode, "oversized")) {
        assert(entry.size > PRISM_LAYOUT_MAX_BYTES);
        return 0;
    }
    assert(entry.size > 0 && entry.size <= PRISM_LAYOUT_MAX_BYTES);
    struct fs_file_t file = {0};
    assert(!fs_open(&file, PRISM_LAYOUT_FILE, FS_O_READ));
    unsigned char *bytes = malloc(entry.size);
    assert(bytes);
    fail_dma = !strcmp(mode, "oom");
    rc = aster_fs_read_safe(&file, bytes, entry.size);
    if (fail_dma) {
        assert(rc == -ENOMEM);
        assert(!fs_close(&file) && !file.file);
        free(bytes);
        return 0;
    }
    assert(rc == (int)entry.size);
    unsigned char extra;
    assert(aster_fs_read_safe(&file, &extra, 1) == 0);
    assert(!fs_close(&file) && !file.file);
    prism_layout_t layout, original;
    memset(&layout, 0x3c, sizeof(layout));
    memcpy(&original, &layout, sizeof(layout));
    bool ok = prism_layout_parse(bytes, entry.size, &layout);
    if (!strcmp(mode, "invalid")) {
        assert(!ok && !memcmp(&layout, &original, sizeof(layout)));
    } else {
        assert(ok && layout.count == 4 && layout.bg == 0x14263a);
    }
    free(bytes);
    return 0;
}
"""

STUBS = {
    "esp_heap_caps.h": r"""#pragma once
#include <stddef.h>
#include <stdlib.h>
#include <stdbool.h>
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_DMA 2
#define MALLOC_CAP_SPIRAM 4
#define MALLOC_CAP_8BIT 8
extern bool fail_dma;
static inline void *heap_caps_malloc(size_t size, unsigned caps)
{ return fail_dma && (caps & MALLOC_CAP_DMA) ? NULL : malloc(size); }
""",
    "aster_mem.h": "#pragma once\n",
    "aster_storage.h": r"""#pragma once
#include <zephyr/fs/fs.h>
int aster_fs_read_safe(struct fs_file_t *, void *, size_t);
int aster_fs_write_safe(struct fs_file_t *, const void *, size_t);
""",
    "lvgl.h": "#pragma once\n#include <stdbool.h>\nvoid lv_init(void);\n",
}


class S31ExternalTheme(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc") and os.name == "posix", "host C compiler required")
    def test_real_idf_vfs_and_bounded_parser(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name, source in STUBS.items():
                (root / name).write_text(source, encoding="utf-8")
            (root / "fixture.c").write_text(HARNESS, encoding="utf-8")
            binary = root / "fixture"
            subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                            "-DASTER_IDF_HOST_TEST=1", "-I", str(root),
                            "-I", str(RENDER / "compat"), "-I", str(THEME),
                            str(RENDER / "port.c"), str(THEME / "prism_theme_layout.c"),
                            str(root / "fixture.c"), "-o", str(binary)], check=True)
            layout = root / "sd/aster/themes/prism.preview/desktop/layout.json"
            layout.parent.mkdir(parents=True)
            env = dict(os.environ, ASTER_TEST_SD_ROOT=str(root / "sd"))
            def run(mode):
                subprocess.run([str(binary), mode], env=env, check=True)
            run("missing")
            layout.mkdir()
            run("folder")
            layout.rmdir()
            layout.write_bytes(b"x" * 4097)
            run("oversized")
            layout.write_bytes(b'{"schema":2}')
            run("invalid")
            layout.write_text(json.dumps(VALID, ensure_ascii=False), encoding="utf-8")
            run("valid")
            run("oom")
            self.assertEqual(json.loads(layout.read_text(encoding="utf-8")), VALID)

    @unittest.skipUnless(shutil.which("cmake"), "CMake required")
    def test_component_opt_in_gate(self):
        # Execute the actual component registration script, stubbing IDF's
        # target plumbing only. Check source/define inclusion and board guards.
        script = r"""
function(idf_component_register)
    set(COMPONENT_LIB fixture PARENT_SCOPE)
endfunction()
function(target_sources target scope)
    set(SOURCES "${SOURCES};${ARGN}" PARENT_SCOPE)
endfunction()
function(target_include_directories target scope)
endfunction()
function(target_compile_definitions target scope)
    set(DEFINES "${DEFINES};${ARGN}" PARENT_SCOPE)
endfunction()
include("${COMPONENT}")
if(PRISM_EXTERNAL_THEME_POC)
    if(NOT SOURCES MATCHES "theme_external_poc.c" OR
       NOT SOURCES MATCHES "prism_theme_layout.c" OR
       NOT DEFINES MATCHES "CONFIG_PRISM_EXTERNAL_THEME_POC=1")
        message(FATAL_ERROR "External theme sources/define absent")
    endif()
else()
    if(SOURCES MATCHES "theme_external_poc.c" OR DEFINES MATCHES "CONFIG_PRISM_EXTERNAL_THEME_POC")
        message(FATAL_ERROR "Default build includes external theme")
    endif()
endif()
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "gate.cmake"
            path.write_text(script, encoding="utf-8")
            cmd = ["cmake", "-DCOMPONENT=" + (UI / "CMakeLists.txt").as_posix(),
                   "-DCONFIG_ASTER_BOARD_ID=fakepod-s31", "-DCONFIG_ASTER_DISPLAY_WIDTH=460",
                   "-DCONFIG_ASTER_DISPLAY_HEIGHT=460", "-DCONFIG_ASTER_BOARD_FAKEPOD_S31=ON",
                   "-DCONFIG_IDF_TARGET_ESP32S31=ON"]
            subprocess.run(cmd + ["-DPRISM_EXTERNAL_THEME_POC=OFF", "-P", str(path)], check=True)
            subprocess.run(cmd + ["-DPRISM_EXTERNAL_THEME_POC=ON", "-P", str(path)], check=True)
            for override in ("-DCONFIG_ASTER_BOARD_ID=osptek-p4",
                             "-DCONFIG_IDF_TARGET_ESP32S31=OFF",
                             "-DCONFIG_ASTER_DISPLAY_WIDTH=480"):
                result = subprocess.run(cmd + [override, "-DPRISM_EXTERNAL_THEME_POC=ON", "-P", str(path)],
                                        capture_output=True, text=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("requires FakePod ESP32-S31 460x460", result.stderr)


if __name__ == "__main__":
    unittest.main()
