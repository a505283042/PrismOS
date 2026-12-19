/* SPDX-License-Identifier: MIT */
#include "prism_theme_layout.h"
#include <string.h>

typedef struct {
    const unsigned char *p, *end;
} reader_t;

static void space(reader_t *r)
{
    while (r->p < r->end && (*r->p == ' ' || *r->p == '\t' ||
           *r->p == '\r' || *r->p == '\n'))
        ++r->p;
}

static bool take(reader_t *r, unsigned char c)
{
    space(r);
    if (r->p == r->end || *r->p != c)
        return false;
    ++r->p;
    return true;
}

/* Reject overlong, surrogate, out-of-range and truncated UTF-8. No JSON
 * escapes are accepted in this deliberately restricted development grammar. */
static bool utf8(const unsigned char *p, size_t n)
{
    for (size_t i = 0; i < n;) {
        unsigned c = p[i++];
        if (c < 0x80) {
            if (c < 0x20 || c == 0x7f)
                return false;
            continue;
        }
        unsigned count, cp, min;
        if (c >= 0xc2 && c <= 0xdf) {
            count = 1; cp = c & 31; min = 0x80;
        } else if (c >= 0xe0 && c <= 0xef) {
            count = 2; cp = c & 15; min = 0x800;
        } else if (c >= 0xf0 && c <= 0xf4) {
            count = 3; cp = c & 7; min = 0x10000;
        } else {
            return false;
        }
        if (count > n - i)
            return false;
        while (count--) {
            c = p[i++];
            if ((c & 0xc0) != 0x80)
                return false;
            cp = (cp << 6) | (c & 63);
        }
        if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
            return false;
    }
    return true;
}

static bool string(reader_t *r, char *out, size_t cap)
{
    if (!take(r, '"'))
        return false;
    const unsigned char *start = r->p;
    while (r->p < r->end && *r->p != '"') {
        if (*r->p == '\\' || *r->p < 0x20 || (size_t)(r->p - start) >= cap - 1)
            return false;
        ++r->p;
    }
    if (r->p == r->end)
        return false;
    size_t n = (size_t)(r->p - start);
    if (!utf8(start, n))
        return false;
    memcpy(out, start, n);
    out[n] = 0;
    ++r->p;
    return true;
}

static bool named(reader_t *r, const char *expected)
{
    char value[PRISM_LAYOUT_TEXT_BYTES];
    return string(r, value, sizeof(value)) && !strcmp(value, expected);
}

static bool color(reader_t *r, uint32_t *out)
{
    char value[8];
    if (!string(r, value, sizeof(value)) || value[0] != '#' || strlen(value) != 7)
        return false;
    uint32_t rgb = 0;
    for (unsigned i = 1; i <= 6; ++i) {
        unsigned char c = (unsigned char)value[i];
        unsigned digit;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10u;
        else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10u;
        else return false;
        rgb = (rgb << 4) | digit;
    }
    *out = rgb;
    return true;
}

static bool mark(unsigned *seen, unsigned bit)
{
    if (*seen & bit)
        return false;
    *seen |= bit;
    return true;
}

static bool palette(reader_t *r, prism_layout_t *layout)
{
    unsigned seen = 0;
    if (!take(r, '{')) return false;
    do {
        char key[16];
        if (!string(r, key, sizeof(key)) || !take(r, ':')) return false;
        unsigned bit = 0;
        uint32_t *dest = NULL;
        if (!strcmp(key, "bg")) { bit = 1; dest = &layout->bg; }
        else if (!strcmp(key, "fg")) { bit = 2; dest = &layout->fg; }
        else if (!strcmp(key, "surface")) { bit = 4; dest = &layout->surface; }
        else if (!strcmp(key, "accent")) { bit = 8; dest = &layout->accent; }
        if (!dest || !mark(&seen, bit) || !color(r, dest)) return false;
        if (take(r, '}')) return seen == 15;
    } while (take(r, ','));
    return false;
}

static bool node(reader_t *r, prism_layout_node_t *out)
{
    enum { TYPE = 1, ROLE = 2, BIND = 4, LABEL = 8, ACTION = 16, ITEM_ACTION = 32 };
    char type[16] = "", role[32] = "", bind[32] = "", action[32] = "", item[32] = "";
    unsigned seen = 0;
    if (!take(r, '{')) return false;
    do {
        char key[16];
        if (!string(r, key, sizeof(key)) || !take(r, ':')) return false;
        char *dest = NULL;
        size_t cap = 0;
        unsigned bit = 0;
        if (!strcmp(key, "type")) { dest = type; cap = sizeof(type); bit = TYPE; }
        else if (!strcmp(key, "role")) { dest = role; cap = sizeof(role); bit = ROLE; }
        else if (!strcmp(key, "bind")) { dest = bind; cap = sizeof(bind); bit = BIND; }
        else if (!strcmp(key, "label")) { dest = out->text; cap = sizeof(out->text); bit = LABEL; }
        else if (!strcmp(key, "action")) { dest = action; cap = sizeof(action); bit = ACTION; }
        else if (!strcmp(key, "item_action")) { dest = item; cap = sizeof(item); bit = ITEM_ACTION; }
        if (!dest || !mark(&seen, bit) || !string(r, dest, cap)) return false;
        if (take(r, '}')) {
            if (seen == (TYPE | ROLE | LABEL) && !strcmp(type, "text") &&
                !strcmp(role, "text.caption") && out->text[0])
                out->kind = PRISM_NODE_TITLE;
            else if (seen == (TYPE | ROLE | BIND) && !strcmp(type, "text") &&
                     !strcmp(role, "text.title") && !strcmp(bind, "system.clock"))
                out->kind = PRISM_NODE_CLOCK;
            else if (seen == (TYPE | ROLE | BIND | ITEM_ACTION) && !strcmp(type, "list") &&
                     !strcmp(role, "list.item") && !strcmp(bind, "desktop.apps") &&
                     !strcmp(item, "app.launch"))
                out->kind = PRISM_NODE_APPS;
            else if (seen == (TYPE | ROLE | LABEL | ACTION) && !strcmp(type, "button") &&
                     !strcmp(role, "button.secondary") && !strcmp(action, "theme.flux") &&
                     out->text[0])
                out->kind = PRISM_NODE_FLUX;
            else return false;
            return true;
        }
    } while (take(r, ','));
    return false;
}

static bool children(reader_t *r, prism_layout_t *layout)
{
    unsigned seen = 0;
    if (!take(r, '[')) return false;
    do {
        if (layout->count >= PRISM_LAYOUT_MAX_NODES ||
            !node(r, &layout->nodes[layout->count]))
            return false;
        if (!mark(&seen, 1u << layout->nodes[layout->count++].kind))
            return false;
        if (take(r, ']'))
            return (seen & 14u) == 14u; /* clock, apps, rescue are mandatory */
    } while (take(r, ','));
    return false;
}

static bool column(reader_t *r, prism_layout_t *layout)
{
    unsigned seen = 0;
    if (!take(r, '{')) return false;
    do {
        char key[16];
        if (!string(r, key, sizeof(key)) || !take(r, ':')) return false;
        if (!strcmp(key, "type")) {
            if (!mark(&seen, 1) || !named(r, "column")) return false;
        } else if (!strcmp(key, "role")) {
            if (!mark(&seen, 2) || !named(r, "surface.background")) return false;
        } else if (!strcmp(key, "children")) {
            if (!mark(&seen, 4) || !children(r, layout)) return false;
        } else return false;
        if (take(r, '}')) return seen == 7;
    } while (take(r, ','));
    return false;
}

bool prism_layout_parse(const void *bytes, size_t len, prism_layout_t *out)
{
    if (!bytes || !out || !len || len > PRISM_LAYOUT_MAX_BYTES)
        return false;
    reader_t r = {.p = bytes, .end = (const unsigned char *)bytes + len};
    prism_layout_t parsed = {0};
    unsigned seen = 0;
    if (!take(&r, '{')) return false;
    do {
        char key[16];
        if (!string(&r, key, sizeof(key)) || !take(&r, ':')) return false;
        if (!strcmp(key, "schema")) {
            if (!mark(&seen, 1) || !take(&r, '1')) return false;
        } else if (!strcmp(key, "page")) {
            if (!mark(&seen, 2) || !named(&r, "home")) return false;
        } else if (!strcmp(key, "palette")) {
            if (!mark(&seen, 4) || !palette(&r, &parsed)) return false;
        } else if (!strcmp(key, "layout")) {
            if (!mark(&seen, 8) || !column(&r, &parsed)) return false;
        } else return false;
        if (take(&r, '}')) {
            space(&r);
            if (seen != 15 || r.p != r.end) return false;
            *out = parsed;
            return true;
        }
    } while (take(&r, ','));
    return false;
}
