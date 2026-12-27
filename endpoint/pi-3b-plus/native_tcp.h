#ifndef NATIVE_TCP_H
#define NATIVE_TCP_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef bool (*tcp_send_fn)(const uint8_t mac[6],uint32_t ip,const uint8_t *segment,unsigned length);
typedef unsigned (*tcp_snapshot_fn)(char *result,unsigned capacity);
typedef bool (*tcp_action_fn)(unsigned action,unsigned value);
void tcp_init(tcp_send_fn send,tcp_snapshot_fn snap,tcp_action_fn action);
void tcp_receive(const uint8_t mac[6],uint32_t source,const uint8_t *segment,unsigned length,uint32_t now);
void tcp_poll(uint32_t now);
void tcp_abort_all(void);
#endif
