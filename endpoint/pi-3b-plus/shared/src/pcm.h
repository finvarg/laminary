#ifndef ENDPOINT_PCM_H
#define ENDPOINT_PCM_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#define PCM_CAPACITY 16384u
#define SCREAM_MAX 1157u
#define PCM_HTTP_MAX 4080u
typedef struct { uint32_t rate; uint8_t bits, channels; uint16_t mask; } pcm_format;
typedef struct { uint32_t left,right; } pcm_frame;
typedef struct {
    pcm_frame frames[PCM_CAPACITY];
    _Alignas(64) uint32_t write_index; /* Producer publishes completed frames. */
    _Alignas(64) uint32_t read_index;  /* Consumer releases the frames it has copied. */
    pcm_format format;
    bool configured;
    uint64_t received, emitted, rejected, overflow, underrun, format_changes;
} pcm_queue;
typedef enum { PCM_OK, PCM_INVALID, PCM_FULL, PCM_FORMAT_CHANGE } pcm_result;
pcm_result pcm_ingest(pcm_queue *q,const uint8_t *packet,size_t size);
pcm_result pcm_ingest_http(pcm_queue *q,pcm_format format,const uint8_t *samples,size_t size);
size_t pcm_take(pcm_queue *q,pcm_frame *out,size_t count);
size_t pcm_count(const pcm_queue *q);
uint32_t pcm_write_position(const pcm_queue *q);
void pcm_discard_to(pcm_queue *q,uint32_t write_position);
void pcm_reset_format(pcm_queue *q); /* Only for a single owner or a stopped stream. */
#endif
