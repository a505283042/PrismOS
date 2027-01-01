/* SPDX-License-Identifier: MIT */
#include "prism_theme_scene.h"
#include "prism_env_art.h"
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

static bool signed_coord(reader_t *r, int16_t *out)
{
    bool neg = take(r, '-');
    uint32_t n;
    /* Do not accept whitespace between the sign and number. */
    if (neg && (r->p == r->end || !digit(*r->p))) return false;
    if (!number(r, &n) || n > (neg ? 460u : 920u)) return false;
    *out = neg ? -(int16_t)n : (int16_t)n;
    return true;
}

static bool track(reader_t *r, prism_scene_sprite_t *s)
{
    if (!take(r, '[')) return false;
    do {
        if (s->key_count >= PRISM_SCENE_MAX_KEYS) return false;
        prism_scene_key_t *k = &s->keys[s->key_count];
        uint32_t scale, opacity;
        if (!take(r, '[') || !number(r, &k->ms) || !take(r, ',') ||
            !signed_coord(r, &k->x) || !take(r, ',') ||
            !signed_coord(r, &k->y) || !take(r, ',') ||
            !number(r, &scale) || !take(r, ',') || !number(r, &opacity) ||
            scale < 100u || scale > 2000u || opacity > 255u ||
            k->ms > 600000u || (s->key_count ?
                k->ms <= s->keys[s->key_count-1u].ms : k->ms != 0u))
            return false;
        k->scale = (uint16_t)scale;
        k->opacity = (uint8_t)opacity;
        uint32_t easing = PRISM_EASE_LINEAR;
        if (take(r, ',') && (!number(r, &easing) || easing > PRISM_EASE_STEP)) return false;
        if (!take(r, ']')) return false;
        k->easing = (uint8_t)easing;
        ++s->key_count;
        if (take(r, ']')) return s->key_count >= 2u && k->ms >= 200u &&
                                  k->easing == PRISM_EASE_LINEAR;
    } while (take(r, ','));
    return false;
}

static bool anchor(reader_t *r, prism_scene_sprite_t *s)
{
    uint32_t x, y;
    if (!take(r, '[') || !number(r, &x) || !take(r, ',') ||
        !number(r, &y) || !take(r, ']') || x > 1000u || y > 1000u) return false;
    s->anchor_x = (uint16_t)x; s->anchor_y = (uint16_t)y;
    return true;
}

static uint32_t scaled_extent(uint32_t size, uint32_t scale)
{
    uint32_t n = (size * scale + 500u) / 1000u;
    return n ? n : 1u;
}

/* Use the same fixed-width type for local and manifest field masks. */
static bool mark(uint32_t *seen, uint32_t bit)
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

bool prism_scene_valid_id(const char *s)
{
    /* PoC namespace only; the leading component also prevents Windows
     * device-name aliases. Each component starts with a letter. */
    if (!s || strlen(s) >= PRISM_SCENE_ID_BYTES || strncmp(s, "prism.", 6) ||
        !strcmp(s, "prism.scene")) return false;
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
    const char *prefix = sprite ? "layers/ly-" : "backgrounds/bg-";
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
    "always", "playing", "idle"
};

static bool backgrounds(reader_t *r, prism_scene_manifest_t *m)
{
    uint32_t seen = 0;
    if (!take(r, '{')) return false;
    do {
        char key[16];
        if (!string(r, key, sizeof(key)) || !take(r, ':')) return false;
        unsigned i = 0;
        while (i < PRISM_SCENE_LEGACY_PERIODS && strcmp(key, period_names[i])) ++i;
        if (i == PRISM_SCENE_LEGACY_PERIODS || !mark(&seen, 1u << i) ||
            !string(r, m->backgrounds[i], PRISM_SCENE_PATH_BYTES) ||
            !valid_path(m->backgrounds[i], false)) return false;
        if (take(r, '}')) return seen == 31u;
    } while (take(r, ','));
    return false;
}

static bool weather_backgrounds(reader_t *r, prism_scene_manifest_t *m)
{
    uint32_t seen = 0;
    if (!take(r, '{')) return false;
    do {
        char key[16];
        if (!string(r, key, sizeof(key)) || !take(r, ':')) return false;
        unsigned i;
        if (!strcmp(key, "rain")) i = 0;
        else if (!strcmp(key, "snow")) i = 1;
        else if (!strcmp(key, "rain-night")) i = 2;
        else if (!strcmp(key, "snow-night")) i = 3;
        else return false;
        if (!mark(&seen, 1u << i) ||
            !string(r, m->weather_sky[i], PRISM_SCENE_PATH_BYTES) ||
            !valid_path(m->weather_sky[i], false)) return false;
        if (take(r, '}')) return true;
    } while (take(r, ','));
    return false;
}

static bool sprite(reader_t *r, prism_scene_sprite_t *s)
{
    enum { PATH=1, X=2, Y=4, W=8, H=16, FRAMES=32, FPS=64, WHEN=128,
           PERIODS=256, WEATHER=512, ROLE=1024, MOTION=2048, TRAVEL=4096, CYCLE=8192,
           LIT=16384, OCCLUDER=32768, SLOT=65536, VARIANT=131072, TRACK=262144, ANCHOR=524288, LOOP=1048576 };
    static const char *const roles[] = {"celestial","cloud","landscape","tree","ground",
                                        "character","foreground","weather","effect"};
    static const char *const motions[] = {"still", "sway-x", "sway-y", "path"};
    uint32_t seen = 0;
    s->anchor_x = s->anchor_y = 500u;
    if (!take(r, '{')) return false;
    do {
        char key[16];
        if (!string(r, key, sizeof(key)) || !take(r, ':')) return false;
        if (!strcmp(key, "track")) {
            if (!mark(&seen, TRACK) || !track(r, s)) return false;
        } else if (!strcmp(key, "loop")) {
            char value[16];
            if (!mark(&seen, LOOP) || !string(r, value, sizeof(value))) return false;
            if (!strcmp(value, "repeat")) s->loop = PRISM_LOOP_REPEAT;
            else if (!strcmp(value, "once")) s->loop = PRISM_LOOP_ONCE;
            else if (!strcmp(value, "pingpong")) s->loop = PRISM_LOOP_PINGPONG;
            else return false;
        } else if (!strcmp(key, "anchor")) {
            if (!mark(&seen, ANCHOR) || !anchor(r, s)) return false;
        } else if (!strcmp(key, "path")) {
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
        } else if ((!strcmp(key, "role") || !strcmp(key, "motion"))) {
            bool role = !strcmp(key, "role");
            char value[16];
            if (!mark(&seen, role ? ROLE : MOTION) || !string(r, value, sizeof(value))) return false;
            unsigned n = role ? sizeof(roles)/sizeof(roles[0]) : sizeof(motions)/sizeof(motions[0]);
            const char *const *names = role ? roles : motions;
            unsigned i = 0;
            while (i < n && strcmp(value, names[i])) ++i;
            if (i == n) return false;
            if (role) s->role = (prism_scene_role_t)i;
            else s->motion = (prism_scene_motion_t)i;
        } else {
            uint32_t *dest = NULL;
            unsigned bit = 0;
            if (!strcmp(key, "x")) { dest = &s->x; bit = X; }
            else if (!strcmp(key, "y")) { dest = &s->y; bit = Y; }
            else if (!strcmp(key, "width")) { dest = &s->width; bit = W; }
            else if (!strcmp(key, "height")) { dest = &s->height; bit = H; }
            else if (!strcmp(key, "frames")) { dest = &s->frames; bit = FRAMES; }
            else if (!strcmp(key, "fps")) { dest = &s->fps; bit = FPS; }
            else if (!strcmp(key, "periods")) { dest = &s->periods; bit = PERIODS; }
            else if (!strcmp(key, "weather")) { dest = &s->weather; bit = WEATHER; }
            else if (!strcmp(key, "travel")) { dest = &s->travel; bit = TRAVEL; }
            else if (!strcmp(key, "cycle_ms")) { dest = &s->cycle_ms; bit = CYCLE; }
            else if (!strcmp(key, "lit")) { dest = &s->lit; bit = LIT; }
            else if (!strcmp(key, "occluder")) { dest = &s->occluder; bit = OCCLUDER; }
            else if (!strcmp(key, "slot")) { dest = &s->slot; bit = SLOT; }
            else if (!strcmp(key, "variant")) { dest = &s->variant; bit = VARIANT; }
            if (!dest || !mark(&seen, bit) || !number(r, dest)) return false;
        }
        if (take(r, '}')) {
            if ((seen & 16383u) != 16383u || !s->width || s->width > PRISM_SCENE_WIDTH ||
                !s->height || s->height > PRISM_SCENE_HEIGHT ||
                s->x > PRISM_SCENE_WIDTH - s->width ||
                s->y > PRISM_SCENE_HEIGHT - s->height ||
                !s->frames || s->frames > PRISM_SCENE_MAX_FRAMES ||
                (s->frames == 1 ? s->fps != 0 : !s->fps || s->fps > PRISM_SCENE_MAX_FPS))
                return false;
            {
                if (!s->periods || s->periods > PRISM_SCENE_ALL_PERIODS ||
                    !s->weather || s->weather > PRISM_SCENE_ALL_WEATHER) return false;
                if (s->motion == PRISM_MOTION_PATH) {
                    if (!(seen & TRACK) || s->travel || s->cycle_ms ||
                        s->width > PRISM_SCENE_PATH_MAX_EXTENT ||
                        s->height > PRISM_SCENE_PATH_MAX_EXTENT) return false;
                    for (unsigned i = 0; i < s->key_count; ++i)
                        if (scaled_extent(s->width, s->keys[i].scale) > PRISM_SCENE_PATH_MAX_EXTENT ||
                            scaled_extent(s->height, s->keys[i].scale) > PRISM_SCENE_PATH_MAX_EXTENT)
                            return false;
                } else if (seen & (TRACK | ANCHOR | LOOP)) return false;
                else if (s->motion == PRISM_MOTION_STILL) {
                    if (s->travel || s->cycle_ms) return false;
                } else {
                    uint32_t room = s->motion == PRISM_MOTION_SWAY_X ?
                        PRISM_SCENE_WIDTH - s->width - s->x :
                        PRISM_SCENE_HEIGHT - s->height - s->y;
                    if (!s->travel || s->travel > room ||
                        s->cycle_ms < 200u || s->cycle_ms > 600000u) return false;
                }
            }
            if (s->lit > 1u || s->occluder > 1u || s->slot > PRISM_SCENE_ACTOR_SLOTS ||
                s->variant > PRISM_SCENE_ACTOR_VARIANTS || (!!s->slot != !!s->variant) ||
                (s->slot && s->role != PRISM_LAYER_CHARACTER) ||
                (s->occluder && (s->lit || s->slot || s->frames != 1u ||
                 s->motion != PRISM_MOTION_STILL || s->when != PRISM_SCENE_ALWAYS)))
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

static bool layer_active(const prism_scene_sprite_t *s, unsigned period,
                         unsigned weather, bool playing)
{
    return (s->periods & (1u << period)) && (s->weather & (1u << weather)) &&
           (s->when != PRISM_SCENE_PLAYING || playing) &&
           (s->when != PRISM_SCENE_IDLE || !playing);
}

/* For schema 2 plan all legal states, not only the state at mount time.
 * This permits mutually exclusive variants without accounting them twice.
 * uint64_t prevents aggregate overflow even on corrupt input. */
uint32_t prism_scene_resident_bytes(const prism_scene_sprite_t *s, unsigned bpp)
{
    if (!s || (bpp != 3u && bpp != 4u) ||
        !s->width || s->width > PRISM_SCENE_WIDTH ||
        !s->height || s->height > PRISM_SCENE_HEIGHT ||
        !s->frames || s->frames > PRISM_SCENE_MAX_FRAMES ||
        s->bytes != (uint64_t)s->width * s->height * s->frames * 3u)
        return 0;
    uint32_t frames = s->frames < PRISM_SCENE_CACHE_FRAMES ?
                      s->frames : PRISM_SCENE_CACHE_FRAMES;
    return s->width * s->height * bpp * frames;
}

bool prism_scene_select_frame(const prism_scene_sprite_t *s, unsigned bpp,
    uint8_t *pixels, size_t capacity, unsigned frame, prism_scene_frame_cache_t *cache,
    prism_scene_frame_read_t reader, void *context, const uint8_t **out)
{
    uint32_t resident = prism_scene_resident_bytes(s, bpp);
    if (!resident || !pixels || capacity < resident || !cache || !out ||
        frame >= s->frames || (cache->valid &&
           (cache->frame >= s->frames || cache->bank >= PRISM_SCENE_CACHE_FRAMES)))
        return false;
    uint32_t packed = s->width * s->height * 3u;
    uint32_t stride = s->width * s->height * bpp;
    if (s->frames <= PRISM_SCENE_CACHE_FRAMES) {
        *out = pixels + frame * stride;
        return true;
    }
    if (cache->valid && cache->frame == frame) {
        *out = pixels + cache->bank * stride;
        return true;
    }
    uint32_t bank = cache->valid ? 1u - cache->bank : 0u;
    uint8_t *target = pixels + bank * stride;
    /* The validated frame/file geometry fits uint32 (max ~620 MiB).
     * A failed short/partial read never replaces the currently shown bank. */
    if (!reader || !reader(context, frame * packed, packed, target, stride))
        return false;
    *cache = (prism_scene_frame_cache_t){.frame=frame, .bank=bank, .valid=true};
    *out = target;
    return true;
}

static bool layer_peak(const prism_scene_manifest_t *m, bool expanded,
                       uint32_t limit, uint32_t *out)
{
    uint64_t peak = PRISM_SCENE_BG_BYTES + PRISM_SCENE_SCRATCH_RESERVE;
    for (unsigned period = 0; period < m->period_count; ++period)
        for (unsigned weather = 0; weather < 7u; ++weather)
            for (unsigned playing = 0; playing < 2u; ++playing) {
                uint64_t bytes = PRISM_SCENE_BG_BYTES + PRISM_SCENE_SCRATCH_RESERVE;
                uint64_t actors[PRISM_SCENE_ACTOR_SLOTS][PRISM_SCENE_ACTOR_VARIANTS] = {{0}};
                for (unsigned i = 0; i < m->sprite_count; ++i) {
                    const prism_scene_sprite_t *s = &m->sprites[i];
                    if (!layer_active(s, period, weather, playing != 0)) continue;
                    uint64_t n = prism_scene_resident_bytes(s, expanded ? 4u : 3u);
                    if (!n) return false;
                    if (s->slot) actors[s->slot-1u][s->variant-1u] += n;
                    else bytes += n;
                }
                /* Slots are independent; charge the largest selectable
                 * variant of each, not the sum of mutually exclusive actors. */
                for (unsigned slot=0; slot<PRISM_SCENE_ACTOR_SLOTS; ++slot) {
                    uint64_t max=0;
                    for (unsigned v=0; v<m->actor_count[slot]; ++v) {
                        /* A selectable actor must have at least one visible
                         * piece in every state (including not playing). */
                        if (!actors[slot][v]) return false;
                        if (actors[slot][v]>max) max=actors[slot][v];
                    }
                    bytes+=max;
                }
                if (bytes > limit) return false;
                if (bytes > peak) peak = bytes;
            }
    *out = (uint32_t)peak;
    return true;
}

static bool budget(prism_scene_manifest_t *m)
{
    if (!m->period_count || m->period_count > PRISM_SCENE_BACKGROUNDS) return false;
    uint32_t allowed = (1u << m->period_count) - 1u;
    for (unsigned i=0; i<m->sprite_count; ++i)
        if (m->sprites[i].periods & ~allowed) return false;
    for (unsigned i = 0; i < m->sprite_count; ++i)
        for (unsigned j = 0; j < i; ++j)
            if (!strcmp(m->sprites[i].path, m->sprites[j].path)) return false;
    uint32_t variants[PRISM_SCENE_ACTOR_SLOTS] = {0};
    uint32_t closed = 0, previous = 0;
    for (unsigned i=0;i<m->sprite_count;++i) {
        const prism_scene_sprite_t *s=&m->sprites[i];
        if (previous && previous!=s->slot) closed|=1u<<previous;
        if (s->slot && (closed&(1u<<s->slot))) return false; /* One contiguous painter band. */
        previous=s->slot;
        if (s->slot) {
            variants[s->slot-1u]|=1u<<(s->variant-1u);
            if (m->actor_count[s->slot-1u]<s->variant) m->actor_count[s->slot-1u]=s->variant;
        }
    }
    for (unsigned i=0;i<PRISM_SCENE_ACTOR_SLOTS;++i)
        if (variants[i]!=((1u<<m->actor_count[i])-1u)) return false;
    return layer_peak(m, false, PRISM_SCENE_LAYER_LIMIT, &m->cache_bytes);
}

static bool rect(reader_t *r, prism_scene_rect_t *p)
{
    if (!take(r, '[') || !number(r, &p->x) || !take(r, ',') ||
        !number(r, &p->y) || !take(r, ',') || !number(r, &p->width) ||
        !take(r, ',') || !number(r, &p->height) || !take(r, ']')) return false;
    return p->width && p->width <= PRISM_SCENE_WIDTH &&
           p->height && p->height <= PRISM_SCENE_HEIGHT &&
           p->x <= PRISM_SCENE_WIDTH - p->width && p->y <= PRISM_SCENE_HEIGHT - p->height;
}

static bool widget_palette(reader_t *r,uint32_t *fg,uint32_t *bg,uint32_t *accent)
{
    return take(r,'[') && number(r,fg) && *fg<=0xffffffu &&
        take(r,',') && number(r,bg) && *bg<=0xffffffu &&
        take(r,',') && number(r,accent) && *accent<=0xffffffu && take(r,']');
}
static bool widget_item(reader_t *r,prism_scene_manifest_t *m)
{
    static const char *const kinds[]={"clock","date","partner","music","battery","volume","audio","weather"};
    static const char *const actions[]={"none","settings","partner","transport"};
    prism_widget_t w={0};
    uint32_t seen=0;
    unsigned kind=PRISM_WIDGET_COUNT;
    if(!take(r,'{'))return false;
    do {
        char key[16];
        if(!string(r,key,sizeof(key))||!take(r,':'))return false;
        if(!strcmp(key,"kind")){
            char name[16];if(!mark(&seen,1u)||!string(r,name,sizeof(name)))return false;
            for(kind=0;kind<PRISM_WIDGET_COUNT&&strcmp(name,kinds[kind]);kind++){}
            if(kind==PRISM_WIDGET_COUNT)return false;
        } else if(!strcmp(key,"rect")){
            if(!mark(&seen,2u)||!rect(r,&w.rect))return false;
        } else if(!strcmp(key,"visible")){
            if(!mark(&seen,4u)||!number(r,&w.visible)||w.visible>1u)return false;
        } else if(!strcmp(key,"font")){
            if(!mark(&seen,8u)||!number(r,&w.font)||w.font<12u||w.font>56u)return false;
        } else if(!strcmp(key,"opacity")){
            if(!mark(&seen,16u)||!number(r,&w.opacity)||w.opacity>255u)return false;
        } else if(!strcmp(key,"radius")){
            if(!mark(&seen,32u)||!number(r,&w.radius)||w.radius>32u)return false;
        } else if(!strcmp(key,"z")){
            if(!mark(&seen,64u)||!number(r,&w.z)||w.z>15u)return false;
        } else if(!strcmp(key,"action")){
            char name[16];if(!mark(&seen,128u)||!string(r,name,sizeof(name)))return false;
            for(w.action=0;w.action<4u&&strcmp(name,actions[w.action]);w.action++){}
            if(w.action>=4u)return false;
        } else if(!strcmp(key,"day")){
            if(!mark(&seen,256u)||!widget_palette(r,&w.day_fg,&w.day_bg,&w.day_accent))return false;
        } else if(!strcmp(key,"night")){
            if(!mark(&seen,512u)||!widget_palette(r,&w.night_fg,&w.night_bg,&w.night_accent))return false;
        } else return false;
        if(take(r,'}')){
            if(seen!=1023u||!mark(&m->widget_mask,1u<<kind))return false;
            if(kind==PRISM_WIDGET_MUSIC){
                if(w.rect.width<200u||w.rect.height<150u||w.font<16u||w.font>24u||
                    (w.action!=PRISM_WIDGET_TRANSPORT&&w.action!=PRISM_WIDGET_NONE))return false;
            } else {
                if(w.rect.height<w.font||w.rect.width<32u||
                    w.action==PRISM_WIDGET_TRANSPORT||
                    (w.action==PRISM_WIDGET_SELECT&&kind!=PRISM_WIDGET_PARTNER))return false;
                if(w.action!=PRISM_WIDGET_NONE&&(w.rect.width<48u||w.rect.height<32u))return false;
            }
            m->widgets[kind]=w;return true;
        }
    }while(take(r,','));
    return false;
}
static bool widgets(reader_t *r,prism_scene_manifest_t *m)
{
    uint32_t seen=0,version;
    if(!take(r,'{'))return false;
    do{
        char key[16];
        if(!string(r,key,sizeof(key))||!take(r,':'))return false;
        if(!strcmp(key,"version")){
            if(!mark(&seen,1u)||!number(r,&version)||version!=1u)return false;
        }else if(!strcmp(key,"items")){
            if(!mark(&seen,2u)||!take(r,'['))return false;
            if(!take(r,']')){
                do{if(!widget_item(r,m))return false;}while(take(r,','));
                if(!take(r,']'))return false;
            }
        }else return false;
        if(take(r,'}'))return seen==3u;
    }while(take(r,','));
    return false;
}
static bool widget_overlap(const prism_scene_rect_t *p,const prism_scene_rect_t *q)
{
    return p->x<q->x+q->width&&q->x<p->x+p->width&&
           p->y<q->y+q->height&&q->y<p->y+p->height;
}
static bool resolve_widgets(prism_scene_manifest_t *m)
{
    static const unsigned slots[]={PRISM_UI_CLOCK,PRISM_UI_DATE,PRISM_UI_STATUS};
    static const unsigned fonts[]={48,20,16};
    for(unsigned i=0;i<PRISM_WIDGET_COUNT;i++){
        prism_widget_t *w=&m->widgets[i];
        if(!(m->widget_mask&(1u<<i))){
            *w=(prism_widget_t){.font=16,.z=i,.day_fg=m->day_text,.night_fg=m->night_text,
                .day_accent=m->panel_accent,.night_accent=m->panel_accent};
            if(i<3){w->rect=m->ui[slots[i]];w->visible=1;w->font=fonts[i];
                if(i==PRISM_WIDGET_PARTNER)w->action=PRISM_WIDGET_SELECT;
            }else if(i==PRISM_WIDGET_MUSIC){
                *w=(prism_widget_t){.rect={20,184,226,164},.visible=1,.font=20,
                    .opacity=230,.radius=18,.z=3,.action=PRISM_WIDGET_TRANSPORT,
                    .day_fg=0x36552e,.day_bg=0xfff9e5,.day_accent=0x74954c,
                    .night_fg=0xf3f0db,.night_bg=0x23374e,.night_accent=0x48617a};
            }
        }else if(w->visible){
            /* The system dock and FLUX rescue always remain accessible. */
            for(unsigned j=PRISM_UI_APPS;j<=PRISM_UI_RESCUE;j++)
                if(widget_overlap(&w->rect,&m->ui[j]))return false;
        }
    }
    /* Existing Fairy exports predate the weather widget. Install a safe default
     * only when the reserved space is free; explicit layouts always win. */
    if(!strcmp(m->id,"prism.fairy") && !(m->widget_mask&(1u<<PRISM_WIDGET_WEATHER))){
        prism_widget_t *w=&m->widgets[PRISM_WIDGET_WEATHER];
        w->rect=(prism_scene_rect_t){37,154,209,28};
        w->font=18;w->visible=1;
        for(unsigned i=0;i<PRISM_WIDGET_WEATHER;i++)
            if(m->widgets[i].visible&&widget_overlap(&w->rect,&m->widgets[i].rect))w->visible=0;
        for(unsigned i=0;i<PRISM_UI_COUNT;i++)
            if(widget_overlap(&w->rect,&m->ui[i])&&(i==PRISM_UI_BRAND||(i>=PRISM_UI_APPS&&i<=PRISM_UI_RESCUE)))w->visible=0;
    }
    /* Explicitly configured interactive widgets may not obscure each other.
     * Legacy-only layouts remain byte-for-byte backwards compatible. */
    for(unsigned i=0;i<PRISM_WIDGET_COUNT;i++)for(unsigned j=0;j<i;j++){
        const prism_widget_t *a=&m->widgets[i],*b=&m->widgets[j];
        if((m->widget_mask&((1u<<i)|(1u<<j)))&&a->visible&&b->visible&&
           a->action!=PRISM_WIDGET_NONE&&b->action!=PRISM_WIDGET_NONE&&
           widget_overlap(&a->rect,&b->rect))return false;
    }
    return true;
}

static bool ui(reader_t *r, prism_scene_manifest_t *m)
{
    static const char *const slots[] = {"brand","clock","date","status","apps",
                                        "settings","rescue","catalog"};
    static const char *const colors[] = {"day_text","night_text","panel_bg",
                                         "panel_fg","panel_surface","panel_accent"};
    uint32_t *values[] = {&m->day_text,&m->night_text,&m->panel_bg,&m->panel_fg,
                          &m->panel_surface,&m->panel_accent};
    uint32_t seen = 0;
    if (!take(r, '{')) return false;
    do {
        char key[16];
        if (!string(r,key,sizeof(key)) || !take(r,':')) return false;
        unsigned i = 0;
        while (i < PRISM_UI_COUNT && strcmp(key,slots[i])) ++i;
        if (i < PRISM_UI_COUNT) {
            if (!mark(&seen,1u<<i) || !rect(r,&m->ui[i])) return false;
        } else {
            unsigned j = 0;
            while (j < 6 && strcmp(key,colors[j])) ++j;
            if (j == 6 || !mark(&seen,1u<<(PRISM_UI_COUNT+j)) ||
                !number(r,values[j]) || *values[j] > 0xffffffu) return false;
        }
        if (take(r,'}')) {
            /* Mandatory system actions cannot be reduced to an unusable
             * target. Catalog needs room for at least one row plus nav. */
            if (seen != ((1u << (PRISM_UI_COUNT+6u))-1u)) return false;
            for (unsigned a=PRISM_UI_APPS; a<=PRISM_UI_RESCUE; ++a) {
                const prism_scene_rect_t *p=&m->ui[a];
                if (p->width<64 || p->height<32) return false;
                /* Clickable controls must not overlap each other. */
                for (unsigned b=PRISM_UI_APPS; b<a; ++b) {
                    const prism_scene_rect_t *q=&m->ui[b];
                    if (p->x < q->x+q->width && q->x < p->x+p->width &&
                        p->y < q->y+q->height && q->y < p->y+p->height) return false;
                }
            }
            const prism_scene_rect_t *panel = &m->ui[PRISM_UI_CATALOG];
            if (panel->width < 160 || panel->height < 96) return false;
            for (unsigned a=PRISM_UI_APPS; a<=PRISM_UI_RESCUE; ++a) {
                const prism_scene_rect_t *p=&m->ui[a];
                if (p->x < panel->x+panel->width && panel->x < p->x+p->width &&
                    p->y < panel->y+panel->height && panel->y < p->y+p->height) return false;
            }
            return true;
        }
    } while (take(r,','));
    return false;
}

static bool lighting(reader_t *r, prism_scene_manifest_t *m)
{
    if (!take(r,'[')) return false;
    for (unsigned i=0;i<PRISM_SCENE_LEGACY_PERIODS;++i) {
        if (i && !take(r,',')) return false;
        if (!take(r,'[') || !number(r,&m->light_rgb[i]) || m->light_rgb[i]>0xffffffu ||
            !take(r,',') || !number(r,&m->light_strength[i]) || m->light_strength[i]>255u ||
            !take(r,']')) return false;
    }
    return take(r,']');
}


/* Timeline tuples: [start_minute, sky path, tint RGB, tint strength, night 0/1].
 * Sorted starts, including an optional nonzero first start: the last interval
 * wraps to the first at midnight. Repeated sky paths are intentional. */
static bool timeline(reader_t *r, prism_scene_manifest_t *m)
{
    if (!take(r, '[')) return false;
    do {
        unsigned i = m->period_count;
        uint32_t night;
        if (i >= PRISM_SCENE_BACKGROUNDS ||
            !take(r, '[') || !number(r, &m->period_start[i]) ||
            m->period_start[i] >= 1440u ||
            (i && m->period_start[i] <= m->period_start[i-1u]) ||
            !take(r, ',') || !string(r, m->backgrounds[i], PRISM_SCENE_PATH_BYTES) ||
            !valid_path(m->backgrounds[i], false) ||
            !take(r, ',') || !number(r, &m->light_rgb[i]) || m->light_rgb[i] > 0xffffffu ||
            !take(r, ',') || !number(r, &m->light_strength[i]) || m->light_strength[i] > 255u ||
            !take(r, ',') || !number(r, &night) || night > 1u ||
            !take(r, ']')) return false;
        if (night) m->night_mask |= 1u << i;
        ++m->period_count;
        if (take(r, ']')) return true;
    } while (take(r, ','));
    return false;
}

bool prism_scene_parse_scratch(const void *bytes, size_t len, prism_scene_manifest_t *out, prism_scene_manifest_t *m)
{
    if (!bytes || !out || !m || m == out || !len || len > PRISM_SCENE_MAX_BYTES) return false;
    reader_t r = {.p = bytes, .end = (const unsigned char *)bytes + len};
    memset(m, 0, sizeof(*m));
    uint32_t seen = 0;
    uint32_t value;
    if (!take(&r, '{')) return false;
    do {
        char key[16];
        if (!string(&r, key, sizeof(key)) || !take(&r, ':')) return false;
        if (!strcmp(key, "schema")) {
            if (!mark(&seen, 1u) || !number(&r, &m->schema) || m->schema != 2u) return false;
        } else if (!strcmp(key, "kind")) {
            if (!mark(&seen, 2u) || !named(&r, "desktop-scene")) return false;
        } else if (!strcmp(key, "id")) {
            if (!mark(&seen, 4u) || !string(&r, m->id, sizeof(m->id)) || !prism_scene_valid_id(m->id)) return false;
        } else if (!strcmp(key, "version")) {
            if (!mark(&seen, 8u) || !number(&r, &m->version) || !m->version ||
                m->version > INT32_MAX) return false;
        } else if (!strcmp(key, "board")) {
            if (!mark(&seen, 16u) || !named(&r, "fakepod-s31")) return false;
        } else if (!strcmp(key, "width")) {
            if (!mark(&seen, 32u) || !number(&r, &value) || value != PRISM_SCENE_WIDTH) return false;
        } else if (!strcmp(key, "height")) {
            if (!mark(&seen, 64u) || !number(&r, &value) || value != PRISM_SCENE_HEIGHT) return false;
        } else if (!strcmp(key, "sky")) {
            if (!mark(&seen, 128u) || !backgrounds(&r, m)) return false;
        } else if (!strcmp(key, "layers")) {
            if (!mark(&seen, 256u) || !sprites(&r, m)) return false;
        } else if (!strcmp(key, "ui")) {
            if (!mark(&seen, 512u) || !ui(&r, m)) return false;
        } else if (!strcmp(key, "timeline")) {
            if (!mark(&seen, 2048u) || !timeline(&r, m)) return false;
        } else if (!strcmp(key, "weather_sky")) {
            if (!mark(&seen, 4096u) || !weather_backgrounds(&r, m)) return false;
        } else if (!strcmp(key, "widgets")) {
            if (!mark(&seen,8192u) || !widgets(&r,m)) return false;
        } else if (!strcmp(key, "lighting")) {
            if (!mark(&seen, 1024u) || !lighting(&r, m)) return false;
        } else return false;
        if (take(&r, '}')) {
            space(&r);
            if ((seen & 895u) != 895u || r.p != r.end) return false;
            if (seen & 2048u) {
                if (seen & (128u | 1024u)) return false; /* one time contract */
            } else {
                if (!(seen & 128u)) return false;
                static const uint32_t starts[] = {300u,480u,720u,1020u,1200u};
                m->period_count = PRISM_SCENE_LEGACY_PERIODS;
                memcpy(m->period_start, starts, sizeof(starts));
                m->night_mask = 1u << PRISM_SCENE_NIGHT;
            }
            if (!resolve_widgets(m) || !budget(m)) return false;
            *out = *m;
            return true;
        }
    } while (take(&r, ','));
    return false;
}

bool prism_scene_parse(const void *bytes, size_t len, prism_scene_manifest_t *out)
{
    prism_scene_manifest_t scratch;
    return prism_scene_parse_scratch(bytes, len, out, &scratch);
}

const char *prism_scene_background(const prism_scene_manifest_t *m,
                                   unsigned period, prism_scene_weather_t weather)
{
    if (!m || !m->period_count || m->period_count > PRISM_SCENE_BACKGROUNDS ||
        period >= m->period_count || weather < PRISM_WEATHER_UNKNOWN ||
        weather > PRISM_WEATHER_FOG) return NULL;
    if (weather == PRISM_WEATHER_RAIN || weather == PRISM_WEATHER_SNOW) {
        unsigned i = weather == PRISM_WEATHER_RAIN ? 0u : 1u;
        if ((m->night_mask & (1u << period)) && m->weather_sky[i+2u][0])
            return m->weather_sky[i+2u];
        if (m->weather_sky[i][0]) return m->weather_sky[i];
    }
    return m->backgrounds[period];
}

bool prism_scene_plan_selected(const prism_scene_manifest_t *m, unsigned minute,
                               prism_scene_weather_t weather, bool playing,
                               const uint32_t choices[PRISM_SCENE_ACTOR_SLOTS], prism_scene_plan_t *out)
{
    if (!m || !out || !choices || minute >= 1440u || m->sprite_count > PRISM_SCENE_MAX_SPRITES ||
        weather < PRISM_WEATHER_UNKNOWN || weather > PRISM_WEATHER_FOG) return false;
    for (unsigned i=0;i<PRISM_SCENE_ACTOR_SLOTS;++i)
        if (choices[i]>m->actor_count[i] || (!!choices[i]!=!!m->actor_count[i])) return false;
    prism_scene_plan_t p = {0};
    if (!m->period_count || m->period_count > PRISM_SCENE_BACKGROUNDS) return false;
    p.period = m->period_count - 1u;
    for (unsigned i = 0; i < m->period_count; ++i) {
        if (minute < m->period_start[i]) break;
        p.period = i;
    }
    p.visible_bytes = PRISM_SCENE_BG_BYTES;
    for (unsigned i = 0; i < m->sprite_count; ++i) {
        const prism_scene_sprite_t *s = &m->sprites[i];
        bool visible = layer_active(s, p.period, weather, playing) &&
            (!s->slot || choices[s->slot-1u]==s->variant);
        if (visible) {
            p.sprite_mask |= 1u << i;
            uint32_t resident = prism_scene_resident_bytes(s, 3u);
            if (!resident || resident > PRISM_SCENE_LAYER_LIMIT - p.visible_bytes) return false;
            p.visible_bytes += resident;
        }
    }
    *out = p;
    return true;
}

bool prism_scene_plan(const prism_scene_manifest_t *m, unsigned minute,
                      prism_scene_weather_t weather, bool playing, prism_scene_plan_t *out)
{
    if (!m) return false;
    uint32_t choices[PRISM_SCENE_ACTOR_SLOTS];
    for (unsigned i=0;i<PRISM_SCENE_ACTOR_SLOTS;++i) choices[i]=m->actor_count[i]?1u:0u;
    return prism_scene_plan_selected(m,minute,weather,playing,choices,out);
}

bool prism_scene_check_assets(const prism_scene_manifest_t *m,
                              prism_scene_asset_check_t check, void *context)
{
    if (!m || !check || m->sprite_count > PRISM_SCENE_MAX_SPRITES) return false;
    if (!m->period_count || m->period_count > PRISM_SCENE_BACKGROUNDS) return false;
    for (unsigned i = 0; i < m->period_count; ++i) {
        bool first = true;
        for (unsigned j=0; j<i; ++j)
            if (!strcmp(m->backgrounds[i], m->backgrounds[j])) { first = false; break; }
        if (first && !check(context, m->backgrounds[i], PRISM_SCENE_BG_BYTES)) return false;
    }
    for (unsigned i = 0; i < 4u; ++i) {
        const char *path = m->weather_sky[i];
        if (!path[0]) continue;
        bool first = true;
        for (unsigned j = 0; j < m->period_count; ++j)
            if (!strcmp(path, m->backgrounds[j])) { first = false; break; }
        for (unsigned j = 0; j < i; ++j)
            if (!strcmp(path, m->weather_sky[j])) { first = false; break; }
        if (first && !check(context, path, PRISM_SCENE_BG_BYTES)) return false;
    }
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


bool prism_scene_desktop_cache_for(const prism_scene_manifest_t *m, uint32_t limit, uint32_t *out)
{
    if (!m || !out || m->sprite_count > PRISM_SCENE_MAX_SPRITES || m->schema != 2u ||
        limit < PRISM_SCENE_BG_BYTES + PRISM_SCENE_SCRATCH_RESERVE ||
        limit > PRISM_SCENE_LAYER_LIMIT) return false;
    for (unsigned i = 0; i < m->sprite_count; ++i)
        if (!m->sprites[i].bytes || m->sprites[i].bytes % 3u) return false;
    return layer_peak(m, true, limit, out);
}

bool prism_scene_desktop_cache(const prism_scene_manifest_t *m, uint32_t *out)
{
    return prism_scene_desktop_cache_for(m, PRISM_SCENE_LAYER_DEFAULT, out);
}

bool prism_scene_layer_position(const prism_scene_sprite_t *s, uint32_t elapsed_ms,
                                 uint32_t *x, uint32_t *y)
{
    if (!s || !x || !y || !s->width || !s->height ||
        s->width > PRISM_SCENE_WIDTH || s->height > PRISM_SCENE_HEIGHT ||
        s->x > PRISM_SCENE_WIDTH - s->width || s->y > PRISM_SCENE_HEIGHT - s->height)
        return false;
    uint32_t px = s->x, py = s->y;
    if (s->motion != PRISM_MOTION_STILL) {
        if (!s->cycle_ms || !s->travel) return false;
        uint32_t room = s->motion == PRISM_MOTION_SWAY_X ? PRISM_SCENE_WIDTH - s->width - px :
                        s->motion == PRISM_MOTION_SWAY_Y ? PRISM_SCENE_HEIGHT - s->height - py : 0;
        if (s->travel > room) return false;
        uint64_t phase = (uint64_t)(elapsed_ms % s->cycle_ms) * 2u;
        if (phase > s->cycle_ms) phase = 2ull * s->cycle_ms - phase;
        uint32_t delta = (uint32_t)(phase * s->travel / s->cycle_ms);
        if (s->motion == PRISM_MOTION_SWAY_X) px += delta;
        else py += delta;
    }
    *x = px; *y = py;
    return true;
}

static int32_t interpolate(int32_t a, int32_t b, uint32_t t, uint32_t duration)
{
    return a + (int32_t)(((int64_t)b - a) * t / duration);
}

bool prism_scene_layer_pose(const prism_scene_sprite_t *s, uint32_t elapsed_ms,
                            prism_scene_pose_t *out)
{
    if (!s || !out) return false;
    if (s->motion != PRISM_MOTION_PATH) {
        uint32_t x, y;
        if (!prism_scene_layer_position(s, elapsed_ms, &x, &y)) return false;
        *out = (prism_scene_pose_t){(int32_t)x, (int32_t)y, s->width, s->height, 255u};
        return true;
    }
    /* All keys have already been validated by the manifest parser. */
    if (s->key_count < 2u || s->key_count > PRISM_SCENE_MAX_KEYS ||
        !s->keys[s->key_count-1u].ms) return false;
    uint32_t end = s->keys[s->key_count-1u].ms, t;
    switch (s->loop) {
    case PRISM_LOOP_REPEAT: t = elapsed_ms % end; break;
    case PRISM_LOOP_ONCE: t = elapsed_ms < end ? elapsed_ms : end; break;
    case PRISM_LOOP_PINGPONG:
        /* Divide rather than multiply the duration to avoid overflow. */
        t = elapsed_ms % end;
        if ((elapsed_ms / end) & 1u) t = end - t;
        break;
    default: return false;
    }
    unsigned i = 1;
    while (i < s->key_count-1u && t >= s->keys[i].ms) ++i;
    const prism_scene_key_t *a = &s->keys[i-1u], *b = &s->keys[i];
    if (b->ms <= a->ms || t < a->ms) return false;
    uint32_t dt = t - a->ms, duration = b->ms - a->ms;
    /* Preserve legacy linear interpolation exactly. Other curves use Q16
     * without floating point or heap, evaluated only once per layer pose. */
    if (a->easing != PRISM_EASE_LINEAR) {
        if (a->easing > PRISM_EASE_STEP) return false;
        uint32_t q = (uint32_t)((uint64_t)dt * 65536u / duration);
        uint32_t inv = 65536u - q;
        switch (a->easing) {
        case PRISM_EASE_IN: q = (uint32_t)((uint64_t)q*q / 65536u); break;
        case PRISM_EASE_OUT: q = 65536u - (uint32_t)((uint64_t)inv*inv / 65536u); break;
        case PRISM_EASE_IN_OUT:
            q = q <= 32768u ? (uint32_t)(2ull*q*q / 65536u) :
                65536u - (uint32_t)(2ull*inv*inv / 65536u);
            break;
        case PRISM_EASE_STEP: q = dt == duration ? 65536u : 0u; break;
        default: return false;
        }
        dt = q; duration = 65536u;
    }
    uint32_t scale = (uint32_t)interpolate(a->scale, b->scale, dt, duration);
    uint32_t w = scaled_extent(s->width, scale), h = scaled_extent(s->height, scale);
    int32_t x = interpolate(a->x, b->x, dt, duration) - (int32_t)((w*s->anchor_x+500u)/1000u);
    int32_t y = interpolate(a->y, b->y, dt, duration) - (int32_t)((h*s->anchor_y+500u)/1000u);
    *out = (prism_scene_pose_t){x, y, w, h, (uint8_t)interpolate(a->opacity, b->opacity, dt, duration)};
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

bool prism_scene_tint_argb8888(uint8_t *pixels, size_t bytes, uint32_t rgb, uint32_t strength)
{
    if (!pixels || !bytes || bytes%4u || rgb>0xffffffu || strength>255u) return false;
    if (!strength) return true;
    for (size_t i=0;i<bytes;i+=4u)
        for (unsigned c=0;c<3u;++c)
            pixels[i+c]=(uint8_t)(((uint32_t)pixels[i+c]*(255u-strength)+
                         ((rgb>>(8u*c))&255u)*strength+127u)/255u);
    return true;
}

bool prism_scene_restore_background(uint8_t *pixels, size_t bytes,
                                    const uint8_t *bg, size_t bg_bytes,
                                    const prism_scene_sprite_t *s)
{
    if (!pixels || !bg || !s || !s->occluder || s->frames!=1u ||
        !s->width || !s->height || s->width>PRISM_SCENE_WIDTH || s->height>PRISM_SCENE_HEIGHT ||
        s->x>PRISM_SCENE_WIDTH-s->width || s->y>PRISM_SCENE_HEIGHT-s->height ||
        bytes!=(size_t)s->width*s->height*4u || bg_bytes!=PRISM_SCENE_BG_BYTES) return false;
    for (uint32_t y=0;y<s->height;++y) for (uint32_t x=0;x<s->width;++x) {
        size_t at=((size_t)(s->y+y)*PRISM_SCENE_WIDTH+s->x+x)*2u;
        uint16_t rgb=(uint16_t)bg[at]|(uint16_t)(bg[at+1u]<<8);
        uint8_t *p=pixels+((size_t)y*s->width+x)*4u;
        unsigned r=(rgb>>11)&31u,g=(rgb>>5)&63u,b=rgb&31u;
        p[0]=(uint8_t)((b<<3)|(b>>2));p[1]=(uint8_t)((g<<2)|(g>>4));p[2]=(uint8_t)((r<<3)|(r>>2));
        /* Original alpha is the silhouette, not a uniformly darkened canvas. */
    }
    return true;
}

bool prism_scene_actor_request(prism_scene_actor_t *a, uint32_t variant, uint32_t count, uint32_t now)
{
    if (!a || !a->active || !variant || variant>count || count>PRISM_SCENE_ACTOR_VARIANTS ||
        a->active>count || a->phase!=PRISM_ACTOR_IDLE || variant==a->active) return false;
    a->target=variant;a->started=now;a->phase=PRISM_ACTOR_EXIT;
    return true;
}

bool prism_scene_actor_tick(prism_scene_actor_t *a, uint32_t now, bool animate)
{
    if (!a || a->phase==PRISM_ACTOR_IDLE) return false;
    if (!animate) {
        bool changed=a->active!=a->target;
        a->active=a->target;a->phase=PRISM_ACTOR_IDLE;a->started=now;
        return changed;
    }
    if (now-a->started<PRISM_SCENE_ACTOR_TRANSITION_MS) return false;
    a->started=now;
    if (a->phase==PRISM_ACTOR_EXIT) {
        a->active=a->target;a->phase=PRISM_ACTOR_ENTER;
        return true; /* UI owner frees old variant before loading the new one. */
    }
    a->phase=PRISM_ACTOR_IDLE;return false;
}

uint8_t prism_scene_actor_opacity(const prism_scene_actor_t *a, uint32_t now)
{
    if (!a || a->phase==PRISM_ACTOR_IDLE) return 255u;
    uint32_t t=now-a->started;
    if (t>PRISM_SCENE_ACTOR_TRANSITION_MS) t=PRISM_SCENE_ACTOR_TRANSITION_MS;
    unsigned v=t*255u/PRISM_SCENE_ACTOR_TRANSITION_MS;
    return (uint8_t)(a->phase==PRISM_ACTOR_EXIT?255u-v:v);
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
    } else return false;
    *out = p;
    return true;
}

/* PEN/1: small, independent, procedural overlays. No frame files or allocation. */
static unsigned env_u16(const uint8_t *p) {return p[0]|((unsigned)p[1]<<8);}
static bool env_active(const prism_env_effect_t *e,bool night,prism_scene_weather_t weather)
{
    return weather!=PRISM_WEATHER_UNKNOWN && (e->periods&(night?2u:1u)) &&
        (e->weather&(1u<<weather)) &&
        (e->kind!=PRISM_ENV_RAIN || weather==PRISM_WEATHER_RAIN) &&
        (e->kind!=PRISM_ENV_SNOW || weather==PRISM_WEATHER_SNOW);
}
static prism_env_effect_t env_record(const uint8_t *p)
{
    return (prism_env_effect_t){env_u16(p),env_u16(p+2),env_u16(p+4),env_u16(p+6),
        env_u16(p+8),env_u16(p+10),env_u16(p+12),env_u16(p+14),env_u16(p+16),env_u16(p+18),
        (uint32_t)p[20]|((uint32_t)p[21]<<8)|((uint32_t)p[22]<<16)};
}
bool prism_environment_parse(const uint8_t *data,size_t size,prism_environment_t *out)
{
    if(!data || !out || size<PRISM_ENV_HEADER)return false;
    bool legacy=!memcmp(data,"PEN1",4) && env_u16(data+4)==1;
    bool modern=!memcmp(data,"PEN2",4) && env_u16(data+4)==2;
    unsigned count=env_u16(data+8);
    if((!legacy && !modern) || env_u16(data+6)>PRISM_WEATHER_FOG ||
       count>(legacy?PRISM_ENV_KINDS:PRISM_ENV_RECORDS_MAX) || env_u16(data+10)!=0 ||
       size!=PRISM_ENV_HEADER+count*PRISM_ENV_RECORD)return false;
    /* Two-pass validation avoids putting the expanded profile table on task stack
     * and preserves the caller's output when validation fails. */
    unsigned seen[2][PRISM_WEATHER_FOG+1]={{0}}, total[2][PRISM_WEATHER_FOG+1]={{0}};
    unsigned legacy_seen=0;
    for(unsigned i=0;i<count;i++){
        const uint8_t *p=data+PRISM_ENV_HEADER+i*PRISM_ENV_RECORD;
        prism_env_effect_t e=env_record(p);
        if(e.kind>=PRISM_ENV_KINDS || !e.count || e.count>PRISM_ENV_MAX ||
           !e.periods || e.periods>3 || !e.weather || e.weather>127 || !e.speed || e.speed>5 ||
           !e.opacity || e.opacity>255 || e.w<2 || e.h<2 || e.w>460 || e.h>460 ||
           e.x>460-e.w || e.y>460-e.h || p[23])return false;
        if(legacy && (legacy_seen&(1u<<e.kind)))return false;
        legacy_seen|=1u<<e.kind;
        for(unsigned night=0;night<2;night++)for(unsigned w=1;w<=PRISM_WEATHER_FOG;w++){
            if(!env_active(&e,night!=0,(prism_scene_weather_t)w))continue;
            if(seen[night][w]&(1u<<e.kind))return false;
            seen[night][w]|=1u<<e.kind;
            total[night][w]+=e.count;if(total[night][w]>PRISM_ENV_MAX)return false;
        }
    }
    memset(out,0,sizeof(*out));out->weather=(uint16_t)env_u16(data+6);out->count=(uint16_t)count;
    for(unsigned i=0;i<count;i++)out->effects[i]=env_record(data+PRISM_ENV_HEADER+i*PRISM_ENV_RECORD);
    return true;
}
/* Built-in real-weather profiles, kept in sync with Studio defaults.
 * No unknown-weather particles, no synthetic weather. */
void prism_environment_default(prism_environment_t *out)
{
    static const prism_env_effect_t defaults[]={
        {2,6,1,2,2,180,0,30,460,370,0xa7bf65},
        {3,8,1,2,2,205,0,40,460,360,0xf5aec4},
        {6,4,1,2,1,110,0,10,460,110,0xfffdf2},
        {4,8,2,2,1,220,20,230,420,160,0xf9e788},
        {5,12,2,2,1,220,0,5,460,140,0xfdf5da},
        {6,2,2,2,1,90,0,10,460,110,0xa5bcd8},
        {7,1,2,2,1,190,381,63,32,32,0xffd981},
        {8,1,2,2,1,55,369,51,56,56,0xffd981},
        {2,6,1,4,2,175,0,30,460,370,0x91ad85},
        {3,6,1,4,2,180,0,40,460,360,0xd9b6d5},
        {6,10,1,4,1,200,0,10,460,110,0xffffff},
        {4,10,2,4,1,195,20,230,420,160,0xc5edb3},
        {5,2,2,4,1,130,0,5,460,140,0xc5d8f2},
        {6,8,2,4,1,155,0,10,460,110,0xd6e1f2},
        {7,1,2,4,1,180,381,63,32,32,0xffd9a0},
        {8,1,2,4,1,48,369,51,56,56,0xffd9a0},
        {2,8,1,8,3,165,0,30,460,370,0x839a77},
        {6,12,1,8,1,160,0,10,460,110,0xaabac7},
        {4,6,2,8,1,175,20,230,420,160,0x9dd7c9},
        {6,10,2,8,1,140,0,10,460,110,0x697d98},
        {7,1,2,8,1,180,381,63,32,32,0xffc896},
        {8,1,2,8,1,45,369,51,56,56,0xffc896},
        {0,18,1,16,4,165,0,55,460,355,0x92cbe9},
        {6,4,1,16,2,175,0,10,460,110,0x788c9f},
        {0,18,2,16,4,190,0,55,460,355,0x79aee5},
        {6,4,2,16,2,160,0,10,460,110,0x465773},
        {7,1,2,16,1,200,381,63,32,32,0xffc58f},
        {8,1,2,16,1,55,369,51,56,56,0xffc58f},
        {1,20,1,32,2,235,0,35,460,375,0xf7fbff},
        {6,4,1,32,1,150,0,10,460,110,0xf0f5fa},
        {1,20,2,32,2,225,0,35,460,375,0xc8e5ff},
        {6,2,2,32,1,130,0,10,460,110,0xb8cee5},
        {7,1,2,32,1,190,381,63,32,32,0xffe1ad},
        {8,1,2,32,1,48,369,51,56,56,0xffe1ad},
        {2,6,1,64,1,100,0,30,460,370,0xa3b8a2},
        {6,12,1,64,1,100,0,130,460,220,0xe1e8e5},
        {4,6,2,64,1,150,20,230,420,160,0xb9e0d6},
        {6,10,2,64,1,110,0,130,460,220,0x9eafca},
        {7,1,2,64,1,170,381,63,32,32,0xffe6b0},
        {8,1,2,64,1,55,369,51,56,56,0xffe6b0},
    };
    if(!out)return;
    memset(out,0,sizeof(*out));out->weather=PRISM_WEATHER_UNKNOWN;
    out->count=sizeof(defaults)/sizeof(defaults[0]);memcpy(out->effects,defaults,sizeof(defaults));
}
unsigned prism_environment_cloud_budget(const prism_environment_t *env)
{
    unsigned max=0;
    if(!env||env->count>PRISM_ENV_RECORDS_MAX)return 0;
    for(unsigned n=0;n<2;n++)for(unsigned w=1;w<=PRISM_WEATHER_FOG;w++){
        unsigned count=0;
        for(unsigned i=0;i<env->count;i++)if(env->effects[i].kind==PRISM_ENV_CLOUD&&env_active(&env->effects[i],n!=0,(prism_scene_weather_t)w))count+=env->effects[i].count;
        if(count>max)max=count;
    }
    return max>PRISM_ENV_MAX?PRISM_ENV_MAX:max;
}
static unsigned env_wave(uint32_t t,unsigned period)
{
    unsigned v=t%period;return v>period/2?period-v:v;
}
unsigned prism_environment_frame(const prism_environment_t *env,bool night,
    prism_scene_weather_t weather,uint32_t elapsed,prism_env_particle_t out[PRISM_ENV_MAX])
{
    if(!env || !out || env->count>PRISM_ENV_RECORDS_MAX || (unsigned)weather>PRISM_WEATHER_FOG)return 0;
    unsigned n=0;
    for(unsigned i=0;i<env->count;i++){
        const prism_env_effect_t *e=&env->effects[i];
        if(!env_active(e,night,weather) || e->kind>=PRISM_ENV_KINDS)continue;
        uint32_t t=elapsed/200u*e->speed;
        for(unsigned k=0;k<e->count && n<PRISM_ENV_MAX;k++){
            uint32_t seed=(k+1u)*0x9e3779b9u ^ (e->kind+1u)*0x85ebca6bu;
            seed^=seed>>16;seed*=0x7feb352du;seed^=seed>>16;
            unsigned variant=seed%3u,depth=(seed>>8)%3u,alpha=e->opacity;
            uint32_t dx=0,dy=0;
            unsigned sway=env_wave(t+seed%48u,48);
            unsigned pulse=env_wave(t+seed%32u,32);
            switch(e->kind){
                case PRISM_ENV_RAIN:dx=t*(depth+2u);dy=t*(8u+depth*3u);alpha=alpha*(7u+depth)/9u;break;
                case PRISM_ENV_SNOW:dx=t/3u+sway*(depth+1u);dy=t*(1u+depth);break;
                case PRISM_ENV_LEAF:dx=t*(depth+1u)+sway*2u;dy=t*(1u+depth);variant=(t/5u+seed%3u)%3u;break;
                case PRISM_ENV_PETAL:dx=t/2u+sway*2u;dy=t*(1u+depth);variant=(t/6u+seed%3u)%3u;break;
                case PRISM_ENV_FIREFLY:dx=sway*2u;dy=env_wave(t+seed%62u,62);alpha=alpha*(2u+pulse)/18u;break;
                case PRISM_ENV_STAR:alpha=alpha*(4u+pulse)/20u;break;
                case PRISM_ENV_CLOUD:dx=t*(1u+depth)/4u;
                    variant=weather==PRISM_WEATHER_CLEAR?0u:weather==PRISM_WEATHER_CLOUDY?(seed%4u==0?0u:1u):weather==PRISM_WEATHER_SNOW?1u:2u;break;
                case PRISM_ENV_LAMP:case PRISM_ENV_HALO:alpha=alpha*(12u+pulse)/28u;break;
                default:continue;
            }
            unsigned w=prism_env_art_size[e->kind][variant][0],h=prism_env_art_size[e->kind][variant][1];
            if(w>e->w)w=e->w;
            if(h>e->h)h=e->h;
            unsigned x=(seed*97u+dx)%(e->w-w+1),y=(seed*43u+dy)%(e->h-h+1);
            /* Fade near wrap edges rather than popping into view. */
            if(e->kind<=PRISM_ENV_PETAL || e->kind==PRISM_ENV_CLOUD){
                unsigned pos=e->kind==PRISM_ENV_CLOUD?x:y, span=e->kind==PRISM_ENV_CLOUD?e->w-w:e->h-h;
                unsigned edge=pos<span-pos?pos:span-pos;
                if(span>=24u && edge<12u)alpha=alpha*(edge+2u)/14u;
            }
            if(e->kind==PRISM_ENV_LAMP || e->kind==PRISM_ENV_HALO){x=(e->w-w)/2;y=(e->h-h)/2;}
            out[n++]=(prism_env_particle_t){e->x+x,e->y+y,w,h,alpha,e->kind,e->color,variant};
        }
    }
    return n;
}

void prism_cloud_mask_default(prism_cloud_mask_t *out)
{
    /* Conservative skyline and lake clearance for the bundled Fairy meadow.
     * Custom scenes can provide a full or independently edited sky mask. */
    static const prism_scene_rect_t safe[]={{0,0,225,60},{30,60,210,35},{35,95,165,30},{38,181,385,45}};
    memset(out,0,sizeof(*out));
    for(unsigned n=0;n<2;n++){out->count[n]=sizeof(safe)/sizeof(safe[0]);memcpy(out->rect[n],safe,sizeof(safe));}
}
bool prism_cloud_mask_parse(const uint8_t *p,size_t size,prism_cloud_mask_t *out)
{
    if(!p||!out||size<8||memcmp(p,"PCL1",4)||p[4]>PRISM_CLOUD_RECTS||p[5]>PRISM_CLOUD_RECTS||
       p[6]||p[7]||size!=8u+8u*(p[4]+p[5]))return false;
    prism_cloud_mask_t v={0};size_t at=8;
    for(unsigned n=0;n<2;n++){
        v.count[n]=p[4+n];
        for(unsigned i=0;i<v.count[n];i++,at+=8){
            prism_scene_rect_t r={env_u16(p+at),env_u16(p+at+2),env_u16(p+at+4),env_u16(p+at+6)};
            if(!r.width||!r.height||r.x+r.width>460||r.y+r.height>460)return false;
            for(unsigned j=0;j<i;j++){
                prism_scene_rect_t q=v.rect[n][j];
                if(r.x<q.x+q.width&&q.x<r.x+r.width&&r.y<q.y+q.height&&q.y<r.y+r.height)return false;
            }
            v.rect[n][i]=r;
        }
    }
    *out=v;return true;
}
bool prism_cloud_pixel_mask_valid(const uint8_t *p,size_t n)
{
    return p&&n==PRISM_CLOUD_PIXEL_FILE&&!memcmp(p,"PCL2",4)&&
           env_u16(p+4)==460&&env_u16(p+6)==460;
}
uint8_t prism_cloud_pixel_alpha(const uint8_t *plane,unsigned x,unsigned y)
{
    if(!plane||x>=460u||y>=460u)return 0;
    unsigned i=y*460u+x;
    return (uint8_t)(((plane[i/4u]>>((i%4u)*2u))&3u)*85u);
}
void prism_cloud_mask_tile(uint8_t *dst,const uint8_t *src,unsigned w,unsigned h,
                          const uint8_t *plane,unsigned x,unsigned y)
{
    for(unsigned j=0;j<h;j++)for(unsigned i=0;i<w;i++){
        unsigned k=j*w+i;
        dst[k]=(uint8_t)((unsigned)src[k]*prism_cloud_pixel_alpha(plane,x+i,y+j)/255u);
    }
}
bool prism_cloud_pixel_parse(const uint8_t *p,size_t n,prism_cloud_plane_t out[2])
{
    if(!p||!out||n<8)return false;
    prism_cloud_plane_t v[2]={{0}};
    if(prism_cloud_pixel_mask_valid(p,n)){
        for(unsigned i=0;i<2;i++)v[i]=(prism_cloud_plane_t){p+8+i*PRISM_CLOUD_PIXEL_PLANE,0,0,460,460,115};
    }else{
        if(n<20||memcmp(p,"PCL3",4))return false;
        size_t at=20;
        for(unsigned i=0;i<2;i++){
            const uint8_t *r=p+4+i*8;
            unsigned x=env_u16(r),y=env_u16(r+2),w=env_u16(r+4),h=env_u16(r+6);
            if(!w||!h){if(x||y||w||h)return false;continue;}
            if(x+w>460||y+h>460)return false;
            unsigned stride=(w+3u)/4u;size_t bytes=(size_t)stride*h;
            if(bytes>n-at)return false;
            v[i]=(prism_cloud_plane_t){p+at,x,y,w,h,stride};at+=bytes;
        }
        if(at!=n)return false;
    }
    memcpy(out,v,sizeof(v));return true;
}
uint8_t prism_cloud_plane_alpha(const prism_cloud_plane_t *p,unsigned x,unsigned y)
{
    if(!p||!p->data||x<p->x||y<p->y||x-p->x>=p->w||y-p->y>=p->h)return 0;
    x-=p->x;y-=p->y;
    return (uint8_t)(((p->data[y*p->stride+x/4u]>>((x%4u)*2u))&3u)*85u);
}
void prism_cloud_plane_tile(uint8_t *dst,const uint8_t *src,unsigned w,unsigned h,
                           const prism_cloud_plane_t *p,unsigned x,unsigned y)
{
    /* PCL3: clip once per row, then unpack its 2-bit alpha directly.
     * Multiplication by level/3 is pixel-exact with level*85/255. */
    if(!p||!p->data||x>=460u||y>=460u){memset(dst,0,(size_t)w*h);return;}
    for(unsigned j=0;j<h;j++){
        uint8_t *d=dst+(size_t)j*w;const uint8_t *s=src+(size_t)j*w;
        if(j>=460u-y||y+j<p->y||y+j-p->y>=p->h){
            memset(d,0,w);continue;
        }
        unsigned left=x<p->x?p->x-x:0;
        unsigned right=x<p->x+p->w?p->x+p->w-x:0;
        if(right>w)right=w;
        if(left>=right){memset(d,0,w);continue;}
        memset(d,0,left);memset(d+right,0,w-right);
        const uint8_t *row=p->data+(y+j-p->y)*p->stride;
        for(unsigned i=left;i<right;){
            unsigned px=x+i-p->x;
            uint8_t v=row[px/4u];
            if(!(px%4u)&&right-i>=4u&&(v==0||v==255)){
                if(v)memcpy(d+i,s+i,4);else memset(d+i,0,4);
                i+=4;
            }else{d[i]=(uint8_t)((unsigned)s[i]*((v>>((px%4u)*2u))&3u)/3u);i++;}
        }
    }
}
/* PMO/1 is a separate optional sidecar; never mutates the PAL/PAC/PAD
 * asset identity or allocates a pixel bank. All fields little endian. */
static uint16_t motion_u16(const uint8_t *p) { return (uint16_t)(p[0]|(uint16_t)p[1]<<8); }
static uint32_t motion_u32(const uint8_t *p) { return (uint32_t)motion_u16(p)|((uint32_t)motion_u16(p+2)<<16); }
bool prism_motion_parse(const uint8_t *p,size_t n,prism_motion_scene_t *out)
{
    if(!out)return false;
    memset(out,0,sizeof(*out));out->sprite_kind=255;
    if(!p||n<16||n>PRISM_MOTION_FILE_MAX||memcmp(p,"PMO1",4)||p[4]>PRISM_MOTION_TRACKS||
       (p[5]!=255 && p[5]>=PRISM_ENV_KINDS)||p[6]>96||p[7]>96||
       motion_u32(p+8)>0xffffffu||motion_u32(p+12)>0xffffffu)return false;
    uint8_t count=p[4],kind=p[5],seen[PRISM_MOTION_TARGETS]={0};
    out->strength[0]=p[6];out->strength[1]=p[7];
    out->tint[0]=motion_u32(p+8);out->tint[1]=motion_u32(p+12);
    size_t at=16;
    for(unsigned i=0;i<count;i++){
        if(n-at<4)goto bad;
        prism_motion_track_t *t=&out->tracks[i];
        t->target=p[at];t->periods=p[at+1];t->loop=p[at+2];t->count=p[at+3];at+=4;
        if(t->target>=PRISM_MOTION_TARGETS||!t->periods||t->periods>3||
           (seen[t->target]&t->periods)||t->loop>PRISM_LOOP_PINGPONG||
           t->count<2||t->count>8||n-at<(size_t)t->count*14u)goto bad;
        seen[t->target]|=t->periods;
        for(unsigned k=0;k<t->count;k++,at+=14){
            prism_motion_key_t *v=&t->keys[k];
            v->ms=motion_u32(p+at);v->dx=(int16_t)motion_u16(p+at+4);
            v->dy=(int16_t)motion_u16(p+at+6);v->scale=motion_u16(p+at+8);
            v->angle=(int16_t)motion_u16(p+at+10);v->opacity=p[at+12];v->easing=p[at+13];
            if((k?v->ms<=t->keys[k-1].ms:v->ms!=0)||v->ms>600000||
               v->dx< -128||v->dx>128||v->dy< -128||v->dy>128||
               v->scale<500||v->scale>1500||v->angle< -450||v->angle>450||
               v->easing>PRISM_EASE_STEP)goto bad;
            if(t->target==0){
                /* Overscan leaves no uncovered screen edge; no full-screen rotation. */
                if(v->scale<1000||v->scale>1100||v->angle||v->opacity!=255)goto bad;
                /* LVGL scale is quantized down to 1/256, allow two-pixel guard. */
                int32_t room=(int32_t)(460u*((uint32_t)v->scale*256u/1000u-256u)/512u);
                if(room>2)room-=2;else room=0;
                if(v->dx< -room||v->dx>room||v->dy< -room||v->dy>room)goto bad;
            }else if(t->target>=3&&t->target<=10){
                if(v->scale!=1000||v->angle||v->dx< -24||v->dx>24||v->dy< -24||v->dy>24)goto bad;
            }
        }
        if(t->keys[t->count-1].ms<200||t->keys[t->count-1].easing)goto bad;
    }
    if(n-at!=(kind==255?0u:PRISM_MOTION_SPRITE_BYTES)+16u)goto bad;
    if(kind!=255){memcpy(out->sprite,p+at,PRISM_MOTION_SPRITE_BYTES);at+=PRISM_MOTION_SPRITE_BYTES;}
    for(unsigned i=0;i<2;i++){
        uint16_t *r=out->overlay[i];
        for(unsigned j=0;j<4;j++)r[j]=motion_u16(p+at+i*8u+j*2u);
        if(!r[2]&&!r[3]){if(r[0]||r[1])goto bad;}
        else if(!r[2]||!r[3]||r[2]>128||r[3]>128||r[0]+r[2]>460||r[1]+r[3]>460)goto bad;
    }
    out->sprite_kind=kind;out->count=count;return true;
bad:
    memset(out,0,sizeof(*out));out->sprite_kind=255;return false;
}
bool prism_motion_sample(const prism_motion_scene_t *s,unsigned target,bool night,uint32_t elapsed,prism_motion_value_t *out)
{
    if(!out)return false;
    *out=(prism_motion_value_t){0,0,1000,0,255};
    if(!s||target>=PRISM_MOTION_TARGETS||s->count>PRISM_MOTION_TRACKS)return false;
    const prism_motion_track_t *t=NULL;
    for(unsigned i=0;i<s->count;i++)if(s->tracks[i].target==target&&(s->tracks[i].periods&(night?2u:1u))){t=&s->tracks[i];break;}
    if(!t)return false;
    if(t->count<2u||t->count>8u)return false;
    uint32_t end=t->keys[t->count-1].ms;
    if(!end)return false;
    uint32_t time=elapsed%end;
    if(t->loop==PRISM_LOOP_ONCE)time=elapsed<end?elapsed:end;
    else if(t->loop==PRISM_LOOP_PINGPONG&&(elapsed/end)&1u)time=end-time;
    unsigned i=1;while(i<t->count-1u&&time>=t->keys[i].ms)i++;
    const prism_motion_key_t *a=&t->keys[i-1],*b=&t->keys[i];
    if(b->ms<=a->ms||time<a->ms)return false;
    uint32_t dt=time-a->ms,d=b->ms-a->ms;
    if(a->easing!=PRISM_EASE_LINEAR){
        uint32_t q=(uint32_t)((uint64_t)dt*65536u/d),inv=65536u-q;
        switch(a->easing){
        case PRISM_EASE_IN:q=(uint32_t)((uint64_t)q*q/65536u);break;
        case PRISM_EASE_OUT:q=65536u-(uint32_t)((uint64_t)inv*inv/65536u);break;
        case PRISM_EASE_IN_OUT:q=q<=32768u?(uint32_t)(2ull*q*q/65536u):65536u-(uint32_t)(2ull*inv*inv/65536u);break;
        case PRISM_EASE_STEP:q=dt==d?65536u:0u;break;
        default:return false;
        }
        dt=q;d=65536u;
    }
    out->dx=(int16_t)interpolate(a->dx,b->dx,dt,d);out->dy=(int16_t)interpolate(a->dy,b->dy,dt,d);
    out->scale=(uint16_t)interpolate(a->scale,b->scale,dt,d);out->angle=(int16_t)interpolate(a->angle,b->angle,dt,d);
    out->opacity=(uint8_t)interpolate(a->opacity,b->opacity,dt,d);
    /* Quantization and asymmetric interpolation of scale/offset at intermediate
     * keys must not expose an edge either. */
    if(target==0){
        int room=(int)(460u*((uint32_t)out->scale*256u/1000u-256u)/512u);room=room>2?room-2:0;
        if(out->dx>room)out->dx=(int16_t)room;
        if(out->dx< -room)out->dx=(int16_t)-room;
        if(out->dy>room)out->dy=(int16_t)room;
        if(out->dy< -room)out->dy=(int16_t)-room;
    }
    return true;
}
