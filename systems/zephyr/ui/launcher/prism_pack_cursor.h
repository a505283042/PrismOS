/* SPDX-License-Identifier: MIT */
#ifndef PRISM_PACK_CURSOR_H
#define PRISM_PACK_CURSOR_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One cursor per exclusively owned open file handle. Never infer physical
 * position from frame number, presentation, request completion or cancellation.
 * A successful short read advances by the actual byte count, not the request.
 * After uncertain I/O, only a successful absolute seek restores validity. */
typedef struct {
    uint32_t next;
    bool valid;
} prism_pack_cursor_t;

static inline bool prism_pack_cursor_matches(const prism_pack_cursor_t *c,uint32_t offset){
    return c->valid&&c->next==offset;
}
static inline bool prism_pack_cursor_invalidate(prism_pack_cursor_t *c){
    bool was_valid=c->valid;
    c->valid=false;
    return was_valid;
}
static inline void prism_pack_cursor_position(prism_pack_cursor_t *c,uint32_t offset){
    c->next=offset;c->valid=true;
}
/* Returns true only for a valid cursor becoming invalid. The caller still
 * handles read success/failure separately, including zero-byte EOF. */
static inline bool prism_pack_cursor_read_result(prism_pack_cursor_t *c,
                                                 size_t requested,int got,uint32_t file_size){
    if(!c->valid)return false;
    if(got<=0||(size_t)got>requested||c->next>file_size||
       (uint32_t)got>file_size-c->next)
        return prism_pack_cursor_invalidate(c);
    c->next+=(uint32_t)got;
    return false;
}
#endif
