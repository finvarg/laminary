#ifndef NATIVE_HW_H
#define NATIVE_HW_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#define MMIO(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define TIMER MMIO(0x3f003004u)
static inline void sync_hw(void){__asm__ volatile("dsb sy" ::: "memory");}
static inline void sleep_us(uint32_t n){uint32_t t=TIMER;while((uint32_t)(TIMER-t)<n){}}
static inline uint16_t le16(const uint8_t *p){return (uint16_t)p[0]|((uint16_t)p[1]<<8);}
static inline uint32_t le32(const uint8_t *p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static inline uint16_t be16(const uint8_t *p){return ((uint16_t)p[0]<<8)|p[1];}
static inline uint32_t be32(const uint8_t *p){return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
static inline void put_le16(uint8_t *p,uint16_t v){p[0]=v;p[1]=v>>8;}
static inline void put_le32(uint8_t *p,uint32_t v){for(unsigned n=0;n<4;n++)p[n]=v>>(8*n);}
static inline void put_be16(uint8_t *p,uint16_t v){p[0]=v>>8;p[1]=v;}
static inline void put_be32(uint8_t *p,uint32_t v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static inline void copy_bytes(uint8_t *d,const uint8_t *s,size_t n){while(n--)*d++=*s++;}
static inline void cache_prepare(void *p,size_t n){
 uintptr_t a=(uintptr_t)p&~(uintptr_t)63u,end=(uintptr_t)p+n;
 for(;a<end;a+=64)__asm__ volatile("dc civac, %0"::"r"(a):"memory");
 sync_hw();
}
static inline void cache_receive(void *p,size_t n){
 sync_hw();uintptr_t a=(uintptr_t)p&~(uintptr_t)63u,end=(uintptr_t)p+n;
 for(;a<end;a+=64)__asm__ volatile("dc ivac, %0"::"r"(a):"memory");
 sync_hw();
}
bool firmware_property(uint32_t tag,uint32_t request_len,uint32_t len,uint32_t *a,uint32_t *b);
void stage_led(bool on);
void stage_failure(unsigned stage) __attribute__((noreturn));
#endif
