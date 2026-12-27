#include "native_bulk.h"
#include "pcm.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static _Alignas(64) uint8_t src[4096],dst[4096],reference[4096];
static pcm_queue q;
static uint32_t expected(const uint8_t *p,unsigned width){uint32_t x=0;for(unsigned i=0;i<width;i++)x|=(uint32_t)p[i]<<(8*i);return x<<(32-8*width);}
static uint32_t reference_sum(const uint8_t *p,unsigned n,uint32_t sum){while(n>=2){sum+=be16(p);p+=2;n-=2;}if(n)sum+=(uint32_t)*p<<8;while(sum>>16)sum=(sum&65535u)+(sum>>16);return sum;}
int main(void){
 uint32_t seed=1234567;for(unsigned i=0;i<sizeof src;i++){seed=1664525u*seed+1013904223u;src[i]=seed>>24;}
 for(unsigned a=0;a<8;a++)for(unsigned b=0;b<8;b++)for(unsigned n=0;n<1500;n+=n<32?1:19){
  memset(dst,0x39,sizeof dst);memset(reference,0x39,sizeof reference);memcpy(reference+b,src+a,n);bulk_copy(dst+b,src+a,n);assert(!memcmp(dst,reference,sizeof dst));
  assert(bulk_ip_sum(src+a,n,0x12345)==reference_sum(src+a,n,0x12345));
 }
 for(unsigned width=2;width<=4;width++)for(unsigned a=0;a<4;a++)for(unsigned n=1;n<650;n+=11){
  unsigned bytes=n*width*2;if(bytes>PCM_HTTP_MAX)continue;
  memset(&q,0,sizeof q);q.read_index=q.write_index=PCM_CAPACITY-3;
  pcm_format fmt={192000,width*8,2,3};assert(pcm_ingest_http(&q,fmt,src+a,bytes)==PCM_OK);
  assert(pcm_count(&q)==n);for(unsigned i=0;i<n;i++){pcm_frame f;assert(pcm_take(&q,&f,1)==1);assert(f.left==expected(src+a+i*width*2,width)&&f.right==expected(src+a+i*width*2+width,width));}
 }
 for(unsigned width=2;width<=4;width++)for(unsigned a=0;a<8;a++)for(unsigned n=1;n<=(SCREAM_MAX-5)/(width*2);n++){
  uint8_t *p=dst+a;p[0]=4;p[1]=width*8;p[2]=2;p[3]=3;p[4]=0;
  unsigned bytes=n*width*2;memcpy(p+5,src,bytes);
  memset(&q,0,sizeof q);q.read_index=q.write_index=PCM_CAPACITY-3;
  assert(pcm_ingest(&q,p,bytes+5)==PCM_OK);assert(pcm_count(&q)==n);
  for(unsigned i=0;i<n;i++){pcm_frame f;assert(pcm_take(&q,&f,1)==1);assert(f.left==expected(src+i*width*2,width)&&f.right==expected(src+i*width*2+width,width));}
 }
 puts("Bulk transfer, UDP/TCP checksum, WAV and Scream PCM 16/24/32 bit exactness PASS (alignment, odd lengths, ring wrap).");
}
