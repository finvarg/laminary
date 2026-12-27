#include "runtime.h"
#include "audio_hw.h"
#include "hw.h"
#ifdef ENDPOINT_ZERO2_QUIET
#include "zero2_power.h"
#endif

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define GPIO 0x3f200000u
#define TIMER_US 0x3f003004u
#define DMA_ENABLE 0x3f007ff0u
#define ACT_LED (1u<<29)

pcm_queue audio_queue;
audio_stream pending_stream;
uint32_t stream_generation,stream_ack,audio_reset_generation;
uint32_t core_ready[4],core_fault[4];
volatile uint32_t core_stage[4];
uint32_t boot_gate __attribute__((section(".data")))=0;
static audio_metrics metrics;

#ifndef ENDPOINT_PI3_NATIVE
extern void release_secondary_cores(void);
#endif

static void blink_failure(unsigned stage){
 (void)stage;
 for(;;)__asm__ volatile("wfe");
}
void endpoint_core_failed(unsigned core,unsigned stage){
 shared_store(&core_fault[core],stage);
 notify_cores();
 if(core==CORE_NETWORK)stage_failure(11);
 if(core==CORE_AUDIO){
  REG(0x3f203000u)=0;
  REG(0x3f007500u)=1u<<31;
  blink_failure(stage);
 }
 for(;;)__asm__ volatile("wfe");
}
void endpoint_exception(unsigned core){
 unsigned stage=core_stage[core];
 if(stage<7)stage=7;
 endpoint_core_failed(core,stage);
}

void audio_read_metrics(audio_metrics *out){
 out->playing=shared_load(&metrics.playing);
 out->underruns=shared_load(&metrics.underruns);
 out->errors=shared_load(&metrics.errors);
 out->empty_queue_deadlines=shared_load(&metrics.empty_queue_deadlines);
 out->late_refills=shared_load(&metrics.late_refills);
 out->starts=shared_load(&metrics.starts);
 out->submissions=shared_load(&metrics.submissions);
 out->last_pcm_error=shared_load(&metrics.last_pcm_error);
 out->last_dma_error=shared_load(&metrics.last_dma_error);
 out->queue_samples=shared_load(&metrics.queue_samples);
 out->queue_first_frames=shared_load(&metrics.queue_first_frames);
 out->queue_last_frames=shared_load(&metrics.queue_last_frames);
 out->queue_min_frames=shared_load(&metrics.queue_min_frames);
 out->queue_max_frames=shared_load(&metrics.queue_max_frames);
 out->queue_sample_span_ms=shared_load(&metrics.queue_sample_span_ms);
 out->dma_wraps_observed=shared_load(&metrics.dma_wraps_observed);
 out->dma_poll_gaps_ge_lap=shared_load(&metrics.dma_poll_gaps_ge_lap);
 out->dma_max_poll_gap_us=shared_load(&metrics.dma_max_poll_gap_us);
 out->last_underrun_tick_us=shared_load(&metrics.last_underrun_tick_us);
}

/* Only the audio core updates these counters. Load/store gives other cores a
   diagnostic snapshot without locking the audio path or using atomic RMW. */
static void add_metric(uint32_t *counter,unsigned n){shared_store(counter,shared_load(counter)+n);}

static void publish_dma_diagnostics(const audio_dma_diagnostics *dma){
 shared_store(&metrics.dma_wraps_observed,dma->wraps_observed);
 shared_store(&metrics.dma_poll_gaps_ge_lap,dma->poll_gaps_ge_lap);
 shared_store(&metrics.dma_max_poll_gap_us,dma->max_poll_gap_us);
}

void kernel_main(void){
#ifdef ENDPOINT_ZERO2_QUIET
 zero2_power_init();
#endif
 /* All DMA channel enables are set before concurrent access starts. */
 REG(DMA_ENABLE)|=(1u<<2)|(1u<<4)|(1u<<5);
 core_stage[CORE_AUDIO]=7;
 shared_store(&core_ready[CORE_AUDIO],1);
#ifndef ENDPOINT_PI3_NATIVE
 shared_store(&boot_gate,1);
 release_secondary_cores();
#endif

 uint32_t start=REG(TIMER_US);
 while(!shared_load(&core_ready[CORE_NETWORK])){
  unsigned net_fault=shared_load(&core_fault[CORE_NETWORK]);
  if(net_fault)blink_failure(net_fault);
  if((uint32_t)(REG(TIMER_US)-start)>=2000000u)blink_failure(12);
 }

 audio_stream stream={0};
 audio_dma_diagnostics dma={0};
 uint64_t queue_span_us=0;
 uint32_t queue_samples=0, queue_last_tick=0, queue_min=0, queue_max=0;
 uint32_t generation=0,reset=0;
 bool playing=false, was_paused=false;
 for(;;){
  uint32_t next=shared_load(&stream_generation);
  bool new_stream=false;
  if(next!=generation){
   if(stream.active)publish_dma_diagnostics(&dma);
   if(playing)audio_stop();
   playing=false;
   shared_store(&metrics.playing,0);
   stream.rate=pending_stream.rate;
   stream.block=pending_stream.block;
   stream.prebuffer=pending_stream.prebuffer;
   stream.active=pending_stream.active;
   stream.output=pending_stream.output;
   stream.pause_supported=pending_stream.pause_supported;
   new_stream=stream.active;
   pcm_discard_to(&audio_queue,pending_stream.discard_to);
   generation=next;
   shared_store(&stream_ack,next);
  }
  uint32_t reset_request=shared_load(&audio_reset_generation);
  if(new_stream||reset_request!=reset){
   dma=(audio_dma_diagnostics){0};
   queue_samples=0;
   queue_span_us=0;
   shared_store(&metrics.queue_samples,0);
   shared_store(&metrics.queue_first_frames,0);
   shared_store(&metrics.queue_last_frames,0);
   shared_store(&metrics.queue_min_frames,0);
   shared_store(&metrics.queue_max_frames,0);
   shared_store(&metrics.queue_sample_span_ms,0);
   shared_store(&metrics.last_underrun_tick_us,0);
   publish_dma_diagnostics(&dma);
  }
  if(reset_request!=reset){
   reset=reset_request;
   audio_queue.underrun=0;
   shared_store(&metrics.underruns,0);
   shared_store(&metrics.errors,0);
   shared_store(&metrics.empty_queue_deadlines,0);
   shared_store(&metrics.late_refills,0);
  }
  if(!stream.active){wait_event();continue;}
  if(!stream.output){
   if(pcm_count(&audio_queue))pcm_discard_to(&audio_queue,pcm_write_position(&audio_queue));
   continue;
  }
  if(playing&&audio_fault()){
   if(pcm_count(&audio_queue)<stream.block){
    audio_queue.underrun++;
    shared_store(&metrics.last_underrun_tick_us,REG(TIMER_US));
   }
   shared_store(&metrics.last_pcm_error,REG(0x3f203000u));
   shared_store(&metrics.last_dma_error,REG(0x3f007500u));
   audio_stop();
   playing=false;
   shared_store(&metrics.playing,0);
   shared_store(&metrics.underruns,(uint32_t)audio_queue.underrun);
   add_metric(&metrics.errors,1);
  }
  bool paused=stream.pause_supported&&shared_load(&audio_paused)!=0;
  if(!playing){
   if(paused)continue;
   unsigned periods=audio_periods(stream.rate);
   size_t count=pcm_count(&audio_queue);
   if(count<periods*stream.block||count<stream.prebuffer)continue;
   core_stage[CORE_AUDIO]=8;
   if(!audio_start(stream.rate,&audio_queue,stream.block)){
    add_metric(&metrics.errors,1);
    continue;
   }
   playing=true;
   shared_store(&metrics.playing,1);
   add_metric(&metrics.starts,1);
   add_metric(&metrics.submissions,periods);
  }
  core_stage[CORE_AUDIO]=9;
  uint32_t now=REG(TIMER_US);
  if(paused!=was_paused){
   was_paused=paused;
   shared_store(&metrics.playing,!paused);
  }
  bool tail_silence=false;
#ifdef ENDPOINT_PI3_NATIVE
  tail_silence=stream.pause_supported&&shared_load(&audio_eof)&&pcm_count(&audio_queue)==0;
#endif
  int result=audio_refill(&audio_queue,now,paused||tail_silence,&dma);
  if(result>0)add_metric(&metrics.submissions,1);
  else if(result<0){
   if(pcm_count(&audio_queue)<stream.block)add_metric(&metrics.empty_queue_deadlines,1);
   else add_metric(&metrics.late_refills,1);
   audio_stop();
   playing=false;
   shared_store(&metrics.playing,0);
   shared_store(&metrics.last_underrun_tick_us,now);
   shared_store(&metrics.underruns,(uint32_t)++audio_queue.underrun);
  }
  if(playing&&(!queue_samples||(uint32_t)(now-queue_last_tick)>=100000u)){
   uint32_t count=(uint32_t)pcm_count(&audio_queue);
   if(queue_samples){
    queue_span_us+=(uint32_t)(now-queue_last_tick);
    if(count<queue_min)queue_min=count;
    if(count>queue_max)queue_max=count;
   }else{
    queue_min=queue_max=count;
    shared_store(&metrics.queue_first_frames,count);
   }
   queue_last_tick=now;
   shared_store(&metrics.queue_last_frames,count);
   shared_store(&metrics.queue_min_frames,queue_min);
   shared_store(&metrics.queue_max_frames,queue_max);
   shared_store(&metrics.queue_sample_span_ms,(uint32_t)(queue_span_us/1000u));
   shared_store(&metrics.queue_samples,++queue_samples);
   publish_dma_diagnostics(&dma);
  }
 }
}
