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
#ifdef CONFIG_PRISM_STORYBOOK_POC
#include "prism_theme_scene.h"
#include "prism_2d.h"
#include <src/misc/cache/instance/lv_image_cache.h>
#endif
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

#ifdef CONFIG_PRISM_STORYBOOK_POC
/* Desktop-only, synchronous native port. Never compile this background
 * mutation path into a board build before drain/lifetime validation. */
#define SCENE_ENGINE_ID "prism.scene"
static char selected_scene_id[PRISM_SCENE_ID_BYTES];
static bool story;
static prism_scene_manifest_t scene;
static uint8_t *scene_pixels, *scene_composed;
static bool scene_use_2d, scene_2d_background_dirty = true;
static prism_2d_stamp_t scene_2d_previous[PRISM_SCENE_MAX_SPRITES];
static uint32_t scene_2d_rects, scene_2d_pixels, scene_2d_full, scene_2d_updates;
static lv_image_dsc_t scene_image;
static lv_obj_t *scene_bg, *scene_date, *scene_brand, *scene_status;
static int scene_period = -1, preview_minute = -1;
static const char *scene_bg_path; /* Pointer into the mounted manifest. */
static prism_scene_weather_t preview_weather = PRISM_WEATHER_UNKNOWN;
static bool preview_playing, preview_motion = true;
static bool scene_state_dirty = true, scene_visual_dirty = true, scene_anim_paused = true;
static uint32_t scene_mask, scene_allocated, scene_anim_elapsed, scene_anim_last, scene_anim_rendered;
static uint32_t scene_choices[PRISM_SCENE_ACTOR_SLOTS];
static prism_scene_actor_t scene_actors[PRISM_SCENE_ACTOR_SLOTS];
static uint32_t scene_budget = PRISM_SCENE_LAYER_DEFAULT, scene_peak;
static uint32_t scene_effective_limit(void)
{
    return scene_budget;
}

/* Experimental compositor selected only outside a mounted scene. */
bool prism_scene_engine_preview_renderer(int mode)
{
    if (story || (mode != 0 && mode != 1)) return false;
    scene_use_2d = mode != 0;
    return true;
}

void prism_scene_engine_preview_damage(uint32_t *mode, uint32_t *rects, uint32_t *pixels,
                                       uint32_t *full, uint32_t *updates)
{
    *mode = scene_use_2d; *rects = scene_2d_rects; *pixels = scene_2d_pixels;
    *full = scene_2d_full; *updates = scene_2d_updates;
}

/* Native control accepts a new profile only while Storybook is unmounted.
 * No change to the production SDK or the UI shell's board config. */
bool prism_scene_engine_preview_budget(int mib)
{
    if (story || mib < 1 || mib > 3) return false;
    scene_budget = (uint32_t)mib * 1024u * 1024u;
    return true;
}

/* Select an arbitrary validated external manifest root before mount.
 * The shell route remains prism.scene; data identity is independent. */
bool prism_scene_engine_select(const char *id)
{
    if (story || !prism_scene_valid_id(id)) return false;
    if (strcmp(selected_scene_id, id)) memset(scene_choices, 0, sizeof(scene_choices));
    snprintf(selected_scene_id, sizeof(selected_scene_id), "%s", id);
    return true;
}

void prism_scene_engine_preview_cache(uint32_t *limit, uint32_t *resident,
                                    uint32_t *peak, uint32_t *schema)
{
    *limit = scene_effective_limit();
    *resident = scene_allocated;
    *peak = scene_peak;
    *schema = scene.schema;
}
/* Requests are queued on the same native UI owner as state and clock preview. */
bool prism_scene_engine_preview_actor(int slot, int variant)
{
    if (!story || !ready || slot < 1 || slot > (int)PRISM_SCENE_ACTOR_SLOTS || variant < 1)
        return false;
    for (unsigned i = 0; i < PRISM_SCENE_ACTOR_SLOTS; ++i)
        if (scene_actors[i].phase != PRISM_ACTOR_IDLE) return false;
    return prism_scene_actor_request(&scene_actors[slot-1], (uint32_t)variant,
                                     scene.actor_count[slot-1], scene_anim_elapsed);
}

void prism_scene_engine_preview_actors(uint32_t *counts, uint32_t *active, uint32_t *phases)
{
    for (unsigned i = 0; i < PRISM_SCENE_ACTOR_SLOTS; ++i) {
        counts[i] = scene.actor_count[i];
        active[i] = scene_actors[i].active;
        phases[i] = scene_actors[i].phase;
    }
}

typedef struct {
    uint8_t *pixels;
    lv_image_dsc_t image;
    lv_obj_t *obj;
    unsigned frame, bpp;
    prism_scene_frame_cache_t cache;
    uint32_t bytes;
    uint8_t opacity;
} scene_sprite_t;
static scene_sprite_t scene_sprites[PRISM_SCENE_MAX_SPRITES];
static lv_obj_t *scene_particles[PRISM_SCENE_WEATHER_PARTICLES];

bool prism_scene_engine_preview_minute(int minute)
{
    if (minute < -1 || minute >= 1440) return false;
    if (preview_minute != minute) scene_state_dirty = true;
    preview_minute = minute;
    return true;
}

bool prism_scene_engine_preview_state(int weather, int playing, int motion)
{
    if (weather < PRISM_WEATHER_UNKNOWN || weather > PRISM_WEATHER_FOG ||
        (playing != 0 && playing != 1) || (motion != 0 && motion != 1)) return false;
    if ((int)preview_weather != weather || preview_playing != (bool)playing ||
        preview_motion != (bool)motion) {
        scene_state_dirty = scene_visual_dirty = true;
        if (preview_motion != (bool)motion) scene_anim_paused = true;
        preview_weather = (prism_scene_weather_t)weather;
        preview_playing = playing != 0;
        preview_motion = motion != 0;
    }
    return true;
}

static bool scene_path(char *path, size_t size, const char *relative)
{
    int n = snprintf(path, size, "/SD:/aster/themes/%s/%s", selected_scene_id, relative);
    return n >= 0 && (size_t)n < size;
}

static bool scene_stat(void *context, const char *relative, uint32_t size)
{
    (void)context;
    char path[128];
    aster_os_entry_t entry;
    return aster_ui_shell_storage_mounted() && scene_path(path, sizeof(path), relative) &&
           !aster_os_stat(path, &entry) && entry.type == ASTER_OS_FILE && entry.size == size;
}

/* Whole-file manifest/sky reads and seekable sprite frame reads share the
 * same exact file-length check. Bounded per read; no transient whole-file
 * allocation for animation. Native UI owner only; no board I/O task yet. */
static bool scene_read_range(const char *relative, uint32_t total,
                             uint32_t offset, uint8_t *data, size_t size)
{
    char path[128];
    if (!data || !size || offset > total || size > total - offset ||
        !scene_stat(NULL, relative, total) || !scene_path(path, sizeof(path), relative))
        return false;
    aster_os_file_t file = {0};
    if (aster_os_file_open(&file, path, ASTER_OS_READ)) return false;
    bool ok = !offset || !aster_os_file_seek(&file, offset, ASTER_OS_SEEK_SET);
    size_t got = 0;
    while (ok && got < size) {
        size_t chunk = size - got > 32768u ? 32768u : size - got;
        int n = aster_os_file_read(&file, data + got, chunk);
        if (n <= 0 || (size_t)n > chunk) { ok = false; break; }
        got += (size_t)n;
    }
    unsigned char extra;
    ok = ok && got == size &&
        (offset + size != total || aster_os_file_read(&file, &extra, 1) == 0);
    if (aster_os_file_close(&file)) ok = false;
    return ok;
}

static bool scene_read(const char *relative, uint8_t *data, size_t size)
{
    return size <= UINT32_MAX && scene_read_range(relative, (uint32_t)size, 0, data, size);
}

static bool scene_manifest(void)
{
    aster_os_entry_t entry;
    char manifest_path[128];
    if (!prism_scene_valid_id(selected_scene_id) || !scene_path(manifest_path, sizeof(manifest_path), "manifest.json") ||
        !aster_ui_shell_storage_mounted() || aster_os_stat(manifest_path, &entry) ||
        entry.type != ASTER_OS_FILE || !entry.size || entry.size > PRISM_SCENE_MAX_BYTES)
        return false;
    uint8_t *data = aster_os_alloc_external((size_t)entry.size);
    if (!data) return false;
    bool ok = scene_read("manifest.json", data, (size_t)entry.size) &&
        prism_scene_parse(data, (size_t)entry.size, &scene) &&
        !strcmp(scene.id, selected_scene_id) &&
        prism_scene_check_assets(&scene, scene_stat, NULL);
    if (ok && !scene_use_2d)
        for (unsigned i = 0; i < scene.sprite_count; ++i)
            if (scene.sprites[i].motion == PRISM_MOTION_PATH) ok = false;
    uint32_t expanded_budget;
    /* The new backend owns an extra RGB565 composition canvas. Keep the
     * existing expanded peak as a conservative bound, even though unlit
     * sprites remain packed; the selected budget includes BOTH canvases. */
    uint32_t limit = scene_budget - (scene_use_2d ? PRISM_SCENE_BG_BYTES : 0u);
    if (ok) ok = prism_scene_desktop_cache_for(&scene, limit, &expanded_budget);
    aster_os_free_external(data);
    return ok;
}
#endif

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

#ifdef CONFIG_PRISM_STORYBOOK_POC
static void on_apps(lv_event_t *event)
{
    (void)event;
    if (!catalog || launch_queued || pending_id[0]) return;
    if (lv_obj_has_flag(catalog, LV_OBJ_FLAG_HIDDEN))
        lv_obj_remove_flag(catalog, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(catalog, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *scene_label(const char *value, unsigned px, prism_scene_ui_slot_t slot)
{
    const prism_scene_rect_t *r = &scene.ui[slot];
    lv_obj_t *obj = label(root, value, px, r->width);
    if (!obj) return NULL;
    lv_obj_set_pos(obj, r->x, r->y);
    lv_obj_set_size(obj, r->width, r->height);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_LEFT, 0);
    return obj;
}

static void scene_visible(lv_obj_t *obj, bool visible)
{
    bool hidden = lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
    if (visible && hidden) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else if (!visible && !hidden) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *scene_effect_box(void)
{
    lv_obj_t *obj = lv_obj_create(root);
    if (!obj) return NULL;
    lv_obj_remove_style_all(obj);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    return obj;
}

/* Reader for one streamed frame. File offsets are relative to the packed
 * sequence, regardless of the renderer's expanded in-memory format. */
static bool scene_read_sprite_frame(void *context, uint32_t offset,
                                    uint32_t packed, uint8_t *target, size_t capacity)
{
    const prism_scene_sprite_t *data = context;
    if (!scene_read_range(data->path, data->bytes, offset, target, packed)) return false;
    if (capacity != packed && !prism_scene_expand_argb8888(target, packed, capacity))
        return false;
    if (data->lit && !prism_scene_tint_argb8888(target, capacity,
        scene.light_rgb[scene_period], scene.light_strength[scene_period])) return false;
    return true;
}

static bool scene_select_frame(unsigned i, unsigned frame, const uint8_t **out)
{
    scene_sprite_t *s = &scene_sprites[i];
    const prism_scene_sprite_t *data = &scene.sprites[i];
    return prism_scene_select_frame(data, s->bpp, s->pixels, s->bytes, frame,
        &s->cache, scene_read_sprite_frame, (void *)data, out);
}

static bool scene_load_one(unsigned i)
{
    const prism_scene_sprite_t *data = &scene.sprites[i];
    scene_sprite_t *s = &scene_sprites[i];
    if (s->pixels) return true;
    unsigned bpp = scene_use_2d && !data->lit ? 3u : 4u;
    uint32_t bytes = prism_scene_resident_bytes(data, bpp);
    uint32_t limit = scene_effective_limit();
    if (!bytes || scene_allocated > limit - PRISM_SCENE_SCRATCH_RESERVE ||
        bytes > limit - PRISM_SCENE_SCRATCH_RESERVE - scene_allocated) return false;
    s->pixels = aster_os_alloc_external(bytes);
    if (!s->pixels) return false;
    s->bytes = bytes; s->bpp = bpp;
    scene_allocated += bytes;
    if (scene_allocated > scene_peak) scene_peak = scene_allocated;
    const uint8_t *first = s->pixels;
    if (data->frames > PRISM_SCENE_CACHE_FRAMES) {
        if (!scene_select_frame(i, 0, &first)) return false;
    } else {
        if (!scene_read(data->path, s->pixels, data->bytes) ||
            (bpp == 4u && !prism_scene_expand_argb8888(s->pixels, data->bytes, bytes))) return false;
        if (!scene_use_2d && data->occluder &&
            !prism_scene_restore_background(s->pixels, bytes, scene_pixels, PRISM_SCENE_BG_BYTES, data))
            return false;
        if (data->lit && !prism_scene_tint_argb8888(s->pixels, bytes,
            scene.light_rgb[scene_period], scene.light_strength[scene_period])) return false;
    }
    if (scene_use_2d) return true;
    s->image = (lv_image_dsc_t){
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888,
                   .w = data->width, .h = data->height, .stride = data->width * 4u},
        .data_size = data->width * data->height * 4u, .data = first
    };
    s->frame = 0;
    s->opacity = 255;
    lv_obj_set_style_image_opa(s->obj, LV_OPA_COVER, 0);
    lv_image_set_src(s->obj, &s->image);
    return true;
}

static void scene_unload_one(unsigned i)
{
    scene_sprite_t *s = &scene_sprites[i];
    if (!s->pixels) return;
    if (s->obj) {
        scene_visible(s->obj, false);
        lv_image_cache_drop(&s->image);
        lv_image_set_src(s->obj, NULL);
    }
    aster_os_free_external(s->pixels);
    scene_allocated -= s->bytes;
    s->bytes = s->bpp = 0;
    s->pixels = NULL;
    memset(&s->image, 0, sizeof(s->image));
    s->frame = 0;
    memset(&s->cache, 0, sizeof(s->cache));
}

/* Native flush is synchronous. Release inactive variants BEFORE loading new
 * ones. The validated per-state expanded peak also bounds transitions.
 * Keep objects (painter order, no reparenting) and the single sky allocation. */
static bool scene_sync_layers(uint32_t mask)
{
    for (unsigned i = 0; i < scene.sprite_count; ++i)
        if (!(mask & (1u << i))) scene_unload_one(i);
    for (unsigned i = 0; i < scene.sprite_count; ++i)
        if ((mask & (1u << i)) && !scene_load_one(i)) return false;
    return true;
}

static bool scene_load_layers(void)
{
    if (!scene_use_2d) for (unsigned i = 0; i < scene.sprite_count; ++i) {
        const prism_scene_sprite_t *data = &scene.sprites[i];
        scene_sprite_t *s = &scene_sprites[i];
        s->obj = lv_image_create(root);
        if (!s->obj) return false;
        lv_obj_set_pos(s->obj, data->x, data->y);
        lv_obj_clear_flag(s->obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(s->obj, LV_OBJ_FLAG_HIDDEN);
    }
    for (unsigned i = 0; i < PRISM_SCENE_WEATHER_PARTICLES; ++i) {
        scene_particles[i] = scene_effect_box();
        if (!scene_particles[i]) return false;
    }
    return true;
}

static void scene_pause(void)
{
    scene_anim_paused = true;
    scene_anim_last = aster_os_uptime32();
}

/* Compose only changed footprints. This native experiment keeps a full
 * RGB565 canvas for LVGL to display, in addition to the immutable sky.
 * Hardware strip submission is a later adapter, not this path. */
static bool scene_draw_2d(void)
{
    prism_2d_layer_t layers[PRISM_SCENE_MAX_SPRITES] = {0};
    prism_2d_stamp_t stamps[PRISM_SCENE_MAX_SPRITES] = {0};
    for (unsigned i = 0; i < scene.sprite_count; ++i) {
        const prism_scene_sprite_t *data = &scene.sprites[i];
        const scene_sprite_t *s = &scene_sprites[i];
        if (!(scene_mask & (1u << i)) || !s->pixels) continue;
        prism_scene_pose_t pose;
        if (!prism_scene_layer_pose(data, scene_anim_elapsed, &pose)) return false;
        uint8_t actor_opa = data->slot ?
            prism_scene_actor_opacity(&scene_actors[data->slot-1u], scene_anim_elapsed) : 255u;
        uint8_t opa = (uint8_t)((pose.opacity * actor_opa + 127u) / 255u);
        int32_t off = (int32_t)((255u - actor_opa) * 24u / 255u);
        int32_t px = pose.x + (data->slot == 1u ? -off : off);
        if (!opa || px >= (int32_t)PRISM_SCENE_WIDTH || pose.y >= (int32_t)PRISM_SCENE_HEIGHT ||
            px + (int32_t)pose.width <= 0 || pose.y + (int32_t)pose.height <= 0) continue;
        unsigned frame = prism_scene_frame_at(data, scene_anim_elapsed);
        uint32_t stride = data->width * s->bpp, frame_bytes = stride * data->height;
        const uint8_t *pixels;
        if (!scene_select_frame(i, frame, &pixels)) return false;
        layers[i] = (prism_2d_layer_t){
            .bitmap = {pixels, frame_bytes, stride,
                       data->width, data->height, s->bpp == 3u ? PRISM_2D_RGB565A8 : PRISM_2D_BGRA8888},
            .x = px, .y = pose.y, .opacity = opa, .restore_background = data->occluder != 0,
            .width = pose.width, .height = pose.height
        };
        stamps[i] = (prism_2d_stamp_t){
            .rect = {px, pose.y, (int32_t)pose.width, (int32_t)pose.height},
            .asset = i + 1u,
            /* A lit sprite can change pixels while sky, pose and frame stay identical. */
            .revision = frame + (data->lit ? (uint32_t)scene_period * PRISM_SCENE_MAX_FRAMES : 0u),
            .opacity = opa
        };
    }
    prism_2d_damage_t damage;
    if (!prism_2d_damage_init(&damage, PRISM_SCENE_WIDTH, PRISM_SCENE_HEIGHT) ||
        !prism_2d_damage_diff(&damage, scene_2d_previous, scene.sprite_count,
                             stamps, scene.sprite_count, scene_2d_background_dirty)) return false;
    scene_2d_rects = (uint32_t)damage.count; scene_2d_pixels = 0;
    if (damage.count) {
        lv_image_cache_drop(&scene_image);
        prism_2d_scene_t view = {
            .background = {scene_pixels, PRISM_SCENE_BG_BYTES, PRISM_SCENE_WIDTH * 2u,
                           PRISM_SCENE_WIDTH, PRISM_SCENE_HEIGHT, PRISM_2D_RGB565},
            .layers = layers, .count = scene.sprite_count
        };
        lv_area_t coords;
        lv_obj_get_coords(scene_bg, &coords);
        for (size_t i = 0; i < damage.count; ++i) {
            prism_2d_rect_t r = damage.rects[i];
            size_t offset = ((size_t)r.y * PRISM_SCENE_WIDTH + (size_t)r.x) * 2u;
            prism_2d_target_t dst = {
                scene_composed + offset, PRISM_SCENE_BG_BYTES - offset, PRISM_SCENE_WIDTH * 2u,
                (uint32_t)r.w, (uint32_t)r.h
            };
            if (!prism_2d_compose(&view, r, &dst)) return false;
            lv_area_t area = {coords.x1 + r.x, coords.y1 + r.y,
                              coords.x1 + r.x + r.w - 1, coords.y1 + r.y + r.h - 1};
            lv_obj_invalidate_area(scene_bg, &area);
            scene_2d_pixels += (uint32_t)r.w * (uint32_t)r.h;
        }
        ++scene_2d_updates;
        if (scene_2d_pixels == PRISM_SCENE_WIDTH * PRISM_SCENE_HEIGHT) ++scene_2d_full;
    }
    memcpy(scene_2d_previous, stamps, sizeof(stamps));
    scene_2d_background_dirty = false;
    return true;
}

static bool scene_animate(bool force)
{
    uint32_t now = aster_os_uptime32();
    if (!scene_anim_paused && preview_motion) {
        uint32_t delta = now - scene_anim_last;
        /* A delayed UI tick never causes an unbounded catch-up burst. */
        scene_anim_elapsed += delta > 100u ? 100u : delta;
    }
    scene_anim_paused = false;
    scene_anim_last = now;
    if (!force && !scene_visual_dirty &&
        scene_anim_elapsed - scene_anim_rendered < 100u) return true;
    scene_visual_dirty = false;
    scene_anim_rendered = scene_anim_elapsed;

    if (scene_use_2d) {
        if (!scene_draw_2d()) return false;
    } else for (unsigned i = 0; i < scene.sprite_count; ++i) {
        scene_sprite_t *s = &scene_sprites[i];
        bool visible = (scene_mask & (1u << i)) != 0;
        if (visible && s->pixels) {
            uint32_t x, y;
            const prism_scene_sprite_t *data = &scene.sprites[i];
            uint8_t opacity = data->slot ?
                prism_scene_actor_opacity(&scene_actors[data->slot-1u], scene_anim_elapsed) : 255u;
            if (s->opacity != opacity) {
                lv_obj_set_style_image_opa(s->obj, opacity, 0);
                s->opacity = opacity;
            }
            if (prism_scene_layer_position(data, scene_anim_elapsed, &x, &y)) {
                int32_t offset = (int32_t)((255u - opacity) * 24u / 255u);
                int32_t px = (int32_t)x + (data->slot == 1u ? -offset : offset);
                if (lv_obj_get_x(s->obj) != px || lv_obj_get_y(s->obj) != (int32_t)y)
                    lv_obj_set_pos(s->obj, px, y);
            }
            unsigned frame = prism_scene_frame_at(&scene.sprites[i], scene_anim_elapsed);
            if (frame != s->frame) {
                const uint8_t *pixels;
                if (!scene_select_frame(i, frame, &pixels)) return false;
                lv_image_cache_drop(&s->image);
                s->image.data = pixels;
                s->frame = frame;
                lv_obj_invalidate(s->obj);
            }
        }
        scene_visible(s->obj, visible);
    }

    for (unsigned i = 0; i < PRISM_SCENE_WEATHER_PARTICLES; ++i) {
        prism_scene_particle_t p;
        lv_obj_t *obj = scene_particles[i];
        bool visible = prism_scene_particle(preview_weather, scene_anim_elapsed, i, &p);
        if (visible) {
            lv_obj_set_pos(obj, p.x, p.y);
            lv_obj_set_size(obj, p.width, p.height);
            lv_obj_set_style_bg_color(obj,
                lv_color_hex(preview_weather == PRISM_WEATHER_RAIN ? 0xa3dbf4 : 0xf6fbff), 0);
            lv_obj_set_style_bg_opa(obj, p.opacity, 0);
            lv_obj_set_style_radius(obj, p.width < p.height ? p.width / 2 : p.height / 2, 0);
        }
        scene_visible(obj, visible);
    }
    return true;
}

/* Only a single immutable sky allocation; the 2D renderer additionally owns
 * a measured display canvas. The preceding native pump has fully
 * copied pixels to its own framebuffer before this UI-owner call. */
static bool scene_update(bool force)
{
    uint32_t now = aster_os_uptime32();
    for (unsigned i = 0; i < PRISM_SCENE_ACTOR_SLOTS; ++i) {
        prism_scene_actor_t *a = &scene_actors[i];
        if (a->phase == PRISM_ACTOR_IDLE) continue;
        if (prism_scene_actor_tick(a, scene_anim_elapsed, preview_motion)) {
            scene_choices[i] = a->active;
            scene_state_dirty = true;
        }
        if (a->phase == PRISM_ACTOR_IDLE) scene_visual_dirty = true;
    }
    if (!force && !scene_state_dirty && now - clock_updated < 250u) return true;
    scene_state_dirty = false;
    clock_updated = now;
    aster_time_info_t t = {0};
    bool valid = !aster_ui_shell_wall_clock(&t) && t.hour < 24 && t.minute < 60;
    unsigned minute = preview_minute >= 0 ? (unsigned)preview_minute :
                      valid ? (unsigned)t.hour * 60 + t.minute : 480u;
    prism_scene_plan_t plan;
    if (!prism_scene_plan_selected(&scene, minute, preview_weather, preview_playing, scene_choices, &plan))
        return false;
    int period = (int)plan.period;
    bool changed_period = scene_period != period;
    const char *next_sky = prism_scene_background(&scene, plan.period, preview_weather);
    if (!next_sky) return false;
    bool changed_sky = !scene_bg_path || strcmp(scene_bg_path, next_sky);
    if (changed_period || changed_sky) {
        /* No second sky or actor cache; release period-dependent sprites
         * before reading the new sky and reconstructing active masks. */
        for (unsigned i = 0; i < scene.sprite_count; ++i)
            if (scene.sprites[i].lit || scene.sprites[i].occluder) scene_unload_one(i);
        /* Single buffer: defer until the current native frame is drained.
         * The native port's flush is synchronous; board builds never use it. */
        if (changed_sky) {
            lv_image_cache_drop(&scene_image);
            if (!scene_read(next_sky, scene_pixels, PRISM_SCENE_BG_BYTES))
                return false;
            scene_bg_path = next_sky;
            if (scene_use_2d) scene_2d_background_dirty = true;
            else lv_obj_invalidate(scene_bg);
        }
        scene_period = period;
        uint32_t color = (scene.night_mask & (1u << plan.period)) ? scene.night_text : scene.day_text;
        lv_obj_t *labels[] = {clock_label, scene_date, scene_brand, scene_status};
        for (unsigned i = 0; i < sizeof(labels)/sizeof(labels[0]); ++i)
            lv_obj_set_style_text_color(labels[i], lv_color_hex(color), 0);
        aster_service_logf(3, "storybook: period=%d cache=%u sky=%s", period,
                           (unsigned)PRISM_SCENE_BG_BYTES, next_sky);
    }
    if (changed_period || changed_sky || scene_mask != plan.sprite_mask) {
        if (!scene_sync_layers(plan.sprite_mask)) return false;
        scene_mask = plan.sprite_mask;
        scene_visual_dirty = true;
    }
    char value[48];
    if (valid || preview_minute >= 0)
        snprintf(value, sizeof(value), "%02u:%02u", minute / 60u, minute % 60u);
    else
        snprintf(value, sizeof(value), "--:--");
    if (strcmp(last_clock, value)) {
        snprintf(last_clock, sizeof(last_clock), "%s", value);
        lv_label_set_text(clock_label, value);
    }
    if (valid) {
        snprintf(value, sizeof(value), "%04d-%02u-%02u", (int)t.year,
                 (unsigned)t.month, (unsigned)t.day);
        if (strcmp(lv_label_get_text(scene_date), value))
            lv_label_set_text(scene_date, value);
    }
    aster_power_battery_t battery = {0};
    aster_wifi_status_t wifi = {0};
    const char *net = !aster_ui_shell_wifi_status(&wifi) && wifi.ip[0] ? "Wi-Fi" : "Offline";
    if (!aster_ui_shell_battery(&battery) && (battery.flags & ASTER_POWER_PERCENT_VALID))
        snprintf(value, sizeof(value), "%s  %u%%", net, (unsigned)battery.percent);
    else
        snprintf(value, sizeof(value), "%s  --%%", net);
    if (strcmp(lv_label_get_text(scene_status), value))
        lv_label_set_text(scene_status, value);
    return true;
}

static bool scene_content(void)
{
    scene_pixels = aster_os_alloc_external(PRISM_SCENE_BG_BYTES);
    if (!scene_pixels) return false;
    scene_allocated = scene_peak = PRISM_SCENE_BG_BYTES;
    if (scene_use_2d) {
        scene_composed = aster_os_alloc_external(PRISM_SCENE_BG_BYTES);
        if (!scene_composed) return false;
        scene_allocated += PRISM_SCENE_BG_BYTES;
        scene_peak = scene_allocated;
    }
    scene_image = (lv_image_dsc_t){
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                   .w = 460, .h = 460, .stride = 920},
        .data_size = PRISM_SCENE_BG_BYTES, .data = scene_use_2d ? scene_composed : scene_pixels
    };
    scene_bg = lv_image_create(root);
    if (!scene_bg) return false;
    /* Don't publish a descriptor containing uninitialized pixels. */
    lv_obj_set_pos(scene_bg, 0, 0);
    lv_obj_clear_flag(scene_bg, LV_OBJ_FLAG_CLICKABLE);
    if (!scene_load_layers()) return false;
    for (unsigned i = 0; i < PRISM_SCENE_ACTOR_SLOTS; ++i) {
        if (!scene.actor_count[i]) scene_choices[i] = 0;
        else if (!scene_choices[i] || scene_choices[i] > scene.actor_count[i]) scene_choices[i] = 1;
        scene_actors[i] = (prism_scene_actor_t){.active = scene_choices[i]};
    }
    scene_brand = scene_label("FakePod", 24, PRISM_UI_BRAND);
    clock_label = scene_label("--:--", 48, PRISM_UI_CLOCK);
    scene_date = scene_label("", 20, PRISM_UI_DATE);
    scene_status = scene_label("", 14, PRISM_UI_STATUS);
    if (!scene_brand || !clock_label || !scene_date || !scene_status ||
        !scene_update(true)) return false;
    if (!scene_animate(true)) return false;
    lv_image_set_src(scene_bg, &scene_image);
    aster_service_logf(3, "storybook: resident assets=%u bytes layers=%u",
                       (unsigned)scene_allocated, (unsigned)scene.sprite_count);
    /* Generic scene has no hard-coded character hitbox. The trusted
     * app catalog, settings and recovery remain UI-owner actions. */
    const prism_scene_rect_t *panel = &scene.ui[PRISM_UI_CATALOG];
    list_width = panel->width;
    list_height = panel->height;
    catalog = lv_obj_create(root);
    if (!catalog) return false;
    lv_obj_remove_style_all(catalog);
    lv_obj_clear_flag(catalog, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(catalog, panel->x, panel->y);
    lv_obj_set_size(catalog, list_width, list_height);
    lv_obj_set_style_bg_color(catalog, lv_color_hex(layout.bg), 0);
    lv_obj_set_style_bg_opa(catalog, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(catalog, 10, 0);
    if (!render_catalog()) return false;
    lv_obj_add_flag(catalog, LV_OBJ_FLAG_HIDDEN);
    const prism_scene_rect_t *apps = &scene.ui[PRISM_UI_APPS],
        *settings = &scene.ui[PRISM_UI_SETTINGS], *rescue = &scene.ui[PRISM_UI_RESCUE];
    return button(root, "APP", apps->x, apps->y, apps->width, apps->height, on_apps, NULL) &&
           button(root, "设置", settings->x, settings->y, settings->width, settings->height, on_settings, NULL) &&
           button(root, "FLUX", rescue->x, rescue->y, rescue->width, rescue->height, on_flux, NULL);
}
#endif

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
#ifdef CONFIG_PRISM_STORYBOOK_POC
    story = !strcmp(aster_ui_shell_theme_id(), SCENE_ENGINE_ID);
    bool loaded = story ? scene_manifest() : read_layout(&layout);
    if (story && loaded) {
        layout = (prism_layout_t){.bg = scene.panel_bg, .fg = scene.panel_fg,
                                  .surface = scene.panel_surface, .accent = scene.panel_accent};
    }
#else
    bool loaded = read_layout(&layout);
#endif
    if (aster_ui_lvgl_width() != 460 || aster_ui_lvgl_height() != 460 || !loaded) {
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
#ifdef CONFIG_PRISM_STORYBOOK_POC
    if (story) {
        if (!scene_content()) return false;
    } else
#endif
    {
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
    }
    ready = true;
    want_show = false;
    aster_ui_shell_settings_on_show();
    aster_ui_shell_volume_discard_pending();
    aster_service_logf(3, "external POC: mounted %s", aster_ui_shell_theme_id());
    return true;
}

static void poc_hide(aster_ui_hide_reason_t reason)
{
    (void)reason;
    if (root) {
        aster_ui_shell_input_prepare_hide();
        aster_ui_shell_clear_for_hide();
    }
#ifdef CONFIG_PRISM_STORYBOOK_POC
    if (scene_pixels) {
        lv_image_cache_drop(&scene_image);
        aster_os_free_external(scene_pixels);
    }
    scene_pixels = NULL;
    if (scene_composed) aster_os_free_external(scene_composed);
    scene_composed = NULL;
    memset(scene_2d_previous, 0, sizeof(scene_2d_previous));
    scene_2d_background_dirty = true;
    scene_2d_rects = scene_2d_pixels = scene_2d_full = scene_2d_updates = 0;
    for (unsigned i = 0; i < PRISM_SCENE_MAX_SPRITES; ++i) {
        if (scene_sprites[i].pixels) {
            lv_image_cache_drop(&scene_sprites[i].image);
            aster_os_free_external(scene_sprites[i].pixels);
        }
    }
    memset(scene_sprites, 0, sizeof(scene_sprites));
    memset(scene_particles, 0, sizeof(scene_particles));
    memset(scene_actors, 0, sizeof(scene_actors));
    scene_mask = scene_allocated = scene_peak = scene_anim_elapsed = scene_anim_last = scene_anim_rendered = 0;
    scene_state_dirty = scene_visual_dirty = scene_anim_paused = true;
    scene_bg = scene_date = scene_brand = scene_status = NULL;
    memset(&scene_image, 0, sizeof(scene_image));
    memset(&scene, 0, sizeof(scene));
    scene_period = -1;
    scene_bg_path = NULL;
    story = false;
#endif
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
static void show_page(int dir)
{
    (void)dir;
#ifdef CONFIG_PRISM_STORYBOOK_POC
    if (story && catalog) lv_obj_add_flag(catalog, LV_OBJ_FLAG_HIDDEN);
#endif
    page_delta = -MAX_ROWS * ASTER_SERVICE_MAX_APPS;
}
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
        if (aster_ui_shell_power_is_off()) {
#ifdef CONFIG_PRISM_STORYBOOK_POC
            if (story) scene_pause();
#endif
            return;
        }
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
#ifdef CONFIG_PRISM_STORYBOOK_POC
    if (story) {
        bool covered = launch_queued || aster_qpanel_is_open() ||
            aster_ui_shell_settings_pages_open() || aster_ui_shell_input_contacts_down() ||
            (catalog && !lv_obj_has_flag(catalog, LV_OBJ_FLAG_HIDDEN));
        if (covered) scene_pause();
        else {
            if (!scene_update(false)) {
                aster_ui_shell_theme_report_mount_failure();
                return;
            }
            if (!scene_animate(false)) {
                aster_ui_shell_theme_report_mount_failure();
                return;
            }
        }
    } else
#endif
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

#ifdef CONFIG_PRISM_STORYBOOK_POC
static void scene_art_stats(uint32_t *bakes, uint32_t *hits, uint32_t *cached_bytes)
{
    *bakes = *hits = 0;
    *cached_bytes = scene_allocated;
}

const aster_ui_theme_t prism_ui_theme_scene_engine = {
    .id = SCENE_ENGINE_ID, .name = "Scene Engine",
    .art_stats = scene_art_stats,
    .init = poc_init, .show = poc_show, .hide = poc_hide,
    .request_show = request_show, .show_page = show_page, .step_page = step_page,
    .tick = poc_tick, .idle_wait_ms = idle_wait, .is_visible = visible,
    .can_switch = can_switch, .palette = palette, .power_error = power_error,
};
#endif




