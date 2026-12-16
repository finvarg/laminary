#ifndef ENDPOINT_HTTP_H
#define ENDPOINT_HTTP_H
#include "w5500.h"
#include "pcm.h"
#include "config.h"
bool http_init(wiz_transfer transfer);
void http_poll(const pcm_queue *q,bool playing,uint32_t packets,uint32_t errors,endpoint_config *cfg, bool *reset,uint32_t now_us);
#endif
