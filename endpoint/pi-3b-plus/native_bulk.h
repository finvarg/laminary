#ifndef NATIVE_BULK_H
#define NATIVE_BULK_H
#include "hw.h"
/* Explicit aligned transfers: Cortex-A53 runs without MMU/data cache.
 * Fixed-size builtin copies are alias-safe and compile to natural loads/stores. */
static inline uint32_t bulk_load32(const uint8_t *p){uint32_t w;__builtin_memcpy(&w,__builtin_assume_aligned(p,4),4);return w;}
static inline void bulk_store32(uint8_t *p,uint32_t w){__builtin_memcpy(__builtin_assume_aligned(p,4),&w,4);}
static inline void bulk_copy(uint8_t *d,const uint8_t *s,unsigned n){
 while(n&&((uintptr_t)d&3u)){*d++=*s++;n--;}
 if(!((uintptr_t)s&3u)){
  while(n>=16){uint32_t a=bulk_load32(s),b=bulk_load32(s+4),c=bulk_load32(s+8),e=bulk_load32(s+12);
   bulk_store32(d,a);bulk_store32(d+4,b);bulk_store32(d+8,c);bulk_store32(d+12,e);s+=16;d+=16;n-=16;}
  while(n>=4){bulk_store32(d,bulk_load32(s));s+=4;d+=4;n-=4;}
 }else if(n>=4){
  /* Consume one full word before reading from a rounded-down address.
   * Never access bytes outside the supplied input, including at the tail. */
  bulk_store32(d,le32(s));s+=4;d+=4;n-=4;
  if(n>=8){unsigned mis=(uintptr_t)s&3u,shift=mis*8u;const uint8_t *a=s-mis;uint32_t lo=bulk_load32(a);
   while(n>=8){uint32_t hi=bulk_load32(a+4);bulk_store32(d,(lo>>shift)|(hi<<(32u-shift)));lo=hi;a+=4;s+=4;d+=4;n-=4;}
  }
  if(n>=4){bulk_store32(d,le32(s));s+=4;d+=4;n-=4;}
 }
 while(n--)*d++=*s++;
}
/* UDP/TCP Internet checksum, same arithmetic as the original byte path. */
static inline uint32_t bulk_ip_sum(const uint8_t *p,unsigned n,uint32_t pseudo){
 if(!((uintptr_t)p&3u)){
  uint32_t sum=0;
  while(n>=16){uint32_t a=bulk_load32(p),b=bulk_load32(p+4),c=bulk_load32(p+8),d=bulk_load32(p+12);
   sum+=(a&65535u)+(a>>16)+(b&65535u)+(b>>16)+(c&65535u)+(c>>16)+(d&65535u)+(d>>16);p+=16;n-=16;}
  while(n>=4){uint32_t w=bulk_load32(p);sum+=(w&65535u)+(w>>16);p+=4;n-=4;}
  while(sum>>16)sum=(sum&65535u)+(sum>>16);
  pseudo+=((sum&255u)<<8)|(sum>>8);
 }
 while(n>=2){pseudo+=be16(p);p+=2;n-=2;}if(n)pseudo+=(uint32_t)*p<<8;
 while(pseudo>>16)pseudo=(pseudo&65535u)+(pseudo>>16);return pseudo;
}
#endif
