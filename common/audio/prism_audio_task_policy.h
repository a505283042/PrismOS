/* SPDX-License-Identifier: MIT */
#ifndef PRISM_AUDIO_TASK_POLICY_H
#define PRISM_AUDIO_TASK_POLICY_H
#include "aster_audio_decoder.h"
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
/* FAT music mount only. No flash/VFS backends or traversal; not a security
 * sandbox, just a conservative eligibility gate for the stack experiment. */
static inline bool prism_pcm_stack_eligible(const char *path, unsigned codec, unsigned rate)
{
    if (!path || codec != ASTER_AUDIO_CODEC_FLAC || (rate != 88200 && rate != 96000))
        return false;
    const char *p;
    if (!strncmp(path, "/SD:/music/", 11)) p = path + 11;
    else if (!strncmp(path, "/SD/music/", 10)) p = path + 10;
    else return false;
    while (*p) {
        const char *end = p;
        while (*end && *end != '/') {
            if (*end == '\\' || *end == ':') return false;
            ++end;
        }
        size_t len = (size_t)(end-p);
        if (!len || (len == 1 && p[0] == '.') ||
            (len == 2 && p[0] == '.' && p[1] == '.')) return false;
        if (!*end) return true;
        p = end + 1;
    }
    return false;
}
#endif
