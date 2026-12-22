/* SPDX-License-Identifier: MIT */
#include "prism_theme_scene.h"
#include <string.h>

typedef struct {
    const unsigned char *p, *end;
} reader_t;

static void space(reader_t *r)
{
    while (r->p < r->end && (*r->p == ' ' || *r->p == '\t' ||
           *r->p == '\r' || *r->p == '\n')) ++r->p;
}

static bool take(reader_t *r, unsigned char c)
{
    space(r);
    if (r->p == r->end || *r->p != c) return false;
    ++r->p;
    return true;
}

/* All manifest tokens are bounded printable ASCII, with no escapes. */
static bool string(reader_t *r, char *out, size_t cap)
{
    if (!take(r, '"')) return false;
    size_t n = 0;
    while (r->p < r->end && *r->p != '"') {
        if (*r->p < 0x20 || *r->p >= 0x7f || *r->p == '\\' ||
            n >= cap - 1u) return false;
        out[n++] = (char)*r->p++;
    }
    if (!take(r, '"')) return false;
    out[n] = 0;
    return true;
}

static bool digit(unsigned char c) { return c >= '0' && c <= '9'; }
static bool lower(unsigned char c) { return c >= 'a' && c <= 'z'; }

static bool number(reader_t *r, uint32_t *out)
{
    space(r);
    if (r->p == r->end || !digit(*r->p)) return false;
    if (*r->p == '0' && r->end - r->p > 1 && digit(r->p[1])) return false;
    uint32_t n = 0;
    while (r->p < r->end && digit(*r->p)) {
        unsigned d = *r->p++ - '0';
        if (n > (UINT32_MAX - d) / 10u) return false;
        n = n * 10u + d;
    }
    *out = n;
    return true;
}

static bool mark(unsigned *seen, unsigned bit)
{
    if (*seen & bit) return false;
    *seen |= bit;
    return true;
}

static bool named(reader_t *r, const char *expected)
{
    char s[32];
    return string(r, s, sizeof(s)) && !strcmp(s, expected);
}

static bool valid_id(const char *s)
{
    /* PoC namespace only; the leading component also prevents Windows
     * device-name aliases. Each component starts with a letter. */
    if (strncmp(s, "prism.", 6) || !strcmp(s, "prism.preview") ||
        !strcmp(s, "prism.flux")) return false;
    bool dot = false;
    for (size_t i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == '.') {
            if (!lower((unsigned char)s[i + 1])) return false;
            dot = true;
        } else if (!lower(c) && !digit(c) && c != '-') return false;
    }
    return dot;
}

static bool valid_path(const char *s, bool sprite)
{
    /* Prefixes force a non-device basename even on FAT/Windows; exactly one
     * subdirectory. No case aliases, dot segments, drive or URI syntax. */
    const char *prefix = sprite ? "sprites/sp-" : "backgrounds/bg-";
    const char *suffix = sprite ? ".rgb565a8" : ".rgb565";
    size_t a = strlen(prefix), b = strlen(suffix), n = strlen(s);
    if (n <= a + b || strncmp(s, prefix, a) ||
        strcmp(s + n - b, suffix)) return false;
    for (size_t i = a; i < n - b; ++i)
        if (!lower((unsigned char)s[i]) && !digit((unsigned char)s[i]) &&
            s[i] != '-' && s[i] != '_') return false;
    return true;
}

static const char *const period_names[] = {"dawn", "morning", "afternoon", "dusk", "night"};
static const char *const trigger_names[] = {
    "always", "playing", "cloudy", "overcast", "rain", "snow", "fog", "night"
};

static bool backgrounds(reader_t *r, prism_scene_manifest_t *m)
{
    unsigned seen = 0;
    if (!take(r, '{')) return false;
    do {
        char key[16];
        if (!string(r, key, sizeof(key)) || !take(r, ':')) return false;
        unsigned i = 0;
        while (i < PRISM_SCENE_BACKGROUNDS && strcmp(key, period_names[i])) ++i;
        if (i == PRISM_SCENE_BACKGROUNDS || !mark(&seen, 1u << i) ||
            !string(r, m->backgrounds[i], PRISM_SCENE_PATH_BYTES) ||
            !valid_path(m->backgrounds[i], false)) return false;
        if (take(r, '}')) return seen == 31u;
    } while (take(r, ','));
    return false;
}

static bool sprite(reader_t *r, prism_scene_sprite_t *s)
{
    enum { PATH=1, X=2, Y=4, W=8, H=16, FRAMES=32, FPS=64, WHEN=128 };
    unsigned seen = 0;
    if (!take(r, '{')) return false;
    do {
        char key[16];
        if (!string(r, key, sizeof(key)) || !take(r, ':')) return false;
        if (!strcmp(key, "path")) {
            if (!mark(&seen, PATH) || !string(r, s->path, sizeof(s->path)) ||
                !valid_path(s->path, true)) return false;
        } else if (!strcmp(key, "when")) {
            char name[16];
            if (!mark(&seen, WHEN) || !string(r, name, sizeof(name))) return false;
            unsigned i = 0;
            while (i < sizeof(trigger_names)/sizeof(trigger_names[0]) &&
                   strcmp(name, trigger_names[i])) ++i;
            if (i == sizeof(trigger_names)/sizeof(trigger_names[0])) return false;
            s->when = (prism_scene_trigger_t)i;
        } else {
            uint32_t *dest = NULL;
            unsigned bit = 0;
            if (!strcmp(key, "x")) { dest = &s->x; bit = X; }
            else if (!strcmp(key, "y")) { dest = &s->y; bit = Y; }
            else if (!strcmp(key, "width")) { dest = &s->width; bit = W; }
            else if (!strcmp(key, "height")) { dest = &s->height; bit = H; }
            else if (!strcmp(key, "frames")) { dest = &s->frames; bit = FRAMES; }
            else if (!strcmp(key, "fps")) { dest = &s->fps; bit = FPS; }
            if (!dest || !mark(&seen, bit) || !number(r, dest)) return false;
        }
        if (take(r, '}')) {
            if (seen != 255 || !s->width || s->width > PRISM_SCENE_WIDTH ||
                !s->height || s->height > PRISM_SCENE_HEIGHT ||
                s->x > PRISM_SCENE_WIDTH - s->width ||
                s->y > PRISM_SCENE_HEIGHT - s->height ||
                !s->frames || s->frames > PRISM_SCENE_MAX_FRAMES ||
                (s->frames == 1 ? s->fps != 0 : !s->fps || s->fps > PRISM_SCENE_MAX_FPS))
                return false;
            /* Bounds above ensure multiplication fits uint32_t. */
            s->bytes = s->width * s->height * 3u * s->frames;
            return true;
        }
    } while (take(r, ','));
    return false;
}

static bool sprites(reader_t *r, prism_scene_manifest_t *m)
{
    if (!take(r, '[')) return false;
    if (take(r, ']')) return true;
    do {
        if (m->sprite_count == PRISM_SCENE_MAX_SPRITES ||
            !sprite(r, &m->sprites[m->sprite_count])) return false;
        ++m->sprite_count;
        if (take(r, ']')) return true;
    } while (take(r, ','));
    return false;
}

static bool budget(prism_scene_manifest_t *m)
{
    uint32_t total = PRISM_SCENE_BG_BYTES + PRISM_SCENE_SCRATCH_RESERVE;
    for (unsigned i = 0; i < PRISM_SCENE_BACKGROUNDS; ++i)
        for (unsigned j = 0; j < i; ++j)
            if (!strcmp(m->backgrounds[i], m->backgrounds[j])) return false;
    for (unsigned i = 0; i < m->sprite_count; ++i) {
        const prism_scene_sprite_t *s = &m->sprites[i];
        for (unsigned j = 0; j < i; ++j)
            if (!strcmp(s->path, m->sprites[j].path)) return false;
        if (s->bytes > PRISM_SCENE_CACHE_LIMIT - total) return false;
        total += s->bytes;
    }
    m->cache_bytes = total;
    return true;
}

bool prism_scene_parse(const void *bytes, size_t len, prism_scene_manifest_t *out)
{
    if (!bytes || !out || !len || len > PRISM_SCENE_MAX_BYTES) return false;
    reader_t r = {.p = bytes, .end = (const unsigned char *)bytes + len};
    prism_scene_manifest_t m = {0};
    unsigned seen = 0;
    uint32_t value;
    if (!take(&r, '{')) return false;
    do {
        char key[16];
        if (!string(&r, key, sizeof(key)) || !take(&r, ':')) return false;
        if (!strcmp(key, "schema")) {
            if (!mark(&seen, 1u) || !number(&r, &value) || value != 1u) return false;
        } else if (!strcmp(key, "kind")) {
            if (!mark(&seen, 2u) || !named(&r, "desktop-scene")) return false;
        } else if (!strcmp(key, "id")) {
            if (!mark(&seen, 4u) || !string(&r, m.id, sizeof(m.id)) || !valid_id(m.id)) return false;
        } else if (!strcmp(key, "version")) {
            if (!mark(&seen, 8u) || !number(&r, &m.version) || !m.version ||
                m.version > INT32_MAX) return false;
        } else if (!strcmp(key, "board")) {
            if (!mark(&seen, 16u) || !named(&r, "fakepod-s31")) return false;
        } else if (!strcmp(key, "width")) {
            if (!mark(&seen, 32u) || !number(&r, &value) || value != PRISM_SCENE_WIDTH) return false;
        } else if (!strcmp(key, "height")) {
            if (!mark(&seen, 64u) || !number(&r, &value) || value != PRISM_SCENE_HEIGHT) return false;
        } else if (!strcmp(key, "backgrounds")) {
            if (!mark(&seen, 128u) || !backgrounds(&r, &m)) return false;
        } else if (!strcmp(key, "sprites")) {
            if (!mark(&seen, 256u) || !sprites(&r, &m)) return false;
        } else return false;
        if (take(&r, '}')) {
            space(&r);
            if (seen != 511u || r.p != r.end || !budget(&m)) return false;
            *out = m;
            return true;
        }
    } while (take(&r, ','));
    return false;
}

bool prism_scene_plan(const prism_scene_manifest_t *m, unsigned minute,
                      prism_scene_weather_t weather, bool playing,
                      prism_scene_plan_t *out)
{
    if (!m || !out || minute >= 1440u || m->sprite_count > PRISM_SCENE_MAX_SPRITES ||
        weather < PRISM_WEATHER_UNKNOWN || weather > PRISM_WEATHER_FOG) return false;
    prism_scene_plan_t p = {0};
    if (minute < 300u || minute >= 1200u) p.period = PRISM_SCENE_NIGHT;
    else if (minute < 480u) p.period = PRISM_SCENE_DAWN;
    else if (minute < 720u) p.period = PRISM_SCENE_MORNING;
    else if (minute < 1020u) p.period = PRISM_SCENE_AFTERNOON;
    else p.period = PRISM_SCENE_DUSK;
    p.visible_bytes = PRISM_SCENE_BG_BYTES;
    for (unsigned i = 0; i < m->sprite_count; ++i) {
        const prism_scene_sprite_t *s = &m->sprites[i];
        bool visible =
            s->when == PRISM_SCENE_ALWAYS ||
            (s->when == PRISM_SCENE_PLAYING && playing) ||
            (s->when == PRISM_SCENE_WHEN_CLOUDY && weather == PRISM_WEATHER_CLOUDY) ||
            (s->when == PRISM_SCENE_WHEN_OVERCAST && weather == PRISM_WEATHER_OVERCAST) ||
            (s->when == PRISM_SCENE_WHEN_RAIN && weather == PRISM_WEATHER_RAIN) ||
            (s->when == PRISM_SCENE_WHEN_SNOW && weather == PRISM_WEATHER_SNOW) ||
            (s->when == PRISM_SCENE_WHEN_FOG && weather == PRISM_WEATHER_FOG) ||
            (s->when == PRISM_SCENE_WHEN_NIGHT && p.period == PRISM_SCENE_NIGHT);
        if (visible) {
            p.sprite_mask |= 1u << i;
            if (s->bytes > PRISM_SCENE_CACHE_LIMIT - p.visible_bytes) return false;
            p.visible_bytes += s->bytes;
        }
    }
    *out = p;
    return true;
}

bool prism_scene_check_assets(const prism_scene_manifest_t *m,
                              prism_scene_asset_check_t check, void *context)
{
    if (!m || !check || m->sprite_count > PRISM_SCENE_MAX_SPRITES) return false;
    for (unsigned i = 0; i < PRISM_SCENE_BACKGROUNDS; ++i)
        if (!check(context, m->backgrounds[i], PRISM_SCENE_BG_BYTES)) return false;
    for (unsigned i = 0; i < m->sprite_count; ++i)
        if (!check(context, m->sprites[i].path, m->sprites[i].bytes)) return false;
    return true;
}

bool prism_scene_register(prism_scene_registry_t *r, const prism_scene_manifest_t *m)
{
    if (!r || !m || r->count >= PRISM_SCENE_REGISTRY_MAX) return false;
    for (unsigned i = 0; i < r->count; ++i)
        if (!strcmp(r->entries[i].id, m->id)) return false;
    prism_scene_entry_t *e = &r->entries[r->count++];
    memcpy(e->id, m->id, sizeof(e->id));
    e->version = m->version;
    return true;
}


bool prism_scene_desktop_cache(const prism_scene_manifest_t *m, uint32_t *out)
{
    if (!m || !out || m->sprite_count > PRISM_SCENE_MAX_SPRITES) return false;
    uint32_t sum = PRISM_SCENE_BG_BYTES + PRISM_SCENE_SCRATCH_RESERVE;
    for (unsigned i = 0; i < m->sprite_count; ++i) {
        uint32_t raw = m->sprites[i].bytes;
        if (!raw || raw % 3u || raw / 3u > (PRISM_SCENE_CACHE_LIMIT - sum) / 4u)
            return false;
        sum += (raw / 3u) * 4u;
    }
    *out = sum;
    return true;
}

bool prism_scene_expand_argb8888(uint8_t *buffer, size_t packed, size_t capacity)
{
    /* Walk backwards so source and destination overlap safely. The native
     * desktop LVGL format is straight alpha 0xAARRGGBB, little endian. */
    if (!buffer || !packed || packed % 3u || packed / 3u > capacity / 4u)
        return false;
    for (size_t n = packed / 3u; n > 0; --n) {
        size_t i = n - 1u;
        uint16_t rgb = (uint16_t)buffer[3u*i] | (uint16_t)(buffer[3u*i+1u] << 8);
        uint8_t alpha = buffer[3u*i+2u];
        unsigned r = (rgb >> 11) & 31u, g = (rgb >> 5) & 63u, b = rgb & 31u;
        buffer[4u*i] = (uint8_t)((b << 3) | (b >> 2));
        buffer[4u*i+1u] = (uint8_t)((g << 2) | (g >> 4));
        buffer[4u*i+2u] = (uint8_t)((r << 3) | (r >> 2));
        buffer[4u*i+3u] = alpha;
    }
    return true;
}

unsigned prism_scene_frame_at(const prism_scene_sprite_t *s, uint32_t elapsed_ms)
{
    if (!s || s->frames <= 1u || s->frames > PRISM_SCENE_MAX_FRAMES ||
        !s->fps || s->fps > PRISM_SCENE_MAX_FPS)
        return 0;
    return (unsigned)(((uint64_t)elapsed_ms * s->fps / 1000u) % s->frames);
}

bool prism_scene_particle(prism_scene_weather_t weather, uint32_t elapsed_ms,
                           unsigned index, prism_scene_particle_t *out)
{
    if (!out || index >= PRISM_SCENE_WEATHER_PARTICLES) return false;
    unsigned step = elapsed_ms / 100u;
    prism_scene_particle_t p;
    if (weather == PRISM_WEATHER_RAIN) {
        p.width = 2; p.height = (uint16_t)(9u + index % 6u);
        p.x = (uint16_t)((index * 97u + step * 3u) % (460u - p.width));
        p.y = (uint16_t)(145u + (index * 43u + step * 13u) % (260u - p.height));
        p.opacity = (uint8_t)(100u + index % 5u * 12u);
    } else if (weather == PRISM_WEATHER_SNOW) {
        p.width = p.height = (uint16_t)(3u + index % 4u);
        unsigned sway = (step + index * 7u) % 20u;
        if (sway > 10u) sway = 20u - sway;
        p.x = (uint16_t)((index * 97u + sway * 2u) % (460u - p.width));
        p.y = (uint16_t)(145u + (index * 43u + step * 3u) % (260u - p.height));
        p.opacity = (uint8_t)(155u + index % 5u * 15u);
    } else if (weather == PRISM_WEATHER_FOG && index < 6u) {
        p.width = (uint16_t)(45u + index * 7u); p.height = 5;
        p.x = (uint16_t)((index * 83u + step) % (460u - p.width));
        p.y = (uint16_t)(208u + index * 26u);
        p.opacity = (uint8_t)(24u + index * 4u);
    } else return false;
    *out = p;
    return true;
}
