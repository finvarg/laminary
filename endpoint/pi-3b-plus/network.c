/* Minimal raw IPv4 endpoint for DWC2/LAN7800 bring-up. No W5500 register
 * emulation. Scream UDP, ARP, ICMP echo when idle, diagnostic UDP/4012. */
#include "lan.h"
#include "boottrace.h"
#include "runtime.h"
#include "native_tcp.h"
#include "native_web.h"
#include "native_upnp.h"
#include "native_bulk.h"
#include "audio_hw.h"
#include "pi3_power.h"
#define LOCAL_IP 0xc0a8014du
#define AUDIO_PORT 4011u
#define STATUS_PORT 4012u
#define VERSION "0.2.1"
#ifndef BUILD_ID
#define BUILD_ID "unversioned"
#endif
extern uint32_t boot_gate;
extern void native_start_audio(void);
extern void native_start_web(void);
static unsigned config_prebuffer=8,config_block=256,config_port=AUDIO_PORT;
uint32_t web_streaming,web_disabled,web_tick,audio_paused;
static uint32_t last_pcm,first_pcm,packets,max_gap,stream_frames,invalid,overrun;
static uint64_t total_packets;
static uint32_t sessions;
uint32_t audio_eof;
static bool media_ending;
static uint32_t media_empty_since;

static struct {
 uint32_t packets,frames,span,gap,rate,bits,dma_gap,queue_min,queue_max;
} last_full;
static uint32_t ip_id,arp_req,arp_resp;
static uint32_t igmp_tick;static unsigned igmp_reports;
static uint64_t boot_us;
static uint64_t timer64(void){
 uint32_t hi,lo;do{hi=MMIO(0x3f003008u);lo=TIMER;}while(hi!=MMIO(0x3f003008u));
 return ((uint64_t)hi<<32)|lo;
}
static uint8_t reply[1514];
static uint32_t sum16(const uint8_t *p,unsigned n,uint32_t sum){
 while(n>=2){sum+=be16(p);p+=2;n-=2;}if(n)sum+=(uint32_t)*p<<8;
 while(sum>>16)sum=(sum&0xffffu)+(sum>>16);
 return sum;
}
static uint16_t csum(const uint8_t *p,unsigned n){return (uint16_t)~sum16(p,n,0);}
static bool send_frame(unsigned n){return lan_send(reply,n);}
static void eth(const uint8_t *dest,uint16_t type){copy_bytes(reply,dest,6);copy_bytes(reply+6,lan_mac,6);put_be16(reply+12,type);}
static void ipv4(const uint8_t *dest,uint32_t dip,uint8_t protocol,unsigned payload){
 eth(dest,0x800);uint8_t *p=reply+14;
 p[0]=0x45;p[1]=0;put_be16(p+2,(uint16_t)(20+payload));put_be16(p+4,(uint16_t)ip_id++);
 put_be16(p+6,0x4000);p[8]=64;p[9]=protocol;put_be16(p+10,0);put_be32(p+12,LOCAL_IP);put_be32(p+16,dip);
 put_be16(p+10,csum(p,20));
}
static void igmp_poll(uint32_t now){
 /* IGMPv2 membership report for SSDP, with IPv4 Router Alert and TTL 1.
  * Two reports on mode entry, then refresh for snooping switches. */
 if(!upnp_enabled())return;
 unsigned interval=igmp_reports<2?1000000u:60000000u;
 if(igmp_reports&&(uint32_t)(now-igmp_tick)<interval)return;
 static const uint8_t group_mac[6]={1,0,0x5e,0x7f,0xff,0xfa};
 ipv4(group_mac,SSDP_IP,2,12);
 uint8_t *ip=reply+14;ip[0]=0x46;ip[8]=1;put_be16(ip+10,0);
 ip[20]=0x94;ip[21]=4;ip[22]=0;ip[23]=0;put_be16(ip+10,csum(ip,24));
 uint8_t *p=ip+24;p[0]=0x16;p[1]=0;put_be16(p+2,0);put_be32(p+4,SSDP_IP);put_be16(p+2,csum(p,8));
 if(send_frame(46)){igmp_reports++;igmp_tick=now;}
}
static bool arp_request(uint32_t ip){
 static const uint8_t broadcast[6]={255,255,255,255,255,255};
 eth(broadcast,0x806);put_be16(reply+14,1);put_be16(reply+16,0x800);
 reply[18]=6;reply[19]=4;put_be16(reply+20,1);copy_bytes(reply+22,lan_mac,6);put_be32(reply+28,LOCAL_IP);
 for(unsigned i=0;i<6;i++)reply[32+i]=0;put_be32(reply+38,ip);return send_frame(42);
}
static void arp(const uint8_t *f,unsigned n){
 if(n<42||be16(f+14)!=1||be16(f+16)!=0x800||f[18]!=6||f[19]!=4||be32(f+38)!=LOCAL_IP)return;
 if(upnp_enabled())upnp_arp(f+22,be32(f+28));
 if(be16(f+20)!=1)return;
 arp_req++;eth(f+22,0x806);copy_bytes(reply+14,f+14,8);put_be16(reply+20,2);
 copy_bytes(reply+22,lan_mac,6);put_be32(reply+28,LOCAL_IP);
 copy_bytes(reply+32,f+22,6);put_be32(reply+38,be32(f+28));if(send_frame(42))arp_resp++;
}
static bool publish(bool active){
 pending_stream.rate=audio_queue.format.rate;pending_stream.block=config_block;
 pending_stream.prebuffer=(audio_queue.format.rate*config_prebuffer+999u)/1000u;
 if(upnp_enabled()&&active){unsigned target=(audio_queue.format.rate*80u+999u)/1000u;if(target>PCM_CAPACITY/2)target=PCM_CAPACITY/2;pending_stream.prebuffer=target;}
 pending_stream.discard_to=pcm_write_position(&audio_queue);pending_stream.active=active;
 pending_stream.output=true;pending_stream.pause_supported=upnp_enabled();
 shared_store(&web_streaming,active);
 uint32_t seq=shared_load(&stream_generation)+1;
 shared_store(&stream_generation,seq);notify_cores();
 uint32_t t=TIMER;
 while(shared_load(&stream_ack)!=seq){
  if(shared_load(&core_fault[CORE_AUDIO])||(uint32_t)(TIMER-t)>10000u)return false;
 }
 return true;
}
static void stop_stream(void){
 bool stopped=publish(false);
 /* A tail datagram after stop must not destroy the last real measurement.
  * Capture its network and final DMA diagnostics before starting again. */
 if(audio_queue.format.rate&&stream_frames>=audio_queue.format.rate&&packets>1){
  audio_metrics m;audio_read_metrics(&m);
  last_full.packets=packets;last_full.frames=stream_frames;
  last_full.span=last_pcm-first_pcm;last_full.gap=max_gap;
  last_full.rate=audio_queue.format.rate;last_full.bits=audio_queue.format.bits;
  last_full.dma_gap=m.dma_max_poll_gap_us;last_full.queue_min=m.queue_min_frames;
  last_full.queue_max=m.queue_max_frames;
 }
 if(stopped)pcm_reset_format(&audio_queue);
 else audio_queue.configured=false;
}
static void ingest(const uint8_t *p,unsigned n){
 if(n<5||n>SCREAM_MAX||!shared_load(&core_ready[CORE_AUDIO])||shared_load(&core_fault[CORE_AUDIO])){invalid++;return;}
 if(shared_load(&stream_generation)!=shared_load(&stream_ack)){invalid++;return;}
 bool first=!audio_queue.configured;
 /* Ingest the first packet only after the audio consumer has acknowledged
  * the new stream and discarded the old one. Determine the header first. */
 uint32_t rate=(p[0]&128?44100u:48000u)*(p[0]&127u);
 uint16_t mask=(uint16_t)(p[3]|((uint16_t)p[4]<<8));
 if(!rate||rate>384000u||p[2]!=2||(p[1]!=16&&p[1]!=24&&p[1]!=32)||n==5||(n-5)%(2u*(p[1]/8u))){invalid++;return;}
 if(!first&&(audio_queue.format.rate!=rate||audio_queue.format.bits!=p[1]||audio_queue.format.mask!=mask)){
  stop_stream();if(audio_queue.configured){invalid++;return;}first=true;
 }
 if(first){
  audio_queue.format=(pcm_format){rate,p[1],p[2],mask};
  if(!publish(true)){invalid++;return;}
  first_pcm=TIMER;stream_frames=0;max_gap=0;packets=0;sessions++;
 }
 uint64_t before=audio_queue.received;
 pcm_result r=pcm_ingest(&audio_queue,p,n);
 if(r!=PCM_OK){if(r==PCM_FULL)overrun++;else invalid++;return;}
 uint32_t now=TIMER;if(!first&&now-last_pcm>max_gap)max_gap=now-last_pcm;
 last_pcm=now;stream_frames+=(uint32_t)(audio_queue.received-before);packets++;total_packets++;
}
static bool media_start(pcm_format format){
 if(audio_queue.configured||!shared_load(&core_ready[CORE_AUDIO])||shared_load(&core_fault[CORE_AUDIO]))return false;
 media_ending=false;media_empty_since=0;shared_store(&audio_eof,0);
 audio_queue.format=format;
 if(!publish(true))return false;
 first_pcm=TIMER;last_pcm=first_pcm;stream_frames=max_gap=packets=0;sessions++;
 return true;
}
static bool media_push(pcm_format format,const uint8_t *data,unsigned len){
 uint64_t before=audio_queue.received;
 if(pcm_ingest_http(&audio_queue,format,data,len)!=PCM_OK)return false;
 uint32_t now=TIMER;if(packets&&now-last_pcm>max_gap)max_gap=now-last_pcm;
 last_pcm=now;stream_frames+=(uint32_t)(audio_queue.received-before);packets++;total_packets++;
 return true;
}
static unsigned media_room(void){return PCM_CAPACITY-(unsigned)pcm_count(&audio_queue);}
static void media_stop(void){
 if(audio_queue.configured||shared_load(&web_streaming))stop_stream();
 shared_store(&audio_paused,0);shared_store(&audio_eof,0);media_ending=false;media_empty_since=0;
}
static void media_end(void){media_ending=true;}
static void media_drain(void){
 if(!media_ending||shared_load(&audio_paused))return;
 if(!shared_load(&audio_eof)){
  /* Complete the final DMA period only. For very short files, also
   * fill the initial DMA ring so the last real sample can be played. */
  unsigned count=(unsigned)pcm_count(&audio_queue);unsigned pad=(config_block-count%config_block)%config_block;
  audio_metrics m;audio_read_metrics(&m);
  if(!m.playing&&count+pad<pending_stream.prebuffer)pad=((pending_stream.prebuffer+config_block-1)/config_block)*config_block-count;
  if(pad>media_room())return;
  static const uint8_t zeros[PCM_HTTP_MAX]={0};unsigned frame=audio_queue.format.bits/4u;
  while(pad){unsigned n=PCM_HTTP_MAX/frame;if(n>pad)n=pad;if(pcm_ingest_http(&audio_queue,audio_queue.format,zeros,n*frame)!=PCM_OK)return;pad-=n;}
  shared_store(&audio_eof,1);
 }
 if(pcm_count(&audio_queue)){media_empty_since=0;return;}
 uint32_t now=TIMER;
 if(!media_empty_since){media_empty_since=now;return;}
 unsigned rate=audio_queue.format.rate;
 if(rate&&(uint32_t)(now-media_empty_since)>((audio_periods(rate)+2u)*config_block*1000000u/rate)){
  media_stop();
 }
}
static void media_poll(void){
 static _Alignas(64) uint8_t packet[PCM_HTTP_MAX];
 pcm_format format;
 unsigned count=(unsigned)pcm_count(&audio_queue);
 unsigned target=audio_queue.configured?(audio_queue.format.rate*120u+999u)/1000u:0;
 if(target>PCM_CAPACITY/2)target=PCM_CAPACITY/2;
 unsigned capacity=(!audio_queue.configured||count<=target)?PCM_HTTP_MAX:0;
 int n=upnp_poll(TIMER,packet,capacity,&format);
 if(n==UPNP_STOP||n==UPNP_URI_REPLACED||n==UPNP_SEEK){
  bool paused=shared_load(&audio_paused)!=0;
  media_stop();
  if(n==UPNP_SEEK)shared_store(&audio_paused,paused);
 }else if(n<0){
  if(n!=UPNP_EOF)invalid++;
  if(audio_queue.configured)media_end();
 }else if(n>0){
  if(audio_queue.configured&&audio_queue.format.rate!=format.rate)media_stop();
  if(!audio_queue.configured&&!media_start(format)){invalid++;return;}
  uint32_t start=TIMER;
  if(!media_push(format,packet,(unsigned)n)){invalid++;media_stop();return;}
  upnp_record_ingest(TIMER-start);
 }
 if(upnp_boundary_draining()&&audio_queue.configured)media_end();
 media_drain();
}
static char *str(char *p,const char *s){while(*s)*p++=*s++;return p;}
static char *num(char *p,uint64_t v){char b[24];unsigned n=0;do{b[n++]=(char)('0'+v%10u);v/=10u;}while(v);while(n)*p++=b[--n];return p;}
static char *status_end;
static char *field(char *p,const char *key,uint64_t value){
 size_t n=0;while(key[n])n++;
 if((size_t)(status_end-p)<n+25u)return p;
 p=str(p,"\"");p=str(p,key);p=str(p,"\":");p=num(p,value);return str(p,",");}
static char *string_field(char *p,const char *key,const char *v){
 unsigned n=0,m=0;while(key[n])n++;while(v[m])m++;
 if((size_t)(status_end-p)<n+m+8u)return p;
 p=str(p,"\"");p=str(p,key);p=str(p,"\":\"");p=str(p,v);return str(p,"\",");
}
static char *ip_field(char *p,const char *key,uint32_t ip){
 char b[16],*t=b;for(int i=3;i>=0;i--){t=num(t,(ip>>(8*i))&255u);if(i)*t++='.';}*t=0;return string_field(p,key,b);
}
static unsigned build_status(char *out,unsigned capacity){
 char *p=out;status_end=out+capacity;audio_metrics m;audio_read_metrics(&m);
 p=str(p,"{\"firmware\":\"" VERSION "\",\"firmware_build\":\"" BUILD_ID "\",\"circle\":false,");
 p=field(p,"prebuffer",config_prebuffer);p=field(p,"block",config_block);
 p=field(p,"port",config_port);p=field(p,"disable_web_during_playback",shared_load(&web_disabled));
 p=field(p,"streaming",audio_queue.configured);p=field(p,"playing",m.playing);
 p=field(p,"uptime",(timer64()-boot_us)/1000000u);
 p=field(p,"capacity",PCM_CAPACITY);
 p=field(p,"total_packets",total_packets);p=field(p,"pcm_frames",audio_queue.received);
 p=field(p,"pcm_emitted",audio_queue.emitted);p=field(p,"sessions",sessions);
 p=field(p,"full_packets",last_full.packets);p=field(p,"full_frames",last_full.frames);
 p=field(p,"full_span_us",last_full.span);p=field(p,"full_max_gap_us",last_full.gap);
 p=field(p,"full_rate",last_full.rate);p=field(p,"full_bits",last_full.bits);
 p=field(p,"full_dma_max_poll_gap_us",last_full.dma_gap);
 p=field(p,"full_queue_min",last_full.queue_min);p=field(p,"full_queue_max",last_full.queue_max);
 p=field(p,"usb_rx_zero",usb_diag.rx_zero);p=field(p,"audio_errors",m.errors);
 p=field(p,"stage",usb_diag.stage);p=field(p,"root_port",usb_diag.root_port);
 p=field(p,"hub1",usb_diag.hub1);p=field(p,"hub2",usb_diag.hub2);p=field(p,"lan_id",usb_diag.lan_id);
 p=field(p,"last_hcint",usb_diag.last_irq);p=field(p,"last_hctsiz",usb_diag.last_size);
 p=field(p,"usb_rx_complete",usb_diag.rx_complete);p=field(p,"usb_rx_nak",usb_diag.rx_nak);
 p=field(p,"usb_rx_errors",usb_diag.rx_errors);p=field(p,"usb_tx_complete",usb_diag.tx_complete);
 p=field(p,"usb_tx_errors",usb_diag.tx_errors);p=field(p,"usb_rx_max_us",usb_diag.rx_max_us);
 p=field(p,"eth_frames",lan_rx_frames);p=field(p,"eth_invalid",lan_rx_bad);p=field(p,"tx_busy",lan_tx_busy);
 p=field(p,"packets",packets);p=field(p,"rate",audio_queue.format.rate);p=field(p,"bits",audio_queue.format.bits);
 p=field(p,"stream_frames",stream_frames);p=field(p,"stream_span_us",last_pcm-first_pcm);p=field(p,"stream_max_gap_us",max_gap);
 p=field(p,"errors",invalid);p=field(p,"overruns",overrun);p=field(p,"count",pcm_count(&audio_queue));
 p=field(p,"audio_starts",m.starts);p=field(p,"audio_submissions",m.submissions);p=field(p,"underruns",m.underruns);
 p=field(p,"late_refills",m.late_refills);p=field(p,"dma_max_poll_gap_us",m.dma_max_poll_gap_us);
 p=field(p,"audio_core_fault",shared_load(&core_fault[CORE_AUDIO]));p=field(p,"active_core_mask",(shared_load(&core_ready[CORE_NETWORK])?1u:0u)|(shared_load(&core_ready[CORE_AUDIO])?2u:0u)|(shared_load(&core_ready[CORE_WEB])?4u:0u));
 /* Extended fields follow the original UDP diagnostics so a short status
  * datagram preserves the critical fields. HTTP has the full snapshot. */
 p=field(p,"usb_pace_us",usb_pace_us);p=field(p,"usb_rx_zero_active",usb_diag.rx_zero_active);
 p=field(p,"usb_rx_nak_active",usb_diag.rx_nak_active);
 p=field(p,"temperature_mc",shared_load(&web_temperature));
 p=field(p,"phy_status",lan_phy_status);p=field(p,"arp_requests",arp_req);p=field(p,"arp_responses",arp_resp);
 p=field(p,"power_wifi",pi3_power.wifi);p=field(p,"power_bluetooth",pi3_power.bluetooth);
 p=field(p,"power_uart0",pi3_power.uart0);p=field(p,"power_uart1",pi3_power.uart1);
 p=field(p,"power_i2c1",pi3_power.i2c1);p=field(p,"power_spi",pi3_power.spi);
 p=field(p,"power_hdmi",pi3_power.hdmi);p=field(p,"power_composite",pi3_power.composite);
 p=field(p,"clock_v3d",pi3_power.v3d);p=field(p,"clock_h264",pi3_power.h264);p=field(p,"clock_isp",pi3_power.isp);p=field(p,"power_usb",pi3_power.usb);
 p=field(p,"hub1_ports",usb_diag.hub1_ports);p=field(p,"hub2_ports",usb_diag.hub2_ports);
 p=field(p,"hub1_power_mode",usb_diag.hub1_power_mode);p=field(p,"hub2_power_mode",usb_diag.hub2_power_mode);
 p=field(p,"hub1_power_mask",usb_diag.hub1_power_mask);p=field(p,"hub2_power_mask",usb_diag.hub2_power_mask);
 p=field(p,"hub1_known_mask",usb_diag.hub1_known_mask);p=field(p,"hub2_known_mask",usb_diag.hub2_known_mask);
 upnp_diagnostics u;upnp_get_diagnostics(&u);
 p=field(p,"upnp_mode",upnp_enabled());p=field(p,"upnp_state",upnp_get_state());
 p=string_field(p,"upnp_failure",u.failure?u.failure:"none");
 p=field(p,"upnp_gapless_transitions",u.gapless_transitions);p=field(p,"upnp_next_uri_requests",u.next_uri_requests);
 p=field(p,"upnp_next_uri_accepted",u.next_uri_accepted);p=field(p,"upnp_next_uri_tick_us",u.next_uri_tick);
 p=field(p,"upnp_next_prefetch_tick_us",u.next_prefetch_tick);p=field(p,"upnp_next_ready_tick_us",u.next_ready_tick);p=field(p,"upnp_eof_tick_us",u.eof_tick);
 p=string_field(p,"upnp_next_state_at_eof",u.next_state_at_eof?u.next_state_at_eof:"none");
 p=field(p,"upnp_next_wav_ready",u.next_wav_ready);p=string_field(p,"upnp_next_wav_failure",u.next_wav_failure?u.next_wav_failure:"none");
 p=field(p,"upnp_http_status",u.http_status);p=field(p,"upnp_redirects",u.http_redirects);p=field(p,"upnp_redirect_status",u.http_redirect_status);
 p=field(p,"upnp_signature",u.signature);p=field(p,"upnp_wav_format",u.wav_format);p=field(p,"upnp_socket_state",u.socket_state);
 p=field(p,"upnp_wav_rate",u.wav_rate);p=field(p,"upnp_wav_channels",u.wav_channels);p=field(p,"upnp_wav_bits",u.wav_bits);
 p=field(p,"upnp_wav_align",u.wav_align);p=field(p,"upnp_wav_chunk",u.wav_chunk);p=field(p,"upnp_wav_chunk_size",u.wav_chunk_size);p=field(p,"upnp_wav_size_adjusted",u.wav_size_adjusted);
 p=field(p,"upnp_tcp_empty_us",u.tcp_empty_us);p=field(p,"upnp_tcp_batch_wait_us",u.tcp_batch_wait_us);p=field(p,"upnp_pcm_backpressure_us",u.pcm_backpressure_us);
 p=field(p,"upnp_poll_us",u.poll_us);p=field(p,"upnp_control_us",u.control_us);p=field(p,"upnp_media_reg_us",u.media_reg_us);p=field(p,"upnp_media_read_us",u.media_read_us);p=field(p,"upnp_pcm_ingest_us",u.pcm_ingest_us);
 p=field(p,"upnp_soap_requests",u.soap_requests);p=field(p,"upnp_position_requests",u.position_requests);p=field(p,"upnp_position_acks",u.position_acks);p=field(p,"upnp_position_seconds",u.position_seconds);
 if(status_end-p>512){
  p=str(p,"\"upnp_position_peers\":[");
  bool first=true;for(unsigned i=0;i<UPNP_POSITION_PEERS;i++)if(u.position_peers[i].requests){
   if(!first)*p++=',';first=false;*p++='{';
   p=ip_field(p,"ip",u.position_peers[i].ip);p=field(p,"requests",u.position_peers[i].requests);p=field(p,"acks",u.position_peers[i].acks);p=field(p,"tick_us",u.position_peers[i].tick);p=field(p,"seconds",u.position_peers[i].seconds);p--;*p++='}';
  }p=str(p,"],");
 }
 p=ip_field(p,"upnp_media_host",u.media_ip);p=field(p,"upnp_media_port",u.media_port);
 p=field(p,"upnp_control_faults",u.control_faults);p=field(p,"upnp_control_timeouts",u.control_timeouts);p=field(p,"upnp_event_requests",u.event_requests);
 p=field(p,"upnp_notify_sent",u.notify_sent);p=field(p,"upnp_notify_ok",u.notify_ok);p=field(p,"upnp_notify_errors",u.notify_errors);
 p=field(p,"upnp_set_uri_tick_us",u.set_uri_tick);p=field(p,"upnp_play_tick_us",u.play_tick);p=field(p,"upnp_stop_tick_us",u.stop_tick);
 p=field(p,"upnp_position_tick_us",u.position_tick);p=field(p,"upnp_stream_end_tick_us",u.stream_end_tick);
 p=string_field(p,"upnp_last_rejected_action",u.last_rejected_action);
 p=field(p,"upnp_data_bytes",u.data_bytes);p=field(p,"upnp_native_tcp_rx_bytes",ns_rx_bytes);p=field(p,"upnp_tcp_retries",ns_retransmissions);
 p--;*p++='}';
 return (unsigned)(p-out);
}
static void status_packet(const uint8_t *f,uint32_t source,unsigned sport){
 unsigned len=build_status((char *)reply+42,sizeof reply-42);
 ipv4(f+6,source,17,len+8);
 put_be16(reply+34,STATUS_PORT);put_be16(reply+36,(uint16_t)sport);put_be16(reply+38,(uint16_t)(len+8));put_be16(reply+40,0);
 (void)send_frame(len+42);
}
static bool udp_output(const uint8_t *mac,uint32_t ip,unsigned src,unsigned dst,const char *body,unsigned n){
 if(n>1472)return false;ipv4(mac,ip,17,n+8);
 put_be16(reply+34,(uint16_t)src);put_be16(reply+36,(uint16_t)dst);put_be16(reply+38,(uint16_t)(n+8));put_be16(reply+40,0);copy_bytes(reply+42,(const uint8_t *)body,n);return send_frame(n+42);
}
static bool tcp_output(const uint8_t mac[6],uint32_t destination,const uint8_t *segment,unsigned length){
 if(length<20||length>1480)return false;
 ipv4(mac,destination,6,length);
 copy_bytes(reply+34,segment,length);
 uint32_t pseudo=(LOCAL_IP>>16)+(LOCAL_IP&0xffffu)+(destination>>16)+(destination&0xffffu)+6u+length;
 put_be16(reply+50,(uint16_t)~sum16(reply+34,length,pseudo));
 return send_frame(34+length);
}
static bool web_apply(unsigned action,unsigned value){
 if(audio_queue.configured||shared_load(&web_streaming)||upnp_active())return false;
 switch(action){
 case WEB_ACTION_UPNP:
  if(value>1)return false;
  if(value==upnp_enabled())return true;
  if(!lan_ssdp(value!=0))return false;
  igmp_reports=0;upnp_enable(value!=0);return true;
 case WEB_ACTION_BUFFER:if(value<1||value>40)return false;config_prebuffer=value;return true;
 case WEB_ACTION_BLOCK:if(value!=64&&value!=128&&value!=256)return false;config_block=value;return true;
 case WEB_ACTION_PORT:if(!value||value>65535||value==80||value==STATUS_PORT||value==UPNP_PORT||value==1900)return false;config_port=value;return true;
 case WEB_ACTION_USB_PACE:if(value!=0&&value!=125&&value!=250&&value!=1000)return false;usb_pace_us=value;return true;
 case WEB_ACTION_RESET:if(value!=1)return false;total_packets=0;invalid=0;overrun=0;
  shared_store(&audio_reset_generation,shared_load(&audio_reset_generation)+1);notify_cores();return true;
 case WEB_ACTION_DISABLE:if(value>1)return false;shared_store(&web_disabled,value);return true;
 default:return false;
 }
}
static void frame(const uint8_t *f,unsigned n){
 if(n<14)return;
 uint16_t type=be16(f+12);
 if(type==0x806){arp(f,n);return;}
 if(type!=0x800||n<34)return;
 const uint8_t *ip=f+14;
 unsigned h=(ip[0]&15u)*4,total=be16(ip+2);
 if((ip[0]>>4)!=4||h<20||h>total||total>n-14||(be32(ip+16)!=LOCAL_IP&&!(upnp_enabled()&&be32(ip+16)==SSDP_IP&&ip[9]==17))||
    (be16(ip+6)&0x3fffu)||sum16(ip,h,0)!=0xffffu)return;
 const uint8_t *p=ip+h;unsigned len=total-h;uint32_t source=be32(ip+12);
 if(ip[9]==17&&len>=8&&be16(p+4)==len){
  uint32_t pseudo=(source>>16)+(source&0xffffu)+(be32(ip+16)>>16)+(be32(ip+16)&0xffffu)+17u+len;
  unsigned port=be16(p+2);
  if(be16(p+6)&&(port==config_port?bulk_ip_sum(p,len,pseudo):sum16(p,len,pseudo))!=0xffffu)return;
  if(upnp_enabled()&&port==1900){upnp_ssdp(f+6,source,be16(p),p+8,len-8);return;}
  if(be32(ip+16)!=LOCAL_IP)return;
  if(!upnp_enabled()&&port==config_port){ingest(p+8,len-8);return;}
  if(port==STATUS_PORT&&!audio_queue.configured&&len==14&&p[8]=='s'&&p[9]=='t'&&p[10]=='a'&&p[11]=='t'&&p[12]=='u'&&p[13]=='s')
   status_packet(f,source,be16(p));
 }
 if(ip[9]==6&&len>=20&&(upnp_enabled()||(!audio_queue.configured||!shared_load(&web_disabled)))){
  uint32_t pseudo=(source>>16)+(source&0xffffu)+(LOCAL_IP>>16)+(LOCAL_IP&0xffffu)+6u+len;
  if((upnp_enabled()?bulk_ip_sum(p,len,pseudo):sum16(p,len,pseudo))==0xffffu){
   unsigned dest=be16(p+2);
   if(dest==80&&(!audio_queue.configured||!shared_load(&web_disabled)))tcp_receive(f+6,source,p,len,TIMER);
   else if(upnp_enabled())upnp_tcp(f+6,source,p,len,TIMER);
  }
 }
 if(ip[9]==1&&!audio_queue.configured&&len>=8&&len<=1480&&p[0]==8&&p[1]==0&&sum16(p,len,0)==0xffffu){
  ipv4(f+6,source,1,len);copy_bytes(reply+34,p,len);reply[34]=0;
  put_be16(reply+36,0);put_be16(reply+36,csum(reply+34,len));(void)send_frame(34+len);
 }
}
void native_main(void){
 boot_us=timer64();core_stage[CORE_NETWORK]=1;
 boottrace_start();
 /* One long green flash proves our kernel has reached C entry. */
 stage_led(true);sleep_us(600000);stage_led(false);sleep_us(250000);
 if(!lan_init()){
  boottrace_note("FAIL stage/irq",usb_diag.stage,usb_diag.last_irq);
  boottrace_note("size/root",usb_diag.last_size,usb_diag.root_port);
  boottrace_note("chip/lan",usb_diag.chip,usb_diag.lan_id);
  boottrace_finish();
  stage_failure(usb_diag.stage);
 }
 boottrace_note("LAN_INIT phy/id",lan_phy_status,usb_diag.lan_id);
 /* All critical LAN/USB firmware requests have already completed. */
 pi3_power_init(usb_diag.board_revision);
 tcp_init(tcp_output,build_status,web_apply);
 upnp_init(tcp_output,udp_output,arp_request);
 shared_store(&web_disabled,1);shared_store(&core_ready[CORE_NETWORK],1);
 /* Two long flashes indicate the network driver completed init. */
 stage_led(true);sleep_us(400000);stage_led(false);sleep_us(200000);
 stage_led(true);sleep_us(400000);stage_led(false);
 shared_store(&boot_gate,1);native_start_audio();native_start_web();
 uint32_t t=TIMER;
 while(!shared_load(&core_ready[CORE_AUDIO])&&(uint32_t)(TIMER-t)<1000000u){}
 core_stage[CORE_NETWORK]=7;
 /* Final diagnostic checkpoint BEFORE enabling MAC RX and USB reception. */
 boottrace_checkpoint("CORES_READY RX_NOT_ARMED",lan_phy_status,
  (shared_load(&core_ready[CORE_AUDIO])?2u:0u)|(shared_load(&core_ready[CORE_WEB])?4u:0u)|1u);
 if(!lan_start()){
  uint32_t hc,irq,size;usb_rx_regs(&hc,&irq,&size);
  boottrace_checkpoint("RX_ARM_FAIL HCCHAR/IRQ",hc,irq);
  boottrace_finish();stage_failure(10);
 }
 bool was_blocked=false,trace_done=false;
 uint32_t trace_start=TIMER;
 for(;;){
  if(!upnp_enabled()&&audio_queue.configured&&(uint32_t)(TIMER-last_pcm)>=250000u)stop_stream();
  uint8_t *f;int n=lan_poll(&f,audio_queue.configured||upnp_active());
  if(n>0){frame(f,(unsigned)n);lan_release();}
  if(!trace_done){
   if(audio_queue.configured||total_packets){boottrace_finish();trace_done=true;}
   else if((uint32_t)(TIMER-trace_start)>=8000000u){
    uint32_t hc,irq,size;usb_rx_regs(&hc,&irq,&size);
    boottrace_runtime(usb_diag.rx_complete,usb_diag.rx_zero,lan_rx_frames,lan_tx_frames,usb_diag.rx_errors,usb_diag.tx_errors,irq,size,hc,lan_phy_status,arp_req,arp_resp,usb_diag.tx_complete);
    trace_done=true;
   }
  }
  bool blocked=audio_queue.configured&&shared_load(&web_disabled);
  if(blocked&&!was_blocked)tcp_abort_all();
  if(!blocked)tcp_poll(TIMER);
  if(upnp_enabled()){media_poll();igmp_poll(TIMER);}
  was_blocked=blocked;
 }
}
