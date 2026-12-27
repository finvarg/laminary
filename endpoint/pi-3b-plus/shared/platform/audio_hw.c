#include "audio_hw.h"
#define R(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define PCM 0x3f203000u
#define CM 0x3f101000u
#define GPIO 0x3f200000u
#define DMA 0x3f007500u
#define TIMER_US 0x3f003004u
#define PASS 0x5a000000u
#define EN 1u
#define TXON 4u
#define PCM_CLKI (1u<<22)
#define PCM_FSI (1u<<20)
#define DMA_REFILL_GUARD_BYTES (32u * sizeof(pcm_frame))
#define DMAEN (1u<<9)
#define TXERR (1u<<15)
#define STBY (1u<<25)
#define DMA_ACTIVE 1u
#define DMA_ERROR (1u<<8)
typedef struct { uint32_t ti,src,dst,len,stride,next,pad[2]; } dma_cb;
static dma_cb cb[3] __attribute__((aligned(32)));
static pcm_frame samples[3][256] __attribute__((aligned(64)));
static bool running;
static unsigned dma_frames, dma_periods, next_refill;
static uint32_t dma_first_cb, dma_last_cb, dma_last_poll_us, dma_lap_us;
static unsigned next_period(unsigned i){return i+1==dma_periods?0:i+1;}
static uint32_t bus(const void *p){return (uint32_t)(uintptr_t)p|0xc0000000u;}
static void barrier(void){__asm__ volatile("dsb sy" ::: "memory");}
#ifdef ENDPOINT_PI3_NATIVE
static void clean_dma(const void *buffer,size_t size){
 uintptr_t start=(uintptr_t)buffer&~(uintptr_t)63u;
 uintptr_t end=(uintptr_t)buffer+size;
 for(uintptr_t line=start;line<end;line+=64)
  __asm__ volatile("dc cvac, %0"::"r"(line):"memory");
}
#endif
static void settle_hardware(void){
 uint32_t start=R(TIMER_US);
 while((uint32_t)(R(TIMER_US)-start)<10u){}
}
static void alt(unsigned p,unsigned a){unsigned r=GPIO+4*(p/10),s=3*(p%10);R(r)=(R(r)&~(7u<<s))|(a<<s);}
void audio_stop(void){
 R(PCM)=EN|STBY;
 R(DMA)=1u<<31; barrier(); settle_hardware();
 R(PCM)=0; R(CM+0x98)=PASS| (1u<<5); settle_hardware();
 alt(18,0);alt(19,0);alt(21,0);running=false;
}
bool audio_start(uint32_t rate, pcm_queue *q, unsigned frames){
 if(rate<44100||rate>384000||frames<64||frames>256||pcm_count(q)<audio_periods(rate)*frames)return false;
 audio_stop();
 uint64_t div=((500000000ull<<12)+(uint64_t)rate*32)/((uint64_t)rate*64);
 if(div<8192||div>0xffffff)return false;
 for(unsigned i=0;i<100000;i++){if(!(R(CM+0x98)&(1u<<7)))break;if(i==99999)return false;}
 R(CM+0x9c)=PASS|(uint32_t)div;
 R(CM+0x98)=PASS|(1u<<9)|6u; settle_hardware();
 R(CM+0x98)=PASS|(1u<<9)|(1u<<4)|6u;
 alt(18,4);alt(19,4);alt(21,4);
 R(PCM)=EN|STBY; settle_hardware();
 R(PCM+8)=PCM_CLKI|PCM_FSI|(63u<<10)|32u;
 R(PCM+0x10)=(1u<<31)|(1u<<30)|(1u<<20)|(8u<<16)|(1u<<15)|(1u<<14)|(33u<<4)|8u;
 R(PCM+0x14)=(16u<<24)|(48u<<8);
 R(PCM)=EN|STBY|(1u<<3)|(1u<<4);settle_hardware();
 R(DMA)=1u<<31;settle_hardware();
 R(PCM)=EN|STBY|DMAEN|TXERR;
 const uint32_t bytes=frames*sizeof(pcm_frame);
 dma_periods=audio_periods(rate);
 for(unsigned i=0;i<dma_periods;i++){
  pcm_take(q,samples[i],frames);
  cb[i]=(dma_cb){(2u<<16)|(1u<<8)|(1u<<6)|(1u<<3),bus(samples[i]),
      0x7e203004u,bytes,0,bus(&cb[next_period(i)]),{0,0}};
 }
 dma_frames=frames;
 next_refill=0;
 dma_first_cb=bus(&cb[0]);
 dma_lap_us=(1000000u*dma_periods*frames)/rate;
 dma_last_cb=0;
#ifdef ENDPOINT_PI3_NATIVE
 clean_dma(samples,sizeof samples);
 clean_dma(cb,sizeof cb);
#endif
 barrier();
 R(DMA)=6;
 R(DMA+4)=bus(&cb[0]);
 R(DMA)=DMA_ACTIVE|(8u<<16)|(8u<<20);

 /* Prime at least 16 full stereo frames before enabling the serializer. */
 for(unsigned i=0;i<100000;i++){
  uint32_t remaining=R(DMA+0x14);
  if((R(DMA)&DMA_ERROR))break;
  if(remaining && remaining<=bytes-16u*sizeof(pcm_frame)){
   R(PCM)=EN|STBY|DMAEN|TXERR|TXON;
   running=true;
   return true;
  }
 }
 audio_stop();
 return false;
}
bool audio_fault(void){
 return running && ((R(DMA)&(DMA_ERROR|DMA_ACTIVE))!=DMA_ACTIVE || (R(PCM)&TXERR));
}
int audio_refill(pcm_queue *q,uint32_t now,bool silence,audio_dma_diagnostics *diagnostics){
 if(!running)return 0;
 uint32_t active=R(DMA+4);
 if(active-dma_first_cb<dma_periods*sizeof(cb[0])){
  if(dma_last_cb){
   uint32_t gap=now-dma_last_poll_us;
   if(gap>diagnostics->max_poll_gap_us)diagnostics->max_poll_gap_us=gap;
   /* A CB address alone cannot reveal an entire unobserved rotation. */
   if(gap>=dma_lap_us)diagnostics->poll_gaps_ge_lap++;
   if(active<dma_last_cb)diagnostics->wraps_observed++;
  }
  dma_last_poll_us=now;
  dma_last_cb=active;
 }
 if(!active||active==bus(&cb[next_refill]))return 0;
 if(active!=bus(&cb[next_period(next_refill)])&&dma_periods==2)return 0;
 uint32_t remaining=R(DMA+0x14);
 if(!remaining||active!=R(DMA+4))return 0;
 unsigned predecessor=next_refill?next_refill-1:dma_periods-1;
 if(active==bus(&cb[predecessor])&&remaining<=DMA_REFILL_GUARD_BYTES)return -1;
 if(silence){
  for(unsigned i=0;i<dma_frames;i++)samples[next_refill][i]=(pcm_frame){0,0};
 }else{
  if(pcm_count(q)<dma_frames)return 0;
  pcm_take(q,samples[next_refill],dma_frames);
 }
#ifdef ENDPOINT_PI3_NATIVE
 clean_dma(samples[next_refill],dma_frames*sizeof(pcm_frame));
#endif
 barrier();
 next_refill=next_period(next_refill);
 return 1;
}
