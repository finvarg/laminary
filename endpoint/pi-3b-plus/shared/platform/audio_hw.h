#ifndef AUDIO_HW_H
#define AUDIO_HW_H
#include <stdint.h>
#include <stdbool.h>
#include "pcm.h"
typedef struct {
 uint32_t wraps_observed, poll_gaps_ge_lap, max_poll_gap_us;
} audio_dma_diagnostics;
static inline unsigned audio_periods(uint32_t rate){return rate>=176400u?3u:2u;}
bool audio_start(uint32_t rate, pcm_queue *q, unsigned frames);
void audio_stop(void);
bool audio_fault(void);
/* Return 1 after refilling, 0 while waiting, or -1 before stale data can repeat. */
int audio_refill(pcm_queue *q,uint32_t now,bool silence,audio_dma_diagnostics *diagnostics);
#endif
