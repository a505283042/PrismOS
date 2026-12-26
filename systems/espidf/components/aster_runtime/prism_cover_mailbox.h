/* SPDX-License-Identifier: MIT */
#ifndef PRISM_COVER_MAILBOX_H
#define PRISM_COVER_MAILBOX_H
#include <stdbool.h>
#include <stdatomic.h>
/* API owner serializes start/poll/cancel. Worker owns pixels until DONE.
 * CANCELLED is not IDLE: only the worker releases a cancelled job. */
enum { PR_COVER_IDLE, PR_COVER_RUNNING, PR_COVER_CANCELLED, PR_COVER_DONE };
static inline bool prism_cover_publish(atomic_int *state)
{
    int expected=PR_COVER_RUNNING;
    return atomic_compare_exchange_strong(state,&expected,PR_COVER_DONE);
}
static inline int prism_cover_cancel(atomic_int *state)
{
    int expected=PR_COVER_RUNNING;
    if (atomic_compare_exchange_strong(state,&expected,PR_COVER_CANCELLED))
        return PR_COVER_CANCELLED;
    return expected; /* DONE is now exclusively owned by the API caller */
}
#endif
