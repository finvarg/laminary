#ifndef PI3_DIRECT_RUNTIME_H
#define PI3_DIRECT_RUNTIME_H
#include "pcm.h"
enum { CORE_NETWORK=0, CORE_AUDIO=1, CORE_WEB=2 };
static inline uint32_t shared_load(const uint32_t *p){return __atomic_load_n(p,__ATOMIC_ACQUIRE);}
static inline void shared_store(uint32_t *p,uint32_t v){__atomic_store_n(p,v,__ATOMIC_RELEASE);}
static inline void notify_cores(void){__asm__ volatile("dsb sy; sev" ::: "memory");}
static inline void wait_event(void){__asm__ volatile("wfe" ::: "memory");}

extern pcm_queue audio_queue;
extern uint32_t core_ready[4],core_fault[4];
extern volatile uint32_t core_stage[4];
extern uint32_t web_streaming,web_disabled,web_tick;
extern uint32_t audio_reset_generation, audio_paused, audio_eof;

typedef struct {
 uint32_t rate, block, prebuffer, discard_to;
 bool active, output, pause_supported;
} audio_stream;

typedef struct {
 uint32_t playing, underruns, errors, empty_queue_deadlines, late_refills;
 uint32_t starts, submissions, last_pcm_error, last_dma_error;
 uint32_t queue_samples, queue_first_frames, queue_last_frames, queue_min_frames, queue_max_frames;
 uint32_t queue_sample_span_ms, dma_wraps_observed, dma_poll_gaps_ge_lap, dma_max_poll_gap_us;
 uint32_t last_underrun_tick_us;
} audio_metrics;

extern audio_stream pending_stream;
extern uint32_t stream_generation,stream_ack;
void audio_read_metrics(audio_metrics *out);
void endpoint_exception(unsigned core) __attribute__((noreturn));
void endpoint_core_failed(unsigned core,unsigned stage) __attribute__((noreturn));
#endif
