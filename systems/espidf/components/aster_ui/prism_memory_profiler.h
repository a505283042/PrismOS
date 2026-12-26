/* SPDX-License-Identifier: MIT */
#pragma once

/* Existing console task only; never call from the UI worker or ISR. */
int prism_memory_profiler_command(int argc, char **argv);
