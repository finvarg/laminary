#ifndef LAMINARY_BOOTTRACE_H
#define LAMINARY_BOOTTRACE_H
#include <stdint.h>
void boottrace_start(void);
void boottrace_note(const char *msg,uint32_t a,uint32_t b);
void boottrace_finish(void);
void boottrace_checkpoint(const char *msg,uint32_t a,uint32_t b);
void boottrace_runtime(uint32_t rx,uint32_t zero,uint32_t eth,uint32_t tx,uint32_t rxerr,uint32_t txerr,uint32_t irq,uint32_t size,uint32_t hcchar,uint32_t phy,uint32_t arp_req,uint32_t arp_resp,uint32_t tx_complete);
#endif
