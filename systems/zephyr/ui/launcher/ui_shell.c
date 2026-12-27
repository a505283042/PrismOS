/* SPDX-License-Identifier: MIT */
#include "ui_shell.h"
#include "ui_theme.h"
#include "ui_shell_input.h"
#include "ui_shell_lifecycle.h"
#include "ui_shell_settings.h"
#include "ui_shell_state.h"
#include "ui_lvgl.h"
#include "aster_device.h"
#include "aster_power.h"
#include "aster_services.h"
#include "aster_port_util.h"
#include <stdatomic.h>
#include <string.h>

#define THEME_KV "prism.ui"
#define THEME_KEY "theme"
#ifdef CONFIG_PRISM_EXTERNAL_THEME_POC
extern const aster_ui_theme_t prism_ui_theme_external_poc;
#ifdef CONFIG_PRISM_STORYBOOK_POC
extern const aster_ui_theme_t prism_ui_theme_scene_engine;
#endif
#endif
#ifdef CONFIG_PRISM_S31_SCENE_BACKEND
extern const aster_ui_theme_t prism_ui_theme_scene_s31;
#endif
/* FLUX is permanent rescue. Fairy is last so unavailable assets never
 * shift the indices of other registered routes. Probe stays retired. */
static const aster_ui_theme_t *const themes[] = {
    &aster_ui_theme_flux,
#ifdef CONFIG_PRISM_EXTERNAL_THEME_POC
#ifdef CONFIG_PRISM_STORYBOOK_POC
    &prism_ui_theme_scene_engine,
#else
    &prism_ui_theme_external_poc,
#endif
#endif
#ifdef CONFIG_PRISM_S31_SCENE_BACKEND
    &prism_ui_theme_scene_s31,
#endif
#ifdef PRISM_FAIRY_EXPERIMENT
    &aster_ui_theme_fairy,
#endif
};
static atomic_int active_index;
static atomic_int pending_index = -1;
static atomic_bool show_requested;
static atomic_int page_requested = -1;
static bool preference_loaded, switch_blocked, switch_fault, mount_failed;
static aster_ui_theme_stats_t stats;
static void (*phase_observer)(const char *phase);
void aster_ui_shell_theme_observe(void (*observer)(const char *)) { phase_observer = observer; }
static void observe(const char *phase) { if (phase_observer) phase_observer(phase); }

static const aster_ui_theme_t *active(void) { return themes[atomic_load(&active_index)]; }

/* UI owner only: keep the existing two-theme cycle for absent local assets. */
static unsigned selectable_count(void)
{
#if defined(PRISM_FAIRY_EXPERIMENT)
    if (active() == &aster_ui_theme_fairy || aster_ui_theme_fairy_available())
        return ARRAY_SIZE(themes);
    return ARRAY_SIZE(themes) - 1;
#else
    return ARRAY_SIZE(themes);
#endif
}

static int find_theme(const char *id)
{
    if (id)
        for (unsigned i = 0; i < ARRAY_SIZE(themes); i++)
            if (!strcmp(id, themes[i]->id))
                return (int)i;
    return -1;
}

const char *aster_ui_shell_theme_id(void) { return active()->id; }

bool aster_ui_shell_theme_request_id(const char *id)
{
    int index = find_theme(id);
    if (index < 0)
        return false;
    atomic_store(&pending_index, index);
    return true;
}

void aster_ui_shell_theme_cancel_pending(void) { atomic_store(&pending_index, -1); }

void aster_ui_shell_theme_request_next(void)
{
    atomic_store(&pending_index, (atomic_load(&active_index) + 1) % selectable_count());
}

void aster_ui_shell_theme_set_blocked(bool blocked) { switch_blocked = blocked; }
void aster_ui_shell_theme_report_mount_failure(void) { mount_failed = true; }
void aster_ui_shell_theme_report_display_error(void) { switch_fault = true; }

static int panel_count(void)
{
    /* 前台 APP 不展示主题切换行；仍使用当前主题配色。 */
    return active()->is_visible() && !switch_blocked && !switch_fault ? (int)selectable_count() : 1;
}

static int panel_index(void) { return atomic_load(&active_index); }
static const char *panel_name(int index)
{
    return index >= 0 && index < (int)ARRAY_SIZE(themes) ? themes[index]->name : themes[0]->name;
}
static void panel_apply(int index)
{
    if (index >= 0 && index < (int)selectable_count() && active()->is_visible())
        atomic_store(&pending_index, index);
}
static void panel_palette(aster_qpanel_palette_t *out) { active()->palette(out); }

void aster_ui_shell_bind_panel(void)
{
    static const aster_qpanel_theme_ops_t ops = {
        .count = panel_count, .index = panel_index, .name = panel_name,
        .apply = panel_apply, .palette = panel_palette,
    };
    aster_ui_shell_settings_bind_panel(&ops);
}

void aster_ui_shell_power_home(void)
{
    if (active()->is_visible())
        active()->show_page(0);
    else
        aster_ui_shell_settings_request_exit();
}

void aster_ui_shell_power_error(void)
{
    if (active()->is_visible() && active()->power_error)
        active()->power_error();
}

static bool drain_display(void)
{
    if (aster_device_has(ASTER_DEVICE_METHOD_display_flush_drain_checked))
        return aster_device_display_flush_drain_checked() == 0;
    aster_device_display_flush_drain();
    return true;
}

static bool present_theme(void)
{
    aster_ui_lvgl_request_frame();
    aster_ui_lvgl_pump();
    return drain_display() && !switch_fault;
}

static void persist_theme(void)
{
    const char *id = active()->id;
#ifdef CONFIG_PRISM_S31_SCENE_BACKEND
    if (active() == &prism_ui_theme_scene_s31) id = themes[0]->id;
#endif
#if defined(PRISM_FAIRY_EXPERIMENT)
    /* Experimental themes never become a persisted boot preference. */
    if (active() == &aster_ui_theme_fairy)
        id = themes[0]->id;
#endif
    if (aster_service_kv_set(THEME_KV, THEME_KEY, id, strlen(id) + 1)) {
        stats.kv_failures++;
        aster_service_logf(2, "theme: %s active for this boot; KV save failed", id);
    }
}

static void restore_preference(void)
{
    if (preference_loaded || aster_ui_shell_boot_busy() || !active()->is_visible() ||
        !aster_ui_shell_storage_mounted())
        return;
    preference_loaded = true;
    char id[32] = {0};
    size_t bytes = 0;
    if (!aster_service_kv_get(THEME_KV, THEME_KEY, id, sizeof(id), &bytes) &&
        bytes > 0 && bytes <= sizeof(id) && id[bytes - 1] == '\0' && strlen(id) + 1 == bytes) {
        if (!strcmp(id, "probe")) {
            /* Retire the old test preference; FLUX is already visible. */
            if (present_theme()) persist_theme();
            return;
        }
        int index = find_theme(id);
#ifdef CONFIG_PRISM_S31_SCENE_BACKEND
        if (index >= 0 && themes[index] == &prism_ui_theme_scene_s31) index = 0;
#endif
#if defined(PRISM_FAIRY_EXPERIMENT)
        if (index >= 0 && themes[index] == &aster_ui_theme_fairy)
            index = 0;
#endif
        if (index >= 0) {
            int empty = -1;
            (void)atomic_compare_exchange_strong(&pending_index, &empty, index);
        } else
            aster_service_logf(2, "theme: unknown saved ID; using FLUX");
    }
}

static void cancel_other_preparations(int keep)
{
    for (unsigned i = 0; i < ARRAY_SIZE(themes); ++i)
        if ((int)i != keep && themes[i]->cancel_prepare)
            themes[i]->cancel_prepare();
}

void aster_ui_shell_reap_preparations(void) { cancel_other_preparations(-1); }

static void switch_at_safe_point(void)
{
    int requested = atomic_load(&pending_index);
    cancel_other_preparations((switch_blocked || switch_fault || aster_ui_shell_power_is_off()) ? -1 : requested);
    if (requested < 0 || switch_blocked || switch_fault || !active()->can_switch() ||
        aster_ui_shell_boot_busy() || aster_ui_shell_input_contacts_down() ||
        aster_ui_shell_power_is_off() ||
        aster_ui_shell_settings_pages_open() || aster_qpanel_exit_is_open() ||
        aster_power_pending() || aster_power_activity_closing())
        return;
    int next = requested;
    int previous = atomic_load(&active_index);
    if (next < 0 || next >= (int)ARRAY_SIZE(themes) || next == previous) {
        (void)atomic_compare_exchange_strong(&pending_index, &requested, -1);
        cancel_other_preparations(-1);
        return;
    }
    int preparation = themes[next]->prepare ? themes[next]->prepare() : 1;
    if (!preparation) return; /* old theme remains visible and responsive */
    if (!atomic_compare_exchange_strong(&pending_index, &requested, -1)) {
        if (themes[next]->cancel_prepare) themes[next]->cancel_prepare();
        return;
    }
    stats.attempts++;
    if (preparation < 0) {
        stats.failures++;
        if (themes[next]->cancel_prepare) themes[next]->cancel_prepare();
        aster_service_logf(2, "theme: resource preparation failed; keeping %s", active()->id);
        return;
    }
    /* 先确认旧显示提交完成；不得在 DMA 仍持有资源时清屏。 */
    if (!drain_display()) {
        stats.failures++;
        if (themes[next]->cancel_prepare) themes[next]->cancel_prepare();
        switch_fault = true;
        aster_service_logf(2, "theme: display drain failed; switching disabled until reboot");
        return;
    }
    observe("before_hide");
    active()->hide(ASTER_UI_HIDE_SWITCH);
    observe("after_hide");
    atomic_store(&active_index, next);
    int init_error = active()->init();
    observe("after_init");
    if (init_error || !active()->show()) {
        stats.failures++;
        active()->hide(ASTER_UI_HIDE_SWITCH); /* 包含部分构建失败的清理 */
        atomic_store(&active_index, previous);
        if (active()->init() || !active()->show()) {
            active()->hide(ASTER_UI_HIDE_SWITCH);
            atomic_store(&active_index, 0);
            active()->request_show();
            aster_service_logf(2, "theme: previous layout failed; retry FLUX on idle");
            return;
        }
        if (!present_theme()) {
            switch_fault = true;
            aster_service_logf(2, "theme: rollback frame drain failed; reboot required");
            return;
        }
        preference_loaded = true;
        persist_theme();
        stats.rollbacks++;
        aster_service_logf(2, "theme: mount failed; restored %s", active()->id);
        return;
    }
    observe("after_show");
    /* 提交首帧后才保存；若显示后端报错，不再清理可能仍被引用的资源。 */
    if (!present_theme()) {
        stats.failures++;
        switch_fault = true;
        aster_service_logf(2, "theme: first frame drain failed; not saved; reboot required");
        return;
    }
    observe("after_frame");
    preference_loaded = true;
    persist_theme();
    observe("after_kv");
    stats.switches++;
    aster_service_logf(3, "theme: active=%s", active()->id);
}

/* 启动仍先使用 FLUX，保留首次资源准备及字体预热流程。 */
int aster_ui_shell_init(void) { return themes[0]->init(); }
void aster_ui_shell_show(void)
{
    bool ok = active()->show();
    /* Every non-rescue adapter must report direct remount failure. */
    if (!ok && active() != themes[0])
        aster_ui_shell_theme_report_mount_failure();
}
void aster_ui_shell_request_show(void) { atomic_store(&show_requested, true); }
void aster_ui_shell_show_page(int page) { atomic_store(&page_requested, page ? 1 : 0); }
void aster_ui_shell_step_page(int dir) { active()->step_page(dir); }
void aster_ui_shell_hide(void)
{
    atomic_store(&pending_index, -1);
    cancel_other_preparations(-1);
    active()->hide(ASTER_UI_HIDE_APP);
}

void aster_ui_shell_pump_idle(void)
{
    if (atomic_exchange(&show_requested, false))
        active()->request_show();
    int page = atomic_exchange(&page_requested, -1);
    if (page >= 0)
        active()->show_page(page);
    active()->tick();
    if (mount_failed) {
        stats.remount_failures++;
        mount_failed = false;
        atomic_store(&pending_index, -1);
        if (!switch_fault && drain_display()) {
            active()->hide(ASTER_UI_HIDE_SWITCH);
            atomic_store(&active_index, 0);
            preference_loaded = true;
            if (active()->show() && present_theme()) {
                persist_theme();
                stats.rollbacks++;
                aster_service_logf(2, "theme: remount failed; restored FLUX");
            } else
                active()->request_show();
        } else {
            switch_fault = true;
            aster_service_logf(2, "theme: remount recovery blocked by display fault");
        }
        return;
    }
    restore_preference();
    switch_at_safe_point();
}
uint32_t aster_ui_shell_idle_wait_ms(void) { return active()->idle_wait_ms(); }

void aster_ui_shell_theme_stats(aster_ui_theme_stats_t *out)
{
    if (!out)
        return;
    *out = stats;
    out->active_id = active()->id;
    int pending = atomic_load(&pending_index);
    out->pending_id = pending >= 0 && pending < (int)ARRAY_SIZE(themes) ? themes[pending]->id : NULL;
    out->visible = active()->is_visible();
    out->blocked = switch_blocked;
    out->fault = switch_fault;
}
void aster_ui_shell_art_stats(uint32_t *bakes, uint32_t *hits, uint32_t *cached_bytes)
{
    *bakes = *hits = *cached_bytes = 0;
    if (active()->art_stats)
        active()->art_stats(bakes, hits, cached_bytes);
}
void aster_ui_shell_slider_stats(aster_launcher_slider_stats_t *out)
{
    aster_launcher_slider_stats(out);
}

/* 原 launcher 符号作为兼容入口，不再固定指向 FLUX。 */
int aster_launcher_init(void) { return aster_ui_shell_init(); }
void aster_launcher_show(void) { aster_ui_shell_show(); }
void aster_launcher_hide(void) { aster_ui_shell_hide(); }
void aster_launcher_request_show(void) { aster_ui_shell_request_show(); }
void aster_launcher_show_page(int page) { aster_ui_shell_show_page(page); }
void aster_launcher_step_page(int dir) { aster_ui_shell_step_page(dir); }
void aster_launcher_pump_idle(void) { aster_ui_shell_pump_idle(); }
uint32_t aster_launcher_idle_wait_ms(void) { return aster_ui_shell_idle_wait_ms(); }
void aster_launcher_art_stats(uint32_t *bakes, uint32_t *hits, uint32_t *cached_bytes)
{
    aster_ui_shell_art_stats(bakes, hits, cached_bytes);
}

