/* SPDX-License-Identifier: MIT */
/* Development-only adapter. All LVGL and actions stay on the existing
 * UI owner; no guest/VM, code loading, new frame buffer or timer task. */
#include "ui_theme.h"
#include "ui_shell.h"
#include "ui_shell_input.h"
#include "ui_shell_lifecycle.h"
#include "ui_shell_settings.h"
#include "ui_shell_state.h"
#include "ui_lvgl.h"
#include "ui_font.h"
#include "gesture.h"
#include "prism_theme_layout.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

enum { MAX_ROWS = 6, ROW_H = 48, NAV_H = 40, GAP = 8, MARGIN = 20 };
static prism_layout_t layout;
static lv_obj_t *root, *clock_label, *catalog, *notice;
static bool ready, want_show, launch_queued;
static int page, page_delta, list_width, list_height;
static char row_ids[MAX_ROWS][64], pending_id[64], last_clock[16];
static uint32_t clock_updated;

static bool read_layout(prism_layout_t *out)
{
    aster_os_entry_t entry;
    if (!aster_ui_shell_storage_mounted() ||
        aster_os_stat(PRISM_LAYOUT_FILE, &entry) ||
        entry.type != ASTER_OS_FILE || !entry.size || entry.size > PRISM_LAYOUT_MAX_BYTES)
        return false;
    size_t len = (size_t)entry.size, got = 0;
    unsigned char *bytes = aster_os_alloc_external(len);
    if (!bytes)
        return false;
    aster_os_file_t file = {0};
    bool ok = aster_os_file_open(&file, PRISM_LAYOUT_FILE, ASTER_OS_READ) == 0;
    if (ok) {
        while (got < len) {
            int n = aster_os_file_read(&file, bytes + got, len - got);
            if (n <= 0 || (size_t)n > len - got) break;
            got += (size_t)n;
        }
        unsigned char extra;
        ok = got == len && aster_os_file_read(&file, &extra, 1) == 0;
        if (aster_os_file_close(&file)) ok = false;
        if (ok) ok = prism_layout_parse(bytes, len, out);
    }
    aster_os_free_external(bytes);
    return ok;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, unsigned px, int width)
{
    lv_obj_t *obj = lv_label_create(parent);
    if (!obj) return NULL;
    aster_ui_font_warm(px, text);
    lv_obj_set_style_text_font(obj, aster_ui_font(px), 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(layout.fg), 0);
    lv_obj_set_width(obj, width);
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(obj, text);
    return obj;
}

static void on_flux(lv_event_t *event)
{
    (void)event;
    (void)aster_ui_shell_theme_request_id("flux");
}

static void on_settings(lv_event_t *event)
{
    (void)event;
    if (ready && !pending_id[0] && !launch_queued)
        aster_qpanel_open_settings();
}

static void on_launch(lv_event_t *event)
{
    const char *id = lv_event_get_user_data(event);
    if (!launch_queued && !pending_id[0] && id && id[0])
        snprintf(pending_id, sizeof(pending_id), "%s", id);
}

static void on_page(lv_event_t *event)
{
    if (!launch_queued && !pending_id[0])
        page_delta = (int)(intptr_t)lv_event_get_user_data(event);
}

static bool button(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                   lv_event_cb_t cb, void *data)
{
    lv_obj_t *obj = lv_button_create(parent);
    if (!obj) return false;
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(layout.surface), 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(layout.accent), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obj, 10, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *caption = label(obj, text, 16, w - 12);
    if (!caption) return false;
    lv_obj_center(caption);
    lv_obj_add_event_cb(obj, cb, LV_EVENT_CLICKED, data);
    return true;
}

/* Only a bounded window of the live catalogue is instantiated. Each row
 * owns its ID; we never launch a stale index or accept an ID from JSON. */
static bool render_catalog(void)
{
    if (!catalog) return false;
    lv_obj_clean(catalog);
    notice = NULL;
    memset(row_ids, 0, sizeof(row_ids));
    int rows = (list_height - NAV_H) / ROW_H;
    if (rows < 1) return false;
    if (rows > MAX_ROWS) rows = MAX_ROWS;
    int count = aster_ui_shell_catalog_count();
    if (count < 0) count = 0;
    if (count > ASTER_SERVICE_MAX_APPS) count = ASTER_SERVICE_MAX_APPS;
    int pages = count ? (count + rows - 1) / rows : 1;
    if (page < 0) page = 0;
    if (page >= pages) page = pages - 1;
    if (!count) {
        lv_obj_t *empty = label(catalog, "No installed apps", 16, list_width);
        if (!empty) return false;
        lv_obj_set_pos(empty, 0, 6);
    }
    for (int i = 0; i < rows && page * rows + i < count; ++i) {
        aster_service_app_t app = {0};
        if (!aster_ui_shell_catalog_snapshot(page * rows + i, &app)) continue;
        app.id[sizeof(app.id) - 1] = 0;
        app.name[sizeof(app.name) - 1] = 0;
        if (!app.id[0]) continue;
        snprintf(row_ids[i], sizeof(row_ids[i]), "%s", app.id);
        if (!button(catalog, app.name[0] ? app.name : app.id, 0, i * ROW_H,
                    list_width, ROW_H - GAP, on_launch, row_ids[i]))
            return false;
    }
    int y = list_height - NAV_H;
    char caption[32];
    snprintf(caption, sizeof(caption), "%d / %d", page + 1, pages);
    notice = label(catalog, caption, 16, list_width - 128);
    if (!notice) return false;
    lv_obj_set_pos(notice, 64, y + 10);
    if (page > 0 && !button(catalog, "<", 0, y, 56, NAV_H - 4,
                            on_page, (void *)(intptr_t)-1))
        return false;
    if (page + 1 < pages &&
        !button(catalog, ">", list_width - 56, y, 56, NAV_H - 4,
                on_page, (void *)(intptr_t)1))
        return false;
    aster_ui_shell_catalog_ack();
    return true;
}

static void update_clock(bool force)
{
    if (!clock_label) return;
    uint32_t now = aster_os_uptime32();
    if (!force && now - clock_updated < 250u) return;
    clock_updated = now;
    aster_time_info_t t = {0};
    char value[16] = "--:--:--";
    if (!aster_ui_shell_wall_clock(&t) && t.hour < 24 && t.minute < 60 && t.second < 60)
        snprintf(value, sizeof(value), "%02u:%02u:%02u",
                 (unsigned)t.hour, (unsigned)t.minute, (unsigned)t.second);
    if (force || strcmp(last_clock, value)) {
        snprintf(last_clock, sizeof(last_clock), "%s", value);
        aster_ui_font_warm(32, value);
        lv_label_set_text(clock_label, value);
    }
}

static bool poc_show(void)
{
    if (ready) return true;
    if (aster_ui_lvgl_width() != 460 || aster_ui_lvgl_height() != 460 ||
        !read_layout(&layout)) {
        aster_service_logf(2, "external POC: layout missing, invalid or unsupported display");
        return false;
    }
    lv_obj_t *screen = aster_ui_lvgl_screen();
    if (!screen) return false;
    aster_ui_shell_input_prepare_show();
    aster_ui_fonts_prepare(460, 460, "External desktop");
    aster_ui_shell_clear_for_show();
    root = lv_obj_create(screen);
    if (!root) return false;
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_style_bg_color(root, lv_color_hex(layout.bg), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    /* Order comes from verified external data; list uses the remaining height. */
    list_width = 460 - 2 * MARGIN;
    list_height = 460 - 2 * MARGIN - GAP * (int)(layout.count - 1);
    const int heights[] = {28, 56, 0, 44};
    for (unsigned i = 0; i < layout.count; ++i)
        list_height -= heights[layout.nodes[i].kind];
    int y = MARGIN;
    for (unsigned i = 0; i < layout.count; ++i) {
        const prism_layout_node_t *n = &layout.nodes[i];
        int h = heights[n->kind];
        switch (n->kind) {
        case PRISM_NODE_TITLE: {
            lv_obj_t *title = label(root, n->text, 20, list_width);
            if (!title) return false;
            lv_obj_set_pos(title, MARGIN, y);
            break;
        }
        case PRISM_NODE_CLOCK:
            clock_label = label(root, "--:--:--", 32, list_width);
            if (!clock_label) return false;
            lv_obj_set_pos(clock_label, MARGIN, y + 8);
            update_clock(true);
            break;
        case PRISM_NODE_APPS:
            h = list_height;
            catalog = lv_obj_create(root);
            if (!catalog) return false;
            lv_obj_remove_style_all(catalog);
            lv_obj_clear_flag(catalog, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_pos(catalog, MARGIN, y);
            lv_obj_set_size(catalog, list_width, h);
            if (!render_catalog()) return false;
            break;
        case PRISM_NODE_FLUX:
            /* The rescue action is still supplied by schema 1. Settings is
             * a host-owned entry alongside it, so installed layouts need
             * neither a schema migration nor a new privileged JSON action. */
            if (!button(root, "设置", MARGIN, y, (list_width - GAP) / 2, h,
                        on_settings, NULL) ||
                !button(root, n->text, MARGIN + (list_width + GAP) / 2, y,
                        (list_width - GAP) / 2, h, on_flux, NULL))
                return false;
            break;
        }
        y += h + GAP;
    }
    ready = true;
    want_show = false;
    aster_ui_shell_settings_on_show();
    aster_ui_shell_volume_discard_pending();
    aster_service_logf(3, "external POC: mounted %s", PRISM_LAYOUT_THEME_ID);
    return true;
}

static void poc_hide(aster_ui_hide_reason_t reason)
{
    (void)reason;
    if (root) {
        aster_ui_shell_input_prepare_hide();
        aster_ui_shell_clear_for_hide();
    }
    root = clock_label = catalog = notice = NULL;
    ready = want_show = launch_queued = false;
    pending_id[0] = last_clock[0] = 0;
    memset(row_ids, 0, sizeof(row_ids));
    page = page_delta = 0;
    memset(&layout, 0, sizeof(layout));
}

static void poc_touch(const aster_touch_evt_t *event)
{
    bool down = event->action != ASTER_TOUCH_UP;
    aster_gest_t gesture = aster_gesture_feed(event->x, event->y, down,
        aster_qpanel_allow(true), aster_ui_lvgl_height());
    aster_ui_lvgl_pointer(event->x, event->y, down);
    if (aster_qpanel_on_gesture(gesture, ASTER_QPANEL_OVER_LAUNCHER))
        lv_indev_wait_release(aster_ui_lvgl_indev());
}

static void reset_drag(void) {}
static int poc_init(void) { return 0; }
static void request_show(void) { want_show = true; }
static void show_page(int dir) { (void)dir; page_delta = -MAX_ROWS * ASTER_SERVICE_MAX_APPS; }
static void step_page(int dir) { if (dir) page_delta = dir > 0 ? 1 : -1; }
static bool visible(void) { return ready; }
static bool can_switch(void) { return ready && !pending_id[0] && !launch_queued; }
static uint32_t idle_wait(void) { return aster_ui_shell_power_is_off() ? 25 : 10; }

static void power_error(void)
{
    if (notice) lv_label_set_text(notice, "Power error");
}

static void poc_tick(void)
{
    if (aster_ui_shell_boot_frame_consumed(ready)) return;
    if (!ready && want_show) {
        want_show = false;
        if (!poc_show()) {
            poc_hide(ASTER_UI_HIDE_REFRESH);
            aster_ui_shell_theme_report_mount_failure();
            return;
        }
    }
    if (!ready) return;
    if (!aster_ui_shell_power_is_off() && aster_ui_fonts_poll())
        lv_obj_invalidate(aster_ui_lvgl_screen());
    if (!pending_id[0] && !launch_queued && !aster_qpanel_is_open() &&
        !aster_ui_shell_settings_pages_open() && !aster_ui_shell_input_contacts_down() &&
        (page_delta || aster_ui_shell_catalog_dirty())) {
        page += page_delta;
        page_delta = 0;
        if (!render_catalog()) {
            /* Shell drains the previous frame before releasing the tree. */
            aster_ui_shell_theme_report_mount_failure();
            return;
        }
    }
    aster_ui_shell_input_poll(poc_touch, reset_drag);
    if (aster_ui_shell_power_is_off()) {
        aster_launcher_power_tick();
        if (aster_ui_shell_power_is_off()) return;
    }
    if (pending_id[0]) {
        aster_service_app_t record;
        if (!aster_qpanel_is_open() && !aster_ui_shell_settings_pages_open() &&
            aster_ui_shell_catalog_find(pending_id, &record))
            launch_queued = aster_ui_shell_app_start(pending_id) == 0;
        pending_id[0] = 0;
        if (!launch_queued && notice) {
            lv_label_set_text(notice, "Launch failed");
        }
    }
    update_clock(false);
    aster_ui_shell_settings_flush_brightness();
    aster_ui_shell_volume_flush();
    aster_ui_shell_settings_tick();
    if (!aster_ui_shell_power_is_off()) aster_ui_lvgl_pump();
}

static void palette(aster_qpanel_palette_t *out)
{
    /* Qpanel owns its actions; this adapter supplies colours only. */
    *out = ready ? (aster_qpanel_palette_t){
        .bg = layout.bg, .fg = layout.fg, .dim = layout.fg,
        .surface = layout.surface, .accent = layout.accent
    } : (aster_qpanel_palette_t){
        .bg = 0x112538, .fg = 0xffffff, .dim = 0xbcdaf2,
        .surface = 0x244c70, .accent = 0x79c6ff
    };
}

const aster_ui_theme_t prism_ui_theme_external_poc = {
    .id = PRISM_LAYOUT_THEME_ID, .name = "External POC",
    .init = poc_init, .show = poc_show, .hide = poc_hide,
    .request_show = request_show, .show_page = show_page, .step_page = step_page,
    .tick = poc_tick, .idle_wait_ms = idle_wait, .is_visible = visible,
    .can_switch = can_switch, .palette = palette, .power_error = power_error,
};
