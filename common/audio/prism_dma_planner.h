/* SPDX-License-Identifier: MIT */
#ifndef PRISM_DMA_PLANNER_H
#define PRISM_DMA_PLANNER_H
#include <stdint.h>
#ifdef ASTER_S31_DMA_PLANNER
/* Phase strings must have static lifetime; never pass a guest/path pointer.
 * Task context only, only around resource lifecycle operations, never from
 * PCM write/decode loops or ISRs. Session is a native media-session hint. */
void prism_dma_planner_point(const char *phase, int result, uint32_t value);
void prism_dma_planner_session(uint32_t session);
int prism_dma_planner_command(int argc, char **argv);
#define PRISM_DMA_POINT(phase, result, value) prism_dma_planner_point(phase, result, value)
#define PRISM_DMA_SESSION(session) prism_dma_planner_session(session)
#else
#define PRISM_DMA_POINT(phase, result, value) ((void)0)
#define PRISM_DMA_SESSION(session) ((void)0)
#endif
#endif
