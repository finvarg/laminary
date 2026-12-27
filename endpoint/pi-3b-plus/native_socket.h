#ifndef NATIVE_SOCKET_H
#define NATIVE_SOCKET_H
#include "native_tcp.h"
enum { NS_MEDIA_A,NS_MEDIA_B,NS_EVENTS,NS_CONTROL,NS_COUNT };
enum ns_state { NS_CLOSED,NS_LISTEN,NS_CONNECTING,NS_ESTABLISHED,NS_PEER_CLOSED,NS_CLOSING };
typedef bool (*ns_arp_fn)(uint32_t);
void ns_init(tcp_send_fn,ns_arp_fn);
bool ns_connect(unsigned id,uint32_t ip,unsigned port);
bool ns_listen(unsigned id,unsigned port);
void ns_close(unsigned id);
bool ns_shutdown(unsigned id);
enum ns_state ns_state(unsigned id);
unsigned ns_available(unsigned id);
bool ns_read(unsigned id,uint8_t *data,unsigned len);
bool ns_send(unsigned id,const char *data,unsigned len);
bool ns_sending(unsigned id);
uint32_t ns_peer(unsigned id);
void ns_receive(const uint8_t mac[6],uint32_t ip,const uint8_t *p,unsigned n,uint32_t now);
void ns_arp(const uint8_t mac[6],uint32_t ip);
void ns_poll(uint32_t now);
extern uint32_t ns_rx_bytes,ns_retransmissions;
#endif
