#ifndef W5500_H
#define W5500_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
/* Bus callback holds CS asserted over header and payload. */
typedef bool (*wiz_transfer)(void *,uint16_t,uint8_t,bool,uint8_t *,size_t);
typedef struct { wiz_transfer transfer; void *context; unsigned socket; } wiz;
int wiz_udp_receive(wiz *w,uint8_t *out,size_t capacity);
int wiz_tcp_receive(wiz *w,uint8_t *out,size_t length);
#endif
