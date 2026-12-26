/* SPDX-License-Identifier: MIT */
#ifndef PRISM_THEME_LAYOUT_H
#define PRISM_THEME_LAYOUT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Development-only schema 1: one bounded page, literal UTF-8 strings,
 * no resource paths, scripting, arbitrary actions or executable data. */
#define PRISM_LAYOUT_MAX_BYTES 4096u
#define PRISM_LAYOUT_MAX_NODES 4u
#define PRISM_LAYOUT_TEXT_BYTES 64u
#define PRISM_LAYOUT_FILE "/SD:/aster/themes/prism.preview/desktop/layout.json"
#define PRISM_LAYOUT_THEME_ID "prism.preview"

typedef enum {
    PRISM_NODE_TITLE, PRISM_NODE_CLOCK, PRISM_NODE_APPS, PRISM_NODE_FLUX
} prism_layout_kind_t;

typedef struct {
    prism_layout_kind_t kind;
    char text[PRISM_LAYOUT_TEXT_BYTES];
} prism_layout_node_t;

typedef struct {
    uint32_t bg, fg, surface, accent;
    unsigned count;
    prism_layout_node_t nodes[PRISM_LAYOUT_MAX_NODES];
} prism_layout_t;

/* Parse exactly len bytes, never read past it. On failure leave out unchanged.
 * A successful result owns its strings and contains no input pointers. */
bool prism_layout_parse(const void *bytes, size_t len, prism_layout_t *out);
#endif
