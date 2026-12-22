#include "ip_store.h"
#include "runtime.h"
#include "w5500.h"
#include "web_page.h"
#ifndef SPI_CS
#define SPI_CS 1
#endif
/* Firmware property mailbox, only called from idle HTTP status.
 * After a timeout do not reuse the DMA-visible request buffer. */
static volatile uint32_t temp_msg[8] __attribute__((aligned(64)));
static bool temp_pending;
#define diagnostic_stage core_stage[CORE_WEB]
static uint64_t timer_ticks(void){uint64_t t;__asm__ volatile("mrs %0,cntpct_el0":"=r"(t));return t;}
static int temperature_mc(void){
 volatile uint32_t *mb=(volatile uint32_t *)(uintptr_t)0x3f00b880;
 uint64_t freq;__asm__ volatile("mrs %0,cntfrq_el0":"=r"(freq));
 if(!freq)return -1;
 uint64_t start=timer_ticks(),limit=freq/100;
 uint32_t token=(uint32_t)(uintptr_t)temp_msg|8u;
 if(!temp_pending){
  while(mb[14]&0x80000000u)if(timer_ticks()-start>=limit)return -1;
  temp_msg[0]=32;temp_msg[1]=0;temp_msg[2]=0x00030006;temp_msg[3]=8;
  temp_msg[4]=4;temp_msg[5]=0;temp_msg[6]=0;temp_msg[7]=0;
  __asm__ volatile("dc cvac, %0; dsb sy"::"r"(temp_msg):"memory");
  mb[8]=token;temp_pending=true;
 }
 while(timer_ticks()-start<limit){
  if(mb[6]&0x40000000u)continue;
  if(mb[0]!=token)continue;
  temp_pending=false;
  __asm__ volatile("dsb sy; dc ivac, %0; dsb sy"::"r"(temp_msg):"memory");
  if(temp_msg[1]==0x80000000u&&temp_msg[4]==0x80000008u&&temp_msg[5]==0&&temp_msg[6]<=150000)return (int)temp_msg[6];
  return -1;
 }
 return -1;
}
static wiz_transfer io;
static bool reg(uint16_t a,bool wr,uint8_t *b,size_t n){return io(0,a,5,wr,b,n);}
static bool w8(uint16_t a,uint8_t v){return reg(a,true,&v,1);}
static bool r8(uint16_t a,uint8_t *v){return reg(a,false,v,1);}
static bool r16(uint16_t a,uint16_t *v){uint8_t b[2];if(!reg(a,false,b,2))return false;*v=(uint16_t)(b[0]*256+b[1]);return true;}
static bool w16(uint16_t a,uint16_t v){uint8_t b[2]={v>>8,v};return reg(a,true,b,2);}
static bool cmd(uint8_t v){if(!w8(1,v))return false;for(unsigned i=0;i<1000;i++){if(!r8(1,&v))return false;if(!v)return true;}return false;}
static bool wait_state(uint8_t wanted){
 for(unsigned i=0;i<1000;i++){
  uint8_t state;
  if(!r8(3,&state))return false;
  if(state==wanted)return true;
  if(wanted==0x14 && state>=0x15 && state<=0x17)return true;
 }
 return false;
}
static bool listen(void){
 return cmd(0x10)&&wait_state(0)&&w8(2,0x1f)&&w8(0,1)&&w16(4,80)
     &&cmd(1)&&wait_state(0x13)&&cmd(2)&&wait_state(0x14);
}
static bool http_init(void){io=network_web_transfer;return listen();}
static size_t slen(const char *s){size_t n=0;while(s[n])n++;return n;}
static bool prefix(const char *s,const char *p){while(*p){if(*s++!=*p++)return false;}return true;}
static char *add(char *p,const char *s){while(*s)*p++=*s++;return p;}
static char *num(char *p,uint64_t v){char b[24];unsigned n=0;do{b[n++]=(char)('0'+v%10);v/=10;}while(v);while(n)*p++=b[--n];return p;}
static char *field(char *p,const char *key,uint64_t v){p=add(p,"\"");p=add(p,key);p=add(p,"\":");p=num(p,v);return add(p,",");}
#define HTTP_CHUNK 256u
#define HTTP_TIMEOUT_US 3000000u


static struct {
 char header[144];
 const uint8_t *body;
 size_t header_len, body_len, sent;
 bool waiting;
 enum endpoint_action action;
 endpoint_config next;
} response;
static char request[2048],status_body[4608];
static size_t request_len;
static uint32_t last_progress_us;
static bool connected,suspended;
static int cached_temperature=-1;

static void clear_connection(void){
 connected=false;
 request_len=0;
 response.header_len=0;
 response.waiting=false;
 response.action=HTTP_NONE;
}

static void reply(const char *type,const void *body,size_t n,bool ok){
 char *p=response.header;
 p=add(p,ok?"HTTP/1.1 200 OK\r\n":"HTTP/1.1 409 Conflict\r\n");
 p=add(p,"Connection: close\r\nCache-Control: no-store\r\nContent-Type: ");
 p=add(p,type);
 p=add(p,"\r\nContent-Length: ");
 p=num(p,n);
 p=add(p,"\r\n\r\n");
 response.header_len=(size_t)(p-response.header);
 response.body=body;
 response.body_len=n;
 response.sent=0;
 response.waiting=false;
}

static void reply_text(const char *message,bool ok){
 reply("text/plain",message,slen(message),ok);
}

static void send_step(bool streaming,uint32_t now){
 if(response.waiting){
  uint8_t ir;
  if(!r8(2,&ir))return;
  if(ir&0x08){if(w8(1,0x10))clear_connection();return;}
  if(!(ir&0x10))return;
  if(!w8(2,0x10))return;
  response.waiting=false;
  last_progress_us=now;
 }
 size_t total=response.header_len+response.body_len;
 if(response.sent==total){
  if(!w8(1,0x08))return;
  if(!streaming&&response.action!=HTTP_NONE)network_web_apply(response.action,&response.next);
  clear_connection();
  return;
 }
 const uint8_t *data;
 size_t n;
 if(response.sent<response.header_len){
  data=(const uint8_t *)response.header+response.sent;
  n=response.header_len-response.sent;
 }else{
  data=response.body+response.sent-response.header_len;
  n=total-response.sent;
 }
 if(n>HTTP_CHUNK)n=HTTP_CHUNK;
 uint16_t free,wr;
 if(!r16(0x20,&free)||free<n||!r16(0x24,&wr))return;
 if(!io(0,wr,6,true,(uint8_t *)data,n)||!w16(0x24,(uint16_t)(wr+n))||!w8(1,0x20)){
  if(w8(1,0x10))clear_connection();
  return;
 }
 response.sent+=n;
 response.waiting=true;
 last_progress_us=now;
}

static void reply_status(const endpoint_status *d){
 static const char *const end_reason[]={"none","idle_timeout","format_change","tcp_closed","upnp_stop","upnp_eof","upnp_timeout","upnp_error","upnp_uri_replaced","upnp_seek"};
 const endpoint_config *cfg=&d->config;
 char *p=status_body;uint64_t ticks,freq;__asm__ volatile("mrs %0,cntpct_el0":"=r"(ticks));__asm__ volatile("mrs %0,cntfrq_el0":"=r"(freq));
 p=add(p,d->audio.playing?"{\"playing\":true,":"{\"playing\":false,");
 p=add(p,"\"firmware\":\"" ENDPOINT_FIRMWARE_VERSION "\",");
 p=add(p,"\"firmware_build\":\"" ENDPOINT_BUILD_ID "\",");
 p=field(p,"uptime",freq?ticks/freq:0);
 p=field(p,"active_core_mask",d->core_mask);
 p=field(p,"audio_core",CORE_AUDIO);
 p=field(p,"web_core",CORE_WEB);
 p=field(p,"network_core",CORE_NETWORK);
 if(!d->streaming){
  diagnostic_stage=11;
  cached_temperature=temperature_mc();
  diagnostic_stage=10;
 }
 if(cached_temperature>=0)p=field(p,"temperature_mc",(unsigned)cached_temperature);
 else p=add(p,"\"temperature_mc\":null,");
 p=add(p,d->streaming?"\"streaming\":true,":"\"streaming\":false,");
 p=add(p,cfg->disable_web_during_playback?
     "\"disable_web_during_playback\":true,":"\"disable_web_during_playback\":false,");
 p=add(p,"\"upnp_failure\":\"");
 p=add(p,d->upnp.failure?d->upnp.failure:"none");
 p=add(p,"\",");
 p=field(p,"upnp_gapless_transitions",d->upnp.gapless_transitions);
 p=field(p,"upnp_next_uri_requests",d->upnp.next_uri_requests);
 p=field(p,"upnp_next_uri_accepted",d->upnp.next_uri_accepted);
 p=field(p,"upnp_next_uri_tick_us",d->upnp.next_uri_tick);
 p=field(p,"upnp_next_prefetch_tick_us",d->upnp.next_prefetch_tick);
 p=field(p,"upnp_next_ready_tick_us",d->upnp.next_ready_tick);
 p=field(p,"upnp_eof_tick_us",d->upnp.eof_tick);
 p=add(p,"\"upnp_next_state_at_eof\":\"");
 p=add(p,d->upnp.next_state_at_eof?d->upnp.next_state_at_eof:"none");
 p=add(p,"\",");
 p=field(p,"upnp_next_wav_ready",d->upnp.next_wav_ready);
 p=add(p,"\"upnp_next_wav_failure\":\"");
 p=add(p,d->upnp.next_wav_failure?d->upnp.next_wav_failure:"none");
 p=add(p,"\",");
 p=field(p,"upnp_http_status",d->upnp.http_status);
 p=field(p,"upnp_signature",d->upnp.signature);
 p=field(p,"upnp_wav_format",d->upnp.wav_format);
 p=field(p,"upnp_socket_state",d->upnp.socket_state);
 p=field(p,"upnp_wav_rate",d->upnp.wav_rate);
 p=field(p,"upnp_wav_channels",d->upnp.wav_channels);
 p=field(p,"upnp_wav_bits",d->upnp.wav_bits);
 p=field(p,"upnp_wav_align",d->upnp.wav_align);
 p=field(p,"upnp_wav_chunk",d->upnp.wav_chunk);
 p=field(p,"upnp_wav_chunk_size",d->upnp.wav_chunk_size);
 p=field(p,"upnp_tcp_empty_us",d->upnp.tcp_empty_us);
 p=field(p,"upnp_tcp_batch_wait_us",d->upnp.tcp_batch_wait_us);
 p=field(p,"upnp_pcm_backpressure_us",d->upnp.pcm_backpressure_us);
 p=field(p,"upnp_poll_us",d->upnp.poll_us);
 p=field(p,"upnp_control_us",d->upnp.control_us);
 p=field(p,"upnp_media_reg_us",d->upnp.media_reg_us);
 p=field(p,"upnp_media_read_us",d->upnp.media_read_us);
 p=field(p,"upnp_pcm_ingest_us",d->upnp.pcm_ingest_us);
 p=field(p,"upnp_soap_requests",d->upnp.soap_requests);
 p=field(p,"upnp_position_requests",d->upnp.position_requests);
 p=field(p,"upnp_position_acks",d->upnp.position_acks);
 p=field(p,"upnp_position_seconds",d->upnp.position_seconds);
 p=add(p,"\"upnp_position_peers\":[");
 bool first_peer=true;
 for(unsigned i=0;i<UPNP_POSITION_PEERS;i++){
  const upnp_position_peer *peer=&d->upnp.position_peers[i];
  if(!peer->requests)continue;
  if(!first_peer)*p++=',';
  first_peer=false;
  p=add(p,"{\"ip\":\"");
  for(int shift=24;shift>=0;shift-=8){
   if(shift<24)*p++='.';
   p=num(p,(peer->ip>>shift)&255u);
  }
  p=add(p,"\",");
  p=field(p,"requests",peer->requests);
  p=field(p,"acks",peer->acks);
  p=field(p,"last_tick_us",peer->tick);
  p=field(p,"seconds",peer->seconds);
  p[-1]='}';
 }
 p=add(p,"],\"upnp_media_host\":\"");
 for(int shift=24;shift>=0;shift-=8){
  if(shift<24)*p++='.';
  p=num(p,(d->upnp.media_ip>>shift)&255u);
 }
 p=add(p,"\",");
 p=field(p,"upnp_media_port",d->upnp.media_port);
 p=field(p,"upnp_control_faults",d->upnp.control_faults);
 p=field(p,"upnp_control_timeouts",d->upnp.control_timeouts);
 p=field(p,"upnp_event_requests",d->upnp.event_requests);
 p=field(p,"upnp_notify_sent",d->upnp.notify_sent);
 p=field(p,"upnp_notify_ok",d->upnp.notify_ok);
 p=field(p,"upnp_notify_errors",d->upnp.notify_errors);
 p=field(p,"upnp_set_uri_tick_us",d->upnp.set_uri_tick);
 p=field(p,"upnp_play_tick_us",d->upnp.play_tick);
 p=field(p,"upnp_stop_tick_us",d->upnp.stop_tick);
 p=field(p,"upnp_position_tick_us",d->upnp.position_tick);
 p=field(p,"upnp_stream_end_tick_us",d->upnp.stream_end_tick);
 p=add(p,"\"upnp_last_rejected_action\":\"");
 p=add(p,d->upnp.last_rejected_action);
 p=add(p,"\",");
 p=add(p,d->upnp_mode?"\"upnp_mode\":true,":"\"upnp_mode\":false,");
 p=add(p,d->output_enabled?"\"output_enabled\":true,":"\"output_enabled\":false,");
 p=field(p,"rate",d->format.rate);
 p=field(p,"bits",d->format.bits);
 p=field(p,"pcm_frames",d->pcm_frames);
 p=field(p,"stream_frames",d->stream_frames);
 p=field(p,"stream_span_us",d->stream_span_us);
 p=field(p,"stream_max_gap_us",d->stream_max_gap_us);
 p=field(p,"stream_last_packet_tick_us",d->stream_last_packet_tick_us);
 p=add(p,"\"stream_end_reason\":\"");
 p=add(p,end_reason[d->stream_end_reason]);
 p=add(p,"\",");
 p=field(p,"empty_queue_deadlines",d->audio.empty_queue_deadlines);
 p=field(p,"late_refills",d->audio.late_refills);
 p=field(p,"last_underrun_tick_us",d->audio.last_underrun_tick_us);
 p=field(p,"queue_samples",d->audio.queue_samples);
 p=field(p,"queue_first_frames",d->audio.queue_first_frames);
 p=field(p,"queue_last_frames",d->audio.queue_last_frames);
 p=field(p,"queue_min_frames",d->audio.queue_min_frames);
 p=field(p,"queue_max_frames",d->audio.queue_max_frames);
 p=field(p,"queue_sample_span_ms",d->audio.queue_sample_span_ms);
 p=field(p,"dma_wraps_observed",d->audio.dma_wraps_observed);
 p=field(p,"dma_poll_gaps_ge_lap",d->audio.dma_poll_gaps_ge_lap);
 p=field(p,"dma_max_poll_gap_us",d->audio.dma_max_poll_gap_us);
 p=field(p,"count",d->count);
 p=field(p,"capacity",PCM_CAPACITY);
 p=field(p,"prebuffer",cfg->prebuffer);
 p=field(p,"port",cfg->port);
 p=field(p,"tcp",cfg->tcp);
 p=field(p,"spi",250000000u/cfg->spi);
 uint8_t phy=d->phy;bool phy_ok=d->phy_ok;
#ifdef ENDPOINT_PI3_NATIVE
 p=add(p,"\"ethernet_mbps\":null,");
#else
 p=field(p,"ethernet_mbps",phy_ok&&(phy&1)?((phy&2)?100:10):0);
#endif
 p=add(p,"\"ethernet_full_duplex\":");
 p=add(p,phy_ok&&(phy&1)?((phy&4)?"true,":"false,"):"null,");
 p=field(p,"cs",SPI_CS);
 p=field(p,"packets",d->packets);
 p=field(p,"underruns",d->audio.underruns);
 p=field(p,"overruns",d->overruns);
 p=field(p,"errors",d->errors);
 p=field(p,"audio_starts",d->audio.starts);
 p=field(p,"audio_submissions",d->audio.submissions);
 p=field(p,"last_pcm_error",d->audio.last_pcm_error);
 p=field(p,"last_dma_error",d->audio.last_dma_error);
 p=field(p,"audio_refills_during_spi",0);
 p=field(p,"spi_audio_reads",d->spi_audio_reads);
 p=field(p,"spi_audio_read_bytes",d->spi_audio_read_bytes);
 p=field(p,"spi_audio_read_us",d->spi_audio_read_us);
 p=field(p,"spi_max_read_us",d->spi_max_read_us);
 p=field(p,"spi_dma_reads",d->spi_dma_reads);
 p=field(p,"spi_dma_fallbacks",d->spi_dma_fallbacks);
 p=field(p,"spi_dma_tx_cs",d->spi_dma_tx_cs);
 p=field(p,"spi_dma_rx_cs",d->spi_dma_rx_cs);
 p=field(p,"spi_dma_spi_cs",d->spi_dma_spi_cs);
 p=field(p,"spi_reverts",d->spi_reverts);
 p=field(p,"probe_run",d->probe_run);
 p=field(p,"probe_expected",d->probe_expected);
 p=field(p,"probe_unique",d->probe_unique);
 p=field(p,"probe_highest",d->probe_highest);
 p=field(p,"probe_missing",d->probe_expected-d->probe_unique);
 p=field(p,"probe_out_of_order",d->probe_out_of_order);
 p=field(p,"probe_duplicates",d->probe_duplicates);
 p=field(p,"rx",8);
 p=field(p,"block",cfg->block);
 p=field(p,"ip_storage_error",d->ip_storage_error);
 p=field(p,"storage_kind",d->storage_kind);
 p=field(p,"storage_phase",d->storage_phase);
 p=field(p,"storage_command",d->storage_command);
 p=field(p,"storage_irq",d->storage_irq);
 uint8_t ip[4];
 config_ip_bytes(cfg->ip,ip);
 p=add(p,"\"ip\":\"");
 for(unsigned i=0;i<4;i++){
  if(i)*p++='.';
  p=num(p,ip[i]);
 }
 p=add(p,"\"}");
 reply("application/json",status_body,(size_t)(p-status_body),true);
}

static const char *ip_save_error(unsigned error)
{
 switch(error){
  case IP_STORE_OFFLINE: return "Storage initialization failed. See storage_phase and storage_command under Copy diagnostics.";
  case IP_STORE_READ_FAILED: return "Could not read the boot device partition table.";
  case IP_STORE_WRONG_IMAGE: return "The boot device is missing Laminary's reserved IP storage area. Use the complete disk image.";
  case IP_STORE_NO_RECORD: return "Neither saved-address record could be read or verified.";
  case IP_STORE_WRITE_FAILED: return "The boot device rejected the address write.";
  case IP_STORE_VERIFY_FAILED: return "Could not verify the saved address. The address was not applied.";
  default: return "Could not save the address. Stop the sender and try again.";
 }
}

static void handle_request(void){
 endpoint_status snapshot;
 if(prefix(request,"GET / ")){
  reply("text/html; charset=utf-8",web_page,web_page_len,true);
  return;
 }
 if(!network_web_snapshot(&snapshot)){
  reply_text("Network service unavailable.",false);
  return;
 }
 const endpoint_config *cfg=&snapshot.config;
 if(prefix(request,"GET /status ")){
  reply_status(&snapshot);
 }else if(snapshot.streaming && prefix(request,"POST ")){
  reply_text("Stop playback before changing settings.",false);
 }else if(prefix(request,"POST /upnp?enabled=0 ")||prefix(request,"POST /upnp?enabled=1 ")){
  bool enable=prefix(request,"POST /upnp?enabled=1 ");
  bool ok=network_web_apply(enable?HTTP_UPNP_ON:HTTP_UPNP_OFF,cfg);
  reply_text(ok?(enable?"UPnP enabled":"Scream enabled"):"Could not change input mode.",ok);
 }else if(prefix(request,"POST /prebuffer?ms=")){
  const char *p=request+19;
  unsigned v=0;
  while(*p>='0'&&*p<='9'&&v<100)v=v*10+(unsigned)(*p++-'0');
  bool ok=v>=1&&v<=40&&*p==' ';
  if(ok){config_copy(&response.next,cfg);response.next.prebuffer=v;response.action=HTTP_CONFIG;}
  reply_text(ok?"OK (volatile)":"Startup buffer must be 1–40 ms.",ok);
 }else if(prefix(request,"POST /output?enabled=0 ")||prefix(request,"POST /output?enabled=1 ")){
  bool enable=prefix(request,"POST /output?enabled=1 ");
  response.action=enable?HTTP_OUTPUT_ON:HTTP_OUTPUT_OFF;
  reply_text(enable?"I2S enabled":"I2S disabled",true);
 }else if(prefix(request,"POST /command?")){
  bool ok=true;
  if(prefix(request+14,"reset=1 "))response.action=HTTP_RESET;
  else{
   config_copy(&response.next,cfg);
   ok=config_command(&response.next,request+14);
   if(ok&&prefix(request+14,"ip=")){
    bool saved=network_web_apply(HTTP_SAVE_IP,&response.next);
    if(saved){
     if(response.next.ip!=cfg->ip)response.action=HTTP_APPLY_IP;
     reply_text("Address saved.",true);
    }else{
     if(network_web_snapshot(&snapshot))reply_text(ip_save_error(snapshot.ip_storage_error),false);
     else reply_text("Storage status unavailable.",false);
    }
    return;
   }
   if(ok)response.action=HTTP_CONFIG;
  }
  reply_text(ok?"OK (volatile)":"Invalid setting.",ok);
 }else{
  reply_text("Unknown request.",false);
 }
}

static bool request_complete(void){
 for(size_t i=3;i<request_len;i++){
  if(request[i-3]=='\r'&&request[i-2]=='\n'&&request[i-1]=='\r'&&request[i]=='\n')return true;
 }
 return false;
}

static void http_poll(uint32_t now){
 uint8_t cr,sr;
 bool streaming=shared_load(&web_streaming)!=0;
 bool blocked=streaming&&shared_load(&web_disabled);
 if(blocked){
  if(!suspended&&r8(1,&cr)&&!cr&&w8(1,0x10)){clear_connection();suspended=true;}
  return;
 }
 suspended=false;
 if(!r8(1,&cr)||cr||!r8(3,&sr))return;
 if(sr==0){
  clear_connection();
  if(w8(2,0x1f)&&w8(0,1)&&w16(4,80))w8(1,1);
  return;
 }
 if(sr==0x13){w8(1,2);return;}
 if(sr!=0x17&&sr!=0x1c){clear_connection();return;}
 if(!connected){connected=true;last_progress_us=now;}
 if((uint32_t)(now-last_progress_us)>=HTTP_TIMEOUT_US){
  if(w8(1,0x10))clear_connection();
  return;
 }
 if(response.header_len){send_step(streaming,now);return;}
 uint16_t n,rd;
 if(!r16(0x26,&n)||!n){
  if(sr==0x1c&&w8(1,0x10))clear_connection();
  return;
 }
 if(n>HTTP_CHUNK)n=HTTP_CHUNK;
 if(request_len+n>=sizeof request){
  if(w8(1,0x10))clear_connection();
  return;
 }
 if(!r16(0x28,&rd)||!io(0,rd,7,false,(uint8_t *)request+request_len,n))return;
 if(!w16(0x28,(uint16_t)(rd+n))||!w8(1,0x40)){
  if(w8(1,0x10))clear_connection();
  return;
 }
 request_len+=n;
 request[request_len]=0;
 last_progress_us=now;
 if(request_complete())handle_request();
}

void web_main(void){
 diagnostic_stage=10;
 while(!shared_load(&core_ready[CORE_NETWORK])){
  if(shared_load(&core_fault[CORE_NETWORK]))endpoint_core_failed(CORE_WEB,12);
 }
 if(!http_init())endpoint_core_failed(CORE_WEB,12);
 shared_store(&core_ready[CORE_WEB],1);
 uint32_t last=shared_load(&web_tick);
 for(;;){
  uint32_t now=shared_load(&web_tick);
  if(now==last){wait_event();continue;}
  last=now;
  http_poll(now);
 }
}
