#ifndef NATIVE_UPNP_H
#define NATIVE_UPNP_H
#include "native_socket.h"
#include "pcm.h"

enum { UPNP_ERROR=-1, UPNP_STOP=-2, UPNP_EOF=-3, UPNP_TIMEOUT=-4, UPNP_URI_REPLACED=-5, UPNP_SEEK=-6 };

#define UPNP_POSITION_PEERS 3u
typedef struct {
 uint32_t ip, requests, acks, tick, seconds;
} upnp_position_peer;
typedef struct {
 const char *failure, *next_wav_failure, *next_state_at_eof;
 uint32_t gapless_transitions, next_wav_ready, next_uri_requests, next_uri_accepted;
 uint32_t next_uri_tick, next_prefetch_tick, next_ready_tick, eof_tick;
 uint32_t http_status, signature, wav_format, socket_state;
 uint32_t http_redirects,http_redirect_status,wav_size_adjusted,data_bytes;
 uint32_t wav_rate, wav_channels, wav_bits, wav_align, wav_chunk, wav_chunk_size;
 uint64_t tcp_empty_us, tcp_batch_wait_us, pcm_backpressure_us;
 uint64_t poll_us, control_us, media_reg_us, media_read_us, pcm_ingest_us;
 uint32_t soap_requests, position_requests, position_acks, position_seconds;
 uint32_t control_faults, control_timeouts, event_requests, notify_sent, notify_ok, notify_errors;
 uint32_t set_uri_tick, play_tick, stop_tick, position_tick, stream_end_tick;
 char last_rejected_action[48];
 upnp_position_peer position_peers[UPNP_POSITION_PEERS];
 uint32_t media_ip, media_port;
} upnp_diagnostics;
void upnp_get_diagnostics(upnp_diagnostics *out);

#define UPNP_PORT 49152u
#define CONTROL_PORT UPNP_PORT
#define SSDP_IP 0xeffffffau
typedef bool (*upnp_udp_fn)(const uint8_t *,uint32_t,unsigned,unsigned,const char *,unsigned);
void upnp_init(tcp_send_fn,upnp_udp_fn,ns_arp_fn);
void upnp_enable(bool);
bool upnp_enabled(void);
bool upnp_active(void);
bool upnp_boundary_draining(void);
unsigned upnp_get_state(void);
void upnp_arp(const uint8_t [6],uint32_t);
void upnp_tcp(const uint8_t [6],uint32_t,const uint8_t *,unsigned,uint32_t);
void upnp_ssdp(const uint8_t [6],uint32_t,unsigned,const uint8_t *,unsigned);
void upnp_disable(void);
void upnp_record_ingest(uint32_t elapsed);
int upnp_poll(uint32_t now, uint8_t *packet, size_t capacity, pcm_format *format);
#endif
