/* SPDX-License-Identifier: MIT */
#pragma once

/* Existing console task only; never call from the UI worker or ISR. */
int prism_memory_profiler_command(int argc, char **argv);

/* APP/UI owner only. The console may set the atomic opt-in for future
 * cycles; a cycle latches the flag so it cannot be truncated by toggling. */
void prism_app_memory_begin(void);
void prism_app_memory_trace(const char *phase);
void prism_app_memory_result(int result);
void prism_app_memory_remounted(void);
