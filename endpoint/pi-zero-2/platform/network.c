#include "sd_card.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "w5500.h"
#include "upnp.h"
#include "pcm.h"
#include "runtime.h"
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define GPIO 0x3f200000u
#define SPI 0x3f204000u
#define TIMER_US 0x3f003004u
#ifndef SPI_CS
#define SPI_CS 1u
#endif
#define CS SPI_CS
#define TA (1u<<7)
static void gpio_alt(unsigned p,unsigned alt){ unsigned a=GPIO+4*(p/10),s=(p%10)*3; REG(a)=(REG(a)&~(7u<<s))|(alt<<s); }
static bool waitmask(uint32_t m){for(unsigned i=0;i<1000000;i++)if(REG(SPI)&m)return true;return false;}
static bool spi_byte(uint8_t tx,uint8_t *rx){if(!waitmask(1u<<18))return false;REG(SPI+4)=tx;if(!waitmask(1u<<17))return false;*rx=(uint8_t)REG(SPI+4);return true;}
#define SPI_FIFO_BYTES 64u
#define SPI_RX_WATERMARK 48u
#define SPI_RXR (1u<<19)
#define SPI_DONE (1u<<16)
#define SPI_PACKED (1u<<8)
#define SPI_DLEN 0x0cu
static uint32_t spi_audio_reads, spi_max_read_us, spi_dma_reads, spi_dma_fallbacks, spi_reverts;
static uint32_t spi_dma_tx_cs, spi_dma_rx_cs, spi_dma_spi_cs;
static uint64_t spi_audio_read_bytes, spi_audio_read_us;
#define SPI_FIFO_BUS 0x7e204004u
#define SPI_DMA_TX 0x3f007200u
#define SPI_DMA_RX 0x3f007400u
#define DMA_RESET (1u<<31)
#define DMA_ACTIVE 1u
#define DMA_END (1u<<1)
#define DMA_ERROR (1u<<8)
#define DMA_WAIT_RESP (1u<<3)
#define DMA_DEST_INC (1u<<4)
#define DMA_DEST_DREQ (1u<<6)
#define DMA_SRC_INC (1u<<8)
#define DMA_SRC_DREQ (1u<<10)
#define DMA_PRIORITY ((8u<<16)|(8u<<20))
#define SPI_DMA_WORDS ((PCM_HTTP_MAX+6u)/4u)

typedef struct {uint32_t ti,src,dst,len,stride,next,pad[2];} spi_dma_cb;
static spi_dma_cb spi_cb[2] __attribute__((aligned(32)));
static uint32_t spi_tx_words[SPI_DMA_WORDS] __attribute__((aligned(64)));
static uint32_t spi_rx_words[SPI_DMA_WORDS] __attribute__((aligned(64)));
/* The DMA buffer starts with the three full-duplex W5500 command bytes. */
static uint8_t *const packet=(uint8_t *)spi_rx_words+3;
static unsigned spi_dma_consecutive_failures;
#define SPI_DMA_FAILURE_LIMIT 3u

static uint32_t dma_bus(const void *p){return (uint32_t)(uintptr_t)p|0xc0000000u;}
static void dma_barrier(void){__asm__ volatile("dsb sy" ::: "memory");}

static bool dma_read(uint16_t addr,uint8_t block,size_t len){
 const size_t words=(len+6u)/4u;
 if(words>SPI_DMA_WORDS)return false;
 const uint32_t bytes=(uint32_t)(4u*words);
 spi_tx_words[0]=(addr>>8)|((uint32_t)(addr&0xffu)<<8)|((uint32_t)block<<19);
 spi_cb[0]=(spi_dma_cb){(6u<<16)|DMA_SRC_INC|DMA_DEST_DREQ|DMA_WAIT_RESP,
     dma_bus(spi_tx_words),SPI_FIFO_BUS,bytes,0,0,{0,0}};
 spi_cb[1]=(spi_dma_cb){(7u<<16)|DMA_SRC_DREQ|DMA_DEST_INC|DMA_WAIT_RESP,
     SPI_FIFO_BUS,dma_bus(spi_rx_words),bytes,0,0,{0,0}};
 dma_barrier();
 REG(SPI_DMA_TX)=6;
 REG(SPI_DMA_RX)=6;
 REG(SPI_DMA_TX+4)=dma_bus(&spi_cb[0]);
 REG(SPI_DMA_RX+4)=dma_bus(&spi_cb[1]);
 REG(SPI)=CS|SPI_DONE|0x30;
 REG(SPI+SPI_DLEN)=bytes;
 REG(SPI)=CS|TA|SPI_PACKED;
 REG(SPI_DMA_RX)=DMA_ACTIVE|DMA_PRIORITY;
 REG(SPI_DMA_TX)=DMA_ACTIVE|DMA_PRIORITY;
 uint32_t start=REG(TIMER_US);
 bool ok=false;
 for(;;){
  uint32_t tx=REG(SPI_DMA_TX),rx=REG(SPI_DMA_RX);
  uint32_t now=REG(TIMER_US);
  uint32_t status=tx|rx;
  if((status&DMA_ERROR)==0&&(tx&DMA_END)&&(rx&DMA_END)&&(status&DMA_ACTIVE)==0){
   ok=true;
   break;
  }
  if((status&DMA_ERROR)||(uint32_t)(now-start)>=3500u){
   spi_dma_tx_cs=tx;spi_dma_rx_cs=rx;spi_dma_spi_cs=REG(SPI);
   break;
  }
 }
 REG(SPI)=CS|SPI_DONE|0x30;
 REG(SPI+SPI_DLEN)=0;
 if(!ok){
  REG(SPI_DMA_TX)=DMA_RESET;
  REG(SPI_DMA_RX)=DMA_RESET;
  dma_barrier();
  return false;
 }
 dma_barrier();
 return true;
}

static bool byte_transfer(uint16_t addr,uint8_t block,bool wr,uint8_t *p,size_t n){
 uint8_t ignored;
 REG(SPI)=CS|0x30;
 REG(SPI)=CS|TA;
 bool ok=spi_byte(addr>>8,&ignored)&&spi_byte(addr,&ignored)
     &&spi_byte((uint8_t)((block<<3)|(wr?4:0)),&ignored);
 size_t sent=0,received=0;
 /* After the three header bytes, both FIFOs are empty. In read mode,
    clock a full FIFO, then exchange batches as RX reaches 48 bytes. */
 if(ok&&!wr&&n>=SPI_FIFO_BYTES){
  while(sent<SPI_FIFO_BYTES){REG(SPI+4)=0;sent++;}
  while(n-sent>=SPI_RX_WATERMARK){
   if(!waitmask(SPI_RXR)){ok=false;break;}
   for(unsigned i=0;i<SPI_RX_WATERMARK;i++)p[received++]=(uint8_t)REG(SPI+4);
   for(unsigned i=0;i<SPI_RX_WATERMARK;i++){REG(SPI+4)=0;sent++;}
  }
 }
 unsigned stall=0;
 while(ok&&received<n){
  bool progress=false;
  while(sent<n && sent-received<SPI_FIFO_BYTES && (REG(SPI)&(1u<<18))){
   REG(SPI+4)=wr?p[sent]:0;
   sent++;
   progress=true;
  }
  while(received<sent && (REG(SPI)&(1u<<17))){
   uint8_t r=(uint8_t)REG(SPI+4);
   if(!wr)p[received]=r;
   received++;
   progress=true;
  }
  if(progress)stall=0;
  else if(++stall==1000000)ok=false;
 }
 if(ok)ok=waitmask(1u<<16);
 REG(SPI)=CS|SPI_DONE|0x30;
 return ok;
}
static bool transfer(void *ctx,uint16_t addr,uint8_t block,bool wr,uint8_t *p,size_t n){
#ifdef ENDPOINT_PI3_NATIVE
 return endpoint_lan_transfer(ctx,addr,block,wr,p,n);
#else
 (void)ctx;
 bool measure=!wr&&(block==3||block==27)&&n>=SPI_FIFO_BYTES;
 uint32_t started_us=measure?REG(TIMER_US):0;
 bool ok=false;
 if(measure&&p==packet&&spi_dma_consecutive_failures<SPI_DMA_FAILURE_LIMIT){
  ok=dma_read(addr,block,n);
  if(ok){spi_dma_reads++;spi_dma_consecutive_failures=0;}
  else{spi_dma_fallbacks++;spi_dma_consecutive_failures++;}
 }
 if(!ok)ok=byte_transfer(addr,block,wr,p,n);
 if(ok&&measure){
  uint32_t elapsed=REG(TIMER_US)-started_us;
  spi_audio_reads++;
  spi_audio_read_bytes+=n;
  spi_audio_read_us+=elapsed;
  if(elapsed>spi_max_read_us)spi_max_read_us=elapsed;
 }
 return ok;
#endif
}
static bool write8(uint16_t a,uint8_t b,uint8_t v){return transfer(0,a,b,true,&v,1);}
static bool read8(uint16_t a,uint8_t b,uint8_t *v){return transfer(0,a,b,false,v,1);}
static bool command(uint8_t v){if(!write8(1,1,v))return false;for(unsigned i=0;i<1000;i++){if(!read8(1,1,&v))return false;if(!v)return true;}return false;}
static bool wait_audio_socket(uint8_t wanted){
 for(unsigned i=0;i<1000;i++){
  uint8_t status;
  if(!read8(3,1,&status))return false;
  if(status==wanted)return true;
 }
 return false;
}
#define q audio_queue
#define diagnostic_stage core_stage[CORE_NETWORK]
static uint32_t diagnostic_packets,diagnostic_errors;
static bool output_enabled=true;
static bool upnp_mode;
static enum stream_end upnp_end;

static uint32_t upnp_buffer_frames(uint32_t rate,unsigned ms){
 uint32_t frames=(rate*ms+999u)/1000u;
 return frames<PCM_CAPACITY/2?frames:PCM_CAPACITY/2;
}
static uint32_t stream_span_us,stream_max_gap_us;
static uint64_t stream_frames;
static uint32_t stream_last_packet_tick_us;
static enum stream_end stream_end_reason;
static uint32_t probe_run,probe_expected,probe_unique,probe_highest;
static uint32_t probe_out_of_order,probe_duplicates;
uint32_t web_streaming,web_disabled,web_tick,audio_paused;
static uint8_t probe_seen[65536u/8u];

/* Marked synthetic packets carry metadata in the two first stereo frames.
   Restore the ordinary Scream mask and silence before queueing PCM. */
static void track_probe(uint8_t *p,size_t n){
 if(n!=SCREAM_MAX||p[0]!=4||p[1]!=32||p[2]!=2||p[3]!=3||p[4]!=0x40
    ||p[5]!=0x4c||p[6]!=0x4d||p[7]||p[8]||p[11]||p[12]||p[15]||p[16]||p[19]||p[20])return;
 uint32_t seq=p[9]|(uint32_t)p[10]<<8;
 uint32_t run=p[13]|(uint32_t)p[14]<<8;
 uint32_t expected=p[17]|(uint32_t)p[18]<<8;
 if(!run||seq>=expected)return;
 if(run!=probe_run){
  probe_run=run;
  probe_expected=expected;
  probe_unique=probe_highest=probe_out_of_order=probe_duplicates=0;
  for(size_t i=0;i<sizeof probe_seen;i++)probe_seen[i]=0;
 }
 if(expected==probe_expected){
  uint8_t bit=(uint8_t)(1u<<(seq%8));
  if(probe_seen[seq/8]&bit)probe_duplicates++;
  else{
   probe_seen[seq/8]|=bit;
   if(probe_unique&&seq<probe_highest)probe_out_of_order++;
   if(seq>probe_highest)probe_highest=seq;
   probe_unique++;
  }
 }
 p[4]=0;
 for(unsigned i=5;i<21;i++)p[i]=0;
}
#ifndef IP_LAST
#define IP_LAST 82
#endif
#ifndef PREBUFFER_MS
#define PREBUFFER_MS 8u
#endif
#ifndef TCP_MODE
#define TCP_MODE 0
#endif
#ifndef AUDIO_PORT
#define AUDIO_PORT 4011
#endif
#ifndef SPI_DIV
#define SPI_DIV 8
#endif
static endpoint_config cfg={IPV4(192,168,1,IP_LAST),AUDIO_PORT,TCP_MODE,SPI_DIV,PREBUFFER_MS,256,true};
static ip_store saved_ip;
static uint32_t pending_ip, pending_ip_since;
/* Only core 2 submits requests; only core 3 touches the SPI controller. */
enum rpc_kind { RPC_SPI, RPC_SNAPSHOT, RPC_APPLY };
enum rpc_state { RPC_PENDING=1, RPC_DONE=2 };
static struct {
 _Alignas(64) uint32_t state;
 enum rpc_kind kind;
 enum endpoint_action action;
 uint16_t address;
 uint8_t block;
 bool write,success;
 uint8_t *buffer;
 size_t size;
 endpoint_status *status;
 const endpoint_config *config;
} web_rpc;

static bool call_network(enum rpc_kind kind){
 if(shared_load(&core_fault[CORE_NETWORK]))return false;
 web_rpc.kind=kind;
 shared_store(&web_rpc.state,RPC_PENDING);
 while(shared_load(&web_rpc.state)!=RPC_DONE)
  if(shared_load(&core_fault[CORE_NETWORK]))return false;else wait_event();
 return web_rpc.success;
}

bool network_web_transfer(void *context,uint16_t address,uint8_t block,bool write,uint8_t *buffer,size_t size){
 (void)context;
 if(block<5||block>7||size>256)return false;
 web_rpc.address=address;
 web_rpc.block=block;
 web_rpc.write=write;
 web_rpc.buffer=buffer;
 web_rpc.size=size;
 return call_network(RPC_SPI);
}
bool network_web_snapshot(endpoint_status *out){
 web_rpc.status=out;
 return call_network(RPC_SNAPSHOT);
}
bool network_web_apply(enum endpoint_action action,const endpoint_config *config){
 web_rpc.action=action;
 web_rpc.config=config;
 return call_network(RPC_APPLY);
}

static void snapshot(endpoint_status *d){
 config_copy(&d->config,&cfg);
 sd_card_diagnostics sd=sd_card_status();
 d->ip_storage_error=saved_ip.error;
 d->storage_kind=sd.kind;
 d->storage_phase=sd.phase;
 d->storage_command=sd.command;
 d->storage_irq=sd.irq;
 d->format.rate=q.format.rate;
 d->format.bits=q.format.bits;
 d->format.channels=q.format.channels;
 d->format.mask=q.format.mask;
 audio_read_metrics(&d->audio);
 d->streaming=q.configured;
 d->output_enabled=output_enabled;
 d->upnp_mode=upnp_mode;
 upnp_get_diagnostics(&d->upnp);
 d->phy=0;
 d->phy_ok=read8(0x2e,0,&d->phy);
 d->core_mask=0;
 for(unsigned i=0;i<4;i++)
  if(shared_load(&core_ready[i])&&!shared_load(&core_fault[i]))d->core_mask|=1u<<i;
 d->packets=diagnostic_packets;
 d->errors=diagnostic_errors+d->audio.errors;
 d->overruns=(uint32_t)q.overflow;
 d->count=(uint32_t)pcm_count(&q);
 d->pcm_frames=q.received;
 d->stream_frames=stream_frames;
 d->stream_span_us=stream_span_us;
 d->stream_max_gap_us=stream_max_gap_us;
 d->stream_last_packet_tick_us=stream_last_packet_tick_us;
 d->stream_end_reason=stream_end_reason;
 d->probe_run=probe_run;
 d->probe_expected=probe_expected;
 d->probe_unique=probe_unique;
 d->probe_highest=probe_highest;
 d->probe_out_of_order=probe_out_of_order;
 d->probe_duplicates=probe_duplicates;
 d->spi_audio_reads=spi_audio_reads;
 d->spi_max_read_us=spi_max_read_us;
 d->spi_dma_reads=spi_dma_reads;
 d->spi_dma_fallbacks=spi_dma_fallbacks;
 d->spi_reverts=spi_reverts;
 d->spi_dma_tx_cs=spi_dma_tx_cs;
 d->spi_dma_rx_cs=spi_dma_rx_cs;
 d->spi_dma_spi_cs=spi_dma_spi_cs;
 d->spi_audio_read_bytes=spi_audio_read_bytes;
 d->spi_audio_read_us=spi_audio_read_us;
}

static bool open_scream(void){
 uint8_t port[]={cfg.port>>8,cfg.port};
 return command(0x10)&&write8(0,1,cfg.tcp?1:2)
     &&transfer(0,4,1,true,port,2)&&command(1)&&(!cfg.tcp||command(2));
}

static bool activate_ip(void)
{
 if (!pending_ip) return true;
 uint8_t bytes[4];
 config_ip_bytes(pending_ip, bytes);
 if (!transfer(0,15,0,true,bytes,4)) {
  diagnostic_errors++;
  return false;
 }
 cfg.ip = pending_ip;
 if(upnp_mode){
  upnp_disable();
  upnp_mode=upnp_enable(transfer,cfg.ip);
  if(!upnp_mode)open_scream();
 }
 pending_ip = 0;
 return true;
}

static bool apply_settings(enum endpoint_action action,const endpoint_config *config){
 if(action==HTTP_APPLY_IP)return activate_ip();
 if(action==HTTP_SAVE_IP){
  if(q.configured || pending_ip || !ip_store_save(&saved_ip,config->ip))return false;
  if(config->ip!=cfg.ip){
   pending_ip=config->ip;
   pending_ip_since=REG(TIMER_US);
  }
  return true;
 }
 if(q.configured)return false;
 if(action==HTTP_RESET){
  diagnostic_packets=diagnostic_errors=0;
  q.overflow=q.rejected=0;
  shared_store(&audio_reset_generation,shared_load(&audio_reset_generation)+1);
  notify_cores();
  return true;
 }
 if(action==HTTP_OUTPUT_ON||action==HTTP_OUTPUT_OFF){
  output_enabled=action==HTTP_OUTPUT_ON;
  return true;
 }
 if(action==HTTP_UPNP_ON||action==HTTP_UPNP_OFF){
  if(action==HTTP_UPNP_ON){
   if(upnp_mode)return true;
   if(!command(0x10))return false;
   upnp_mode=upnp_enable(transfer,cfg.ip);
   if(!upnp_mode)open_scream();
   return upnp_mode;
  }
  if(!upnp_mode)return true;
  upnp_disable();
  upnp_mode=false;
  return open_scream();
 }
 if(action!=HTTP_CONFIG)return false;
 if(config->ip!=cfg.ip||pending_ip)return false;
 unsigned old_port=cfg.port,old_tcp=cfg.tcp,old_spi=cfg.spi;
 config_copy(&cfg,config);
 shared_store(&web_disabled,cfg.disable_web_during_playback);
 if(cfg.spi!=old_spi){
#ifdef ENDPOINT_PI3_NATIVE
  cfg.spi=old_spi;
  return false;
#else
  REG(SPI+8)=cfg.spi;
  for(unsigned i=0;i<4;i++){
   uint8_t version;
   if(!read8(0x39,0,&version)||version!=4){
    cfg.spi=old_spi;
    REG(SPI+8)=cfg.spi;
    spi_reverts++;
    return false;
   }
  }
#endif
 }
 if(!upnp_mode&&(cfg.port!=old_port||cfg.tcp!=old_tcp)){
  uint8_t p[2]={cfg.port>>8,cfg.port};
  if(!command(0x10)||!write8(0,1,cfg.tcp?1:2)||!transfer(0,4,1,true,p,2)
     ||!command(1)||(cfg.tcp&&!command(2))){
   diagnostic_errors++;
   return false;
  }
 }
 return true;
}

static void service_web_request(void){
 if(shared_load(&web_rpc.state)!=RPC_PENDING)return;
 switch(web_rpc.kind){
  case RPC_SPI:
   web_rpc.success=transfer(0,web_rpc.address,web_rpc.block,web_rpc.write,web_rpc.buffer,web_rpc.size);
   break;
  case RPC_SNAPSHOT:
   snapshot(web_rpc.status);
   web_rpc.success=true;
   break;
  case RPC_APPLY:
   web_rpc.success=apply_settings(web_rpc.action,web_rpc.config);
   break;
 }
 shared_store(&web_rpc.state,RPC_DONE);
 notify_cores();
}

/* Both cores agree on format changes and stop before the queue is reused. */
static void publish_stream(bool active,uint32_t discard_to){
 pending_stream.rate=q.format.rate;
 pending_stream.block=cfg.block;
 pending_stream.prebuffer=upnp_mode?upnp_buffer_frames(q.format.rate,80):
     (uint32_t)(((uint64_t)q.format.rate*cfg.prebuffer+999)/1000);
 pending_stream.discard_to=discard_to;
 pending_stream.active=active;
 pending_stream.output=output_enabled;
 pending_stream.pause_supported=upnp_mode;
 shared_store(&web_streaming,active);
 uint32_t generation=shared_load(&stream_generation)+1;
 shared_store(&stream_generation,generation);
 notify_cores();
 uint32_t start=REG(TIMER_US);
 while(shared_load(&stream_ack)!=generation){
  if(shared_load(&core_fault[CORE_AUDIO])||(uint32_t)(REG(TIMER_US)-start)>=10000u)
   endpoint_core_failed(CORE_NETWORK,13);
 }
}

static void end_stream(enum stream_end reason){
 if(!q.configured)return;
 stream_end_reason=reason;
 q.configured=false;
 publish_stream(false,pcm_write_position(&q));
}

static int receive_audio(wiz *w){
 if(!cfg.tcp)return wiz_udp_receive(w,packet,SCREAM_MAX);
 uint8_t state;
 if(!read8(3,1,&state))return -1;
 if(state==0x17)return wiz_tcp_receive(w,packet,SCREAM_MAX);
 if(state==0||state==0x1c){
  end_stream(STREAM_TCP_CLOSED);
  if(!command(0x10)||!command(1)||!command(2))return -1;
 }
 return 0;
}
void network_main(void){
#ifndef ENDPOINT_PI3_NATIVE
 for(unsigned p=7;p<=11;p++)gpio_alt(p,4);REG(SPI)=CS|0x30;REG(SPI+8)=SPI_DIV; /* conservative initial SPI divider */
#endif
 uint8_t v=0; diagnostic_stage=1;if(!read8(0x39,0,&v)||v!=4)goto fail;
 diagnostic_stage=2;if(!write8(0,0,0x80))goto fail;for(unsigned i=0;i<1000000;i++){if(!read8(0,0,&v))goto fail;if(!(v&0x80))break;if(i==999999)goto fail;}
 diagnostic_stage=3;
 if(!sd_card_init())saved_ip.error=IP_STORE_OFFLINE;
 else if(ip_store_open(&saved_ip,sd_card_read,sd_card_write)&&saved_ip.address)
  cfg.ip=saved_ip.address;
 uint8_t mac[]={2,0x53,0x43,0x52,0,0x52},mask[]={255,255,255,0},gateway[]={0,0,0,0},addr[4];
 config_ip_bytes(cfg.ip,addr);
 if(!transfer(0,1,0,true,gateway,4)||!transfer(0,5,0,true,mask,4)||!transfer(0,9,0,true,mac,6)||!transfer(0,15,0,true,addr,4))goto fail;
 diagnostic_stage=4;for(unsigned s=0;s<8;s++){if(!write8(0x1e,(uint8_t)(1+4*s),s==0?8:s==6?4:s>=1&&s<=4?1:0)||!write8(0x1f,(uint8_t)(1+4*s),s==1?4:s<=6?2:0))goto fail;}
 diagnostic_stage=5;
 if(!open_scream()||!wait_audio_socket(cfg.tcp?0x14:0x22))goto fail;
 diagnostic_stage=7;
 shared_store(&web_disabled,cfg.disable_web_during_playback);
 shared_store(&core_ready[CORE_NETWORK],1);
 wiz w={transfer,0,0};
 uint32_t last_pcm_us=REG(TIMER_US),stream_first_us=last_pcm_us,last_web_tick=last_pcm_us;
 bool was_blocked=false;
 for(;;){
  if(q.configured&&(uint32_t)(REG(TIMER_US)-last_pcm_us)>=250000u){
   if(!upnp_mode)end_stream(STREAM_IDLE_TIMEOUT);
   else if(upnp_end!=STREAM_OPEN)end_stream(upnp_end);
  }
  if(pending_ip&&(uint32_t)(REG(TIMER_US)-pending_ip_since)>=3500000u){
   if(!activate_ip())pending_ip_since=REG(TIMER_US);
  }
  int n=0;
  pcm_format http_format;
  if(!pending_ip){
   if(upnp_mode){
    /* Let TCP backpressure hold the file on the NAS once enough PCM is queued. */
    size_t target=q.configured?upnp_buffer_frames(q.format.rate,120):0;
    size_t capacity=pcm_count(&q)>target?0u:PCM_HTTP_MAX;
    n=upnp_poll(REG(TIMER_US),packet,capacity,&http_format);
    if(n==UPNP_STOP||n==UPNP_URI_REPLACED||n==UPNP_SEEK){
     end_stream(n==UPNP_STOP?STREAM_UPNP_STOP:
         n==UPNP_SEEK?STREAM_UPNP_SEEK:STREAM_UPNP_URI_REPLACED);
     n=0;
    }
    else if(n<0){
     upnp_end=n==UPNP_EOF?STREAM_UPNP_EOF:
         n==UPNP_TIMEOUT?STREAM_UPNP_TIMEOUT:STREAM_UPNP_ERROR;
     if(!q.configured)stream_end_reason=upnp_end;
     if(n!=UPNP_EOF)diagnostic_errors++;
     n=0;
    }
   }else n=receive_audio(&w);
  }
  if(n>0){
   diagnostic_packets++;
   if(!upnp_mode){
    track_probe(packet,(size_t)n);
    packet[4]&=0x7f;
   }
   bool first=!q.configured;
   uint64_t before=q.received;
   uint32_t boundary=pcm_write_position(&q);
   uint32_t ingest_started=upnp_mode?REG(TIMER_US):0;
   pcm_result result=upnp_mode?pcm_ingest_http(&q,http_format,packet,(size_t)n):
       pcm_ingest(&q,packet,(size_t)n);
   if(upnp_mode)upnp_record_ingest(REG(TIMER_US)-ingest_started);
   if(result==PCM_FORMAT_CHANGE){
    end_stream(STREAM_FORMAT_CHANGE);
    first=true;
    boundary=pcm_write_position(&q);
    result=upnp_mode?pcm_ingest_http(&q,http_format,packet,(size_t)n):
       pcm_ingest(&q,packet,(size_t)n);
   }
   if(result==PCM_OK){
    uint32_t arrival=REG(TIMER_US);
    if(first){
     stream_first_us=arrival;
     stream_frames=0;
     stream_max_gap_us=0;
     stream_end_reason=STREAM_OPEN;
     upnp_end=STREAM_OPEN;
     publish_stream(true,boundary);
    }else{
     uint32_t gap=arrival-last_pcm_us;
     if(gap>stream_max_gap_us)stream_max_gap_us=gap;
    }
    stream_frames+=q.received-before;
    stream_span_us=arrival-stream_first_us;
    stream_last_packet_tick_us=arrival;
    last_pcm_us=arrival;
   }else diagnostic_errors++;
  }else if(n<0)diagnostic_errors++;
  service_web_request();
#ifdef ENDPOINT_PI3_NATIVE
  endpoint_lan_yield();
#endif
  uint32_t now=REG(TIMER_US);
  bool blocked=q.configured&&cfg.disable_web_during_playback;
  if((!blocked||!was_blocked)&&(uint32_t)(now-last_web_tick)>=2000u){
   last_web_tick=now;
   was_blocked=blocked;
   shared_store(&web_tick,now);
   notify_cores();
  }
 }
fail:
 endpoint_core_failed(CORE_NETWORK,diagnostic_stage);
}
