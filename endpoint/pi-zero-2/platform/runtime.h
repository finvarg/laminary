#ifndef ENDPOINT_RUNTIME_H
#define ENDPOINT_RUNTIME_H
#include "config.h"
#include "pcm.h"
#include "upnp.h"

#ifdef ENDPOINT_PI3_NATIVE
enum { CORE_AUDIO=1, CORE_WEB=2, CORE_NETWORK=0 };
bool endpoint_lan_transfer(void *,uint16_t,uint8_t,bool,uint8_t *,size_t);
void endpoint_lan_yield(void);
#else
enum { CORE_AUDIO=0, CORE_WEB=2, CORE_NETWORK=3 };
#endif
enum endpoint_action { HTTP_NONE, HTTP_CONFIG, HTTP_SAVE_IP, HTTP_APPLY_IP, HTTP_RESET, HTTP_OUTPUT_OFF, HTTP_OUTPUT_ON, HTTP_UPNP_ON, HTTP_UPNP_OFF };
enum stream_end { STREAM_OPEN, STREAM_IDLE_TIMEOUT, STREAM_FORMAT_CHANGE, STREAM_TCP_CLOSED, STREAM_UPNP_STOP, STREAM_UPNP_EOF, STREAM_UPNP_TIMEOUT, STREAM_UPNP_ERROR, STREAM_UPNP_URI_REPLACED, STREAM_UPNP_SEEK };

static inline uint32_t shared_load(const uint32_t *p){return __atomic_load_n(p,__ATOMIC_ACQUIRE);}
static inline void shared_store(uint32_t *p,uint32_t v){__atomic_store_n(p,v,__ATOMIC_RELEASE);}
static inline void notify_cores(void){__asm__ volatile("dsb sy; sev" ::: "memory");}
static inline void wait_event(void){__asm__ volatile("wfe" ::: "memory");}

extern pcm_queue audio_queue;
extern uint32_t core_ready[4],core_fault[4];
extern volatile uint32_t core_stage[4];
extern uint32_t web_streaming,web_disabled,web_tick;
extern uint32_t audio_reset_generation, audio_paused;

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

typedef struct {
 endpoint_config config;
 pcm_format format;
 audio_metrics audio;
 bool streaming, output_enabled, phy_ok, upnp_mode;
 uint8_t phy;
 uint32_t core_mask, packets, errors, overruns, count;
 uint32_t ip_storage_error, storage_kind, storage_phase, storage_command, storage_irq;
 uint32_t stream_span_us, stream_max_gap_us;
 uint32_t stream_last_packet_tick_us;
 enum stream_end stream_end_reason;
 upnp_diagnostics upnp;
 uint64_t pcm_frames, stream_frames;
 uint32_t probe_run, probe_expected, probe_unique, probe_highest;
 uint32_t probe_out_of_order, probe_duplicates;
 uint32_t spi_audio_reads, spi_max_read_us, spi_dma_reads, spi_dma_fallbacks, spi_reverts;
 uint32_t spi_dma_tx_cs, spi_dma_rx_cs, spi_dma_spi_cs;
 uint64_t spi_audio_read_bytes, spi_audio_read_us;
} endpoint_status;

extern audio_stream pending_stream;
extern uint32_t stream_generation,stream_ack;

void audio_read_metrics(audio_metrics *out);
void network_main(void);
void web_main(void);
bool network_web_transfer(void *context,uint16_t address,uint8_t block,bool write,uint8_t *buffer,size_t size);
bool network_web_snapshot(endpoint_status *out);
bool network_web_apply(enum endpoint_action action,const endpoint_config *config);
void endpoint_exception(unsigned core) __attribute__((noreturn));
void endpoint_core_failed(unsigned core,unsigned stage) __attribute__((noreturn));
#endif
