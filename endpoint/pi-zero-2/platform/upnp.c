#include "upnp.h"
#include "config.h"
#include "runtime.h"

enum { MEDIA_A=0, DISCOVERY=2, CONTROL=3, EVENTS=4, REPLY=5, MEDIA_B=6, CONTROL_PORT=49152 };
enum { TCP_NO_DELAYED_ACK=0x20 };
enum { CLOSE=0x10, OPEN=1, LISTEN=2, CONNECT=4, SEND=0x20, RECEIVE=0x40 };
static wiz_transfer io;
static uint32_t timer_us(void){
 return *(volatile uint32_t *)(uintptr_t)0x3f003004u;
}
static uint32_t address;
static bool enabled;
static const char device[]="urn:schemas-upnp-org:device:MediaRenderer:1";
static const char transport[]="urn:schemas-upnp-org:service:AVTransport:1";
static const char connection[]="urn:schemas-upnp-org:service:ConnectionManager:1";
static char uuid[48];
#define RENDERING_CONTROL "urn:schemas-upnp-org:service:RenderingControl:1"
static const char rendering[]=RENDERING_CONTROL;
static const char *const discovery_types[]={device,transport,connection,rendering,"upnp:rootdevice",uuid};
static uint8_t search_peer[6];
static unsigned search_mask, announcement_index;
static uint32_t last_announcement;
static const char sink[]="http-get:*:audio/wav:*,http-get:*:audio/x-wav:*";

static char request[4096], response[13312];

static size_t request_len, response_len, response_offset;
static uint32_t control_progress, last_control_poll;


static bool start_pending, control_sending, control_closing, seek_pending;
static int stop_pending;




static uint32_t seek_frame, range_start, range_end, track_read_start;


static upnp_position_peer position_peers[UPNP_POSITION_PEERS];
static upnp_position_peer *response_peer;
static struct {
 uint32_t soap_requests, position_requests, position_acks, position_seconds;
 uint32_t faults, timeouts, events, notify_sent, notify_ok, notify_errors;
 uint32_t set_uri_tick, play_tick, stop_tick, position_tick, stream_end_tick;
 char rejected[48];
} control_stats;
enum wait_kind { WAIT_NONE, WAIT_TCP, WAIT_BATCH, WAIT_PCM };
enum { HEADERS, RIFF, CHUNK, FORMAT, SKIP, SAMPLES };
typedef struct {
 unsigned socket, media_state, bits, header_size, redirects;
 uint8_t host[4];
 uint16_t port;
 char uri[1024], track_uri[1536], track_metadata[4096], media_header[2048];
 uint32_t remaining, media_rate, duration_frames, track_duration, wav_offset, pcm_data_start;
 uint32_t position_base_frames, media_progress, media_poll_tick, chunk_size;
 enum wait_kind media_wait;
 bool playing, media_request_sent, range_advertised, range_inflight, eof_recorded;
 upnp_diagnostics diagnostics;
} media_stream;
static media_stream streams[2];
static media_stream *current=&streams[0], *queued=&streams[1];
static bool queued_pending, queued_failed, transition_wait;
static uint32_t gapless_transitions, queued_poll_tick, transition_tick;
static uint32_t next_uri_requests, next_uri_accepted, next_uri_tick, next_prefetch_tick, next_ready_tick, eof_tick;
static const char *next_state_at_eof;


static void account_media_wait(media_stream *stream,uint32_t now){
 uint32_t elapsed=now-stream->media_poll_tick;
 if(stream->media_wait==WAIT_TCP)stream->diagnostics.tcp_empty_us+=elapsed;
 else if(stream->media_wait==WAIT_BATCH)stream->diagnostics.tcp_batch_wait_us+=elapsed;
 else if(stream->media_wait==WAIT_PCM)stream->diagnostics.pcm_backpressure_us+=elapsed;
 stream->media_wait=WAIT_NONE;
 stream->media_poll_tick=now;
}

void upnp_get_diagnostics(upnp_diagnostics *out){
 out->gapless_transitions=gapless_transitions;
 out->next_uri_requests=next_uri_requests;
 out->next_uri_accepted=next_uri_accepted;
 out->next_uri_tick=next_uri_tick;
 out->next_prefetch_tick=next_prefetch_tick;
 out->next_ready_tick=next_ready_tick;
 out->eof_tick=eof_tick;
 out->next_state_at_eof=next_state_at_eof;
 out->next_wav_ready=queued->playing&&queued->media_state==SAMPLES;
 out->next_wav_failure=queued->diagnostics.failure;
 out->failure=current->diagnostics.failure;
 out->http_status=current->diagnostics.http_status;
 out->signature=current->diagnostics.signature;
 out->wav_format=current->diagnostics.wav_format;
 out->socket_state=current->diagnostics.socket_state;
 out->wav_rate=current->diagnostics.wav_rate;
 out->wav_channels=current->diagnostics.wav_channels;
 out->wav_bits=current->diagnostics.wav_bits;
 out->wav_align=current->diagnostics.wav_align;
 out->wav_chunk=current->diagnostics.wav_chunk;
 out->wav_chunk_size=current->diagnostics.wav_chunk_size;
 out->tcp_empty_us=current->diagnostics.tcp_empty_us;
 out->tcp_batch_wait_us=current->diagnostics.tcp_batch_wait_us;
 out->pcm_backpressure_us=current->diagnostics.pcm_backpressure_us;
 out->poll_us=current->diagnostics.poll_us;
 out->control_us=current->diagnostics.control_us;
 out->media_reg_us=current->diagnostics.media_reg_us;
 out->media_read_us=current->diagnostics.media_read_us;
 out->pcm_ingest_us=current->diagnostics.pcm_ingest_us;
 out->soap_requests=control_stats.soap_requests;
 out->position_requests=control_stats.position_requests;
 out->position_acks=control_stats.position_acks;
 out->position_seconds=control_stats.position_seconds;
 out->control_faults=control_stats.faults;
 out->control_timeouts=control_stats.timeouts;
 out->event_requests=control_stats.events;
 out->notify_sent=control_stats.notify_sent;
 out->notify_ok=control_stats.notify_ok;
 out->notify_errors=control_stats.notify_errors;
 out->set_uri_tick=control_stats.set_uri_tick;
 out->play_tick=control_stats.play_tick;
 out->stop_tick=control_stats.stop_tick;
 out->position_tick=control_stats.position_tick;
 out->stream_end_tick=control_stats.stream_end_tick;
 out->media_ip=((uint32_t)current->host[0]<<24)|((uint32_t)current->host[1]<<16)|((uint32_t)current->host[2]<<8)|current->host[3];
 out->media_port=current->port;
 for(unsigned i=0;i<UPNP_POSITION_PEERS;i++)out->position_peers[i]=position_peers[i];
 for(unsigned i=0;i<sizeof control_stats.rejected;i++)out->last_rejected_action[i]=control_stats.rejected[i];
}

static bool position_response, subscription_response;

static bool is_paused(void){return shared_load(&audio_paused)!=0;}
static void set_paused(bool paused){shared_store(&audio_paused,paused);}
static struct {
 bool active, pending, armed;
 uint32_t renewed, timeout, seq, deadline;
 unsigned phase, last_state;
 uint8_t ip[4];
 uint16_t port;
 char path[256], sid[42];
} subscription;


static size_t length(const char *s){size_t n=0;while(s[n])n++;return n;}
static char *append(char *out,const char *s){while(*s)*out++=*s++;*out=0;return out;}
static char *number(char *out,unsigned value){
 char digits[10];unsigned n=0;
 do{digits[n++]=(char)('0'+value%10);value/=10;}while(value);
 while(n)*out++=digits[--n];
 *out=0;return out;
}
static char *timestamp(char *out,unsigned seconds){
 unsigned hours=seconds/3600;
 if(hours<10)*out++='0';
 out=number(out,hours);
 *out++=':';
 unsigned minutes=seconds/60%60;
 *out++=(char)('0'+minutes/10);*out++=(char)('0'+minutes%10);
 *out++=':';
 seconds%=60;
 *out++=(char)('0'+seconds/10);*out++=(char)('0'+seconds%10);
 *out=0;
 return out;
}
static bool starts(const char *s,const char *prefix){
 while(*prefix)if(*prefix++!=*s++)return false;
 return true;
}
static const char *find(const char *s,const char *needle){
 for(;*s;s++)if(starts(s,needle))return s;
 return 0;
}
static unsigned lower(unsigned c){return c>='A'&&c<='Z'?c+32:c;}
static const char *header(const char *s,const char *name){
 while((s=find(s,"\r\n"))){
  s+=2;
  if(*s=='\r'||!*s)return 0;
  size_t i=0;
  while(name[i]&&lower((unsigned char)s[i])==lower((unsigned char)name[i]))i++;
  if(!name[i]&&s[i]==':'){
   s+=i+1;while(*s==' '||*s=='\t')s++;
   return s;
  }
 }
 return 0;
}
static bool reg(unsigned socket,uint16_t a,bool wr,uint8_t *p,size_t n){
 if(socket!=current->socket)return io(0,a,(uint8_t)(socket*4+1),wr,p,n);
 uint32_t started=timer_us();
 bool ok=io(0,a,(uint8_t)(socket*4+1),wr,p,n);
 current->diagnostics.media_reg_us+=(uint32_t)(timer_us()-started);
 return ok;
}
static uint8_t get8(unsigned s,uint16_t a){uint8_t v=0;reg(s,a,false,&v,1);return v;}
static bool put8(unsigned s,uint16_t a,uint8_t v){return reg(s,a,true,&v,1);}
static upnp_position_peer *record_position_peer(uint32_t now,unsigned seconds){
 uint8_t ip[4];
 if(!reg(CONTROL,0x0c,false,ip,sizeof ip))return 0;
 uint32_t address=((uint32_t)ip[0]<<24)|((uint32_t)ip[1]<<16)|((uint32_t)ip[2]<<8)|ip[3];
 unsigned index=0;
 for(unsigned i=0;i<UPNP_POSITION_PEERS;i++){
  if(position_peers[i].ip==address){index=i;break;}
  if(!position_peers[i].requests||now-position_peers[i].tick>now-position_peers[index].tick)index=i;
 }
 upnp_position_peer *peer=&position_peers[index];
 if(peer->ip!=address){peer->ip=address;peer->requests=peer->acks=0;}
 peer->requests++;peer->tick=now;peer->seconds=seconds;
 return peer;
}
static bool put16(unsigned s,uint16_t a,uint16_t v){
 uint8_t b[]={v>>8,v};return reg(s,a,true,b,2);
}
static unsigned get16(unsigned s,uint16_t a){
 uint8_t b[2];if(!reg(s,a,false,b,2))return 0;
 return (unsigned)b[0]*256+b[1];
}
static unsigned available(unsigned s){
 unsigned a=get16(s,0x26),b=get16(s,0x26);return a==b?a:0;
}
static bool command(unsigned s,uint8_t cmd){
 if(!put8(s,1,cmd))return false;
 for(unsigned i=0;i<1000;i++)if(!get8(s,1))return true;
 return false;
}
static bool open_socket(unsigned s,uint8_t mode,uint16_t local_port){
 return command(s,CLOSE)&&put8(s,2,0xff)&&put8(s,0,mode)
     &&put16(s,4,local_port)&&command(s,OPEN);
}
static bool send_data(unsigned s,const char *data,size_t n){
 if(get16(s,0x20)<n)return false;
 unsigned wr=get16(s,0x24);
 return io(0,(uint16_t)wr,(uint8_t)(4*s+2),true,(uint8_t *)data,n)
     &&put16(s,0x24,(uint16_t)(wr+n))&&command(s,SEND);
}
static bool read_data(unsigned s,uint8_t *data,size_t n){
 unsigned rd=get16(s,0x28);
 return io(0,(uint16_t)rd,(uint8_t)(4*s+3),false,data,n)
     &&put16(s,0x28,(uint16_t)(rd+n))&&command(s,RECEIVE);
}
static char *url(char *p){
 uint8_t ip[4];config_ip_bytes(address,ip);
 p=append(p,"http://");
 for(unsigned i=0;i<4;i++){if(i)p=append(p,".");p=number(p,ip[i]);}
 return append(p,":49152/device.xml");
}
bool upnp_enable(wiz_transfer transfer,uint32_t ip){
 io=transfer;address=ip;current->socket=MEDIA_A;queued->socket=MEDIA_B;
 char *p=append(uuid,"uuid:4c616d69-6e61-4279-8000-0000");
 uint8_t bytes[4];config_ip_bytes(ip,bytes);
 const char hex[]="0123456789abcdef";
 for(unsigned i=0;i<4;i++){*p++=hex[bytes[i]>>4];*p++=hex[bytes[i]&15];}
 *p=0;
 uint8_t group[]={1,0,0x5e,0x7f,0xff,0xfa,239,255,255,250,0x07,0x6c};
 enabled=command(DISCOVERY,CLOSE)&&reg(DISCOVERY,6,true,group,sizeof group)
     &&open_socket(DISCOVERY,0x82,1900)&&open_socket(REPLY,2,49153);
 search_mask=announcement_index=0;
 last_announcement=0;
 if(!enabled)upnp_disable();
 return enabled;
}
void upnp_disable(void){
 if(!io)return;
 command(current->socket,CLOSE);
 command(queued->socket,CLOSE);
 queued->playing=queued_pending=queued_failed=false;
 command(DISCOVERY,CLOSE);
 command(CONTROL,CLOSE);
 command(EVENTS,CLOSE);
 command(REPLY,CLOSE);
 subscription.active=false;subscription.phase=0;
 enabled=current->playing=start_pending=control_sending=control_closing=false;
 stop_pending=0;
 set_paused(false);
 request_len=0;current->uri[0]=current->track_uri[0]=current->track_metadata[0]=0;
}
static void discover(void){
 unsigned n=available(DISCOVERY);
 if(n<8)return;
 uint8_t h[8];
 unsigned rd=get16(DISCOVERY,0x28);
 if(!io(0,(uint16_t)rd,11,false,h,sizeof h))return;
 unsigned size=(unsigned)h[6]*256+h[7];
 if(n<size+8)return;
 char search[768];
 bool read=size<sizeof search&&io(0,(uint16_t)(rd+8),11,false,(uint8_t *)search,size);
 if(!put16(DISCOVERY,0x28,(uint16_t)(rd+8+size))||!command(DISCOVERY,RECEIVE)||!read)return;
 search[size]=0;
 if(!starts(search,"M-SEARCH ")||!header(search,"MAN"))return;
 const char *st=header(search,"ST");
 if(!st)return;
 unsigned mask=0;
 if(starts(st,"ssdp:all\r\n"))mask=(1u<<(sizeof discovery_types/sizeof *discovery_types))-1u;
 else for(unsigned i=0;i<sizeof discovery_types/sizeof *discovery_types;i++){
  const char *type=discovery_types[i];
  if(starts(st,type)&&starts(st+length(type),"\r\n"))mask=1u<<i;
 }
 if(mask){
  for(unsigned i=0;i<sizeof search_peer;i++)search_peer[i]=h[i];
  search_mask=mask;
 }
}

static void discovery_send(uint32_t now){
 static uint32_t next_send;
 if((int32_t)(now-next_send)<0)return;
 if(get8(REPLY,1))return;
 uint8_t ir=get8(REPLY,2);
 if(ir&0x18)put8(REPLY,2,ir&0x18);
 bool announce=!search_mask;
 unsigned index;
 if(announce){
  if(announcement_index==sizeof discovery_types/sizeof *discovery_types){
   if(now-last_announcement<60000000u)return;
   announcement_index=0;
  }
  index=announcement_index;
 }else{
  index=0;
  while(!(search_mask&(1u<<index)))index++;
 }
 const char *type=discovery_types[index];

 char message[512];
 char *p=append(message,announce?
    "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nNTS: ssdp:alive\r\n":
    "HTTP/1.1 200 OK\r\nEXT:\r\n");
 p=append(p,"CACHE-CONTROL: max-age=120\r\nSERVER: Laminary/1.0 UPnP/1.0 Laminary/1.0\r\nLOCATION: ");
 p=url(p);p=append(p,announce?"\r\nNT: ":"\r\nST: ");p=append(p,type);
 p=append(p,"\r\nUSN: ");p=append(p,uuid);
 if(type!=uuid){p=append(p,"::");p=append(p,type);}
 p=append(p,"\r\n\r\n");
 unsigned socket=announce?DISCOVERY:REPLY;
 if(!announce&&!reg(REPLY,0x0c,true,search_peer,sizeof search_peer))return;
 if(!send_data(socket,message,(size_t)(p-message)))return;
 next_send=now+20000u;
 if(announce){announcement_index++;last_announcement=now;}
 else search_mask&=~(1u<<index);
}
static bool parse_http_url(const char *s,uint8_t ip[4],uint16_t *dst_port,char *path,size_t cap,bool xml){
 if(!starts(s,"http://"))return false;
 const char *p=s+7;
 for(unsigned i=0;i<4;i++){
  unsigned value=0,digits=0;
  while(*p>='0'&&*p<='9'&&digits<3){value=value*10+(unsigned)(*p++-'0');digits++;}
  if(!digits||value>255||(i<3&&*p++!='.'))return false;
  ip[i]=(uint8_t)value;
 }
 unsigned value=80;
 if(*p==':'){
  value=0;p++;
  while(*p>='0'&&*p<='9'&&value<=65535)value=value*10+(unsigned)(*p++-'0');
  if(!value||value>65535)return false;
 }
 if(*p!='/')return false;
 *dst_port=(uint16_t)value;
 char *out=path;
 while(*p){
  if(out==path+cap-1||(unsigned char)*p<=32||*p=='<'||*p=='>')return false;
  if(xml&&starts(p,"&amp;")){*out++='&';p+=5;}
  else *out++=*p++;
 }
 *out=0;
 return true;
}

static bool parse_uri(const char *s){
 return parse_http_url(s,current->host,&current->port,current->uri,sizeof current->uri,true);
}

static bool header_value(const char *value,const char *expected){
 if(!value)return false;
 while(*expected){
  if(lower((unsigned char)*value++)!=lower((unsigned char)*expected++))return false;
 }
 while(*value==' '||*value=='\t')value++;
 return *value=='\r'&&value[1]=='\n';
}

static unsigned transport_state(void){
 if(!current->uri[0])return 0;
 if(!current->playing)return 1;
 if(current->range_inflight)return 2;
 if(is_paused())return 4;
 return current->media_state==SAMPLES?3:2;
}
static const char *transport_state_name(unsigned state){
 const char *const names[]={"NO_MEDIA_PRESENT","STOPPED","TRANSITIONING","PLAYING","PAUSED_PLAYBACK"};
 return names[state];
}
static const char *transport_actions(unsigned state){
 if(state==3)return current->range_advertised?"Pause,Stop,Seek":"Pause,Stop";
 if(state==4)return current->range_advertised?"Play,Stop,Seek":"Play,Stop";
 if(state==2)return "Stop";
 return state==1?"Play":"";
}
static unsigned media_duration(void){
 return current->media_rate&&current->duration_frames?current->duration_frames/current->media_rate:current->track_duration;
}

static void clear_subscription(void){
 command(EVENTS,CLOSE);
 subscription.active=subscription.armed=subscription.pending=false;
 subscription.phase=0;
}

static unsigned request_timeout(void){
 const char *value=header(request,"TIMEOUT");
 if(!value||!starts(value,"Second-"))return 300;
 value+=7;
 unsigned seconds=0;
 while(*value>='0'&&*value<='9'&&seconds<1800)seconds=seconds*10+(unsigned)(*value++-'0');
 if(!seconds)return 300;
 return seconds>1800?1800:seconds;
}

static const char *handle_subscription(void){
 control_stats.events++;
 const char *sid=header(request,"SID");
 const char *callback=header(request,"CALLBACK");
 const char *nt=header(request,"NT");
 uint32_t now=timer_us();
 uint8_t peer[4];
 if(!reg(CONTROL,0x0c,false,peer,sizeof peer))return "500 Internal Server Error";
 if(sid){
  if(callback||nt)return "400 Bad Request";
  if(!subscription.active||!header_value(sid,subscription.sid))return "412 Precondition Failed";
  for(unsigned i=0;i<4;i++)if(peer[i]!=subscription.ip[i])return "412 Precondition Failed";
  if(starts(request,"UNSUBSCRIBE ")){clear_subscription();return "200 OK";}
 }else{
  if(!starts(request,"SUBSCRIBE ")||!header_value(nt,"upnp:event")||!callback||*callback!='<')
   return "412 Precondition Failed";
  const char *end=find(callback,">");
  const char *line=find(callback,"\r\n");
  if(!end||!line||end>=line||end-callback>=300)return "412 Precondition Failed";
  char target[300], path[256];
  size_t size=(size_t)(end-callback-1);
  for(size_t i=0;i<size;i++)target[i]=callback[i+1];
  target[size]=0;
  uint8_t ip[4];
  uint16_t port;
  if(!parse_http_url(target,ip,&port,path,sizeof path,false))return "412 Precondition Failed";
  /* An event subscriber can nominate a listener on its own host. */
  for(unsigned i=0;i<4;i++)if(peer[i]!=ip[i])return "412 Precondition Failed";
  clear_subscription();
  for(unsigned i=0;i<4;i++)subscription.ip[i]=ip[i];
  subscription.port=port;
  append(subscription.path,path);
  append(subscription.sid,uuid);
  static const char hex[]="0123456789abcdef";
  static uint32_t nonce;
  uint32_t id=now^++nonce;
  for(unsigned i=0;i<8;i++)subscription.sid[33+i]=hex[(id>>(28-4*i))&15u];
  subscription.last_state=5;
  subscription.seq=0;
  subscription.active=subscription.pending=true;
 }
 subscription.renewed=now;
 subscription.timeout=request_timeout();
 subscription_response=true;
 return "200 OK";
}

static void event_poll(uint32_t now){
 if(!subscription.active)return;
 if(now-subscription.renewed>=subscription.timeout*1000000u){clear_subscription();return;}
 if(!subscription.armed)return;
 unsigned state=transport_state();
 if(state!=subscription.last_state){subscription.last_state=state;subscription.pending=true;}
 if(subscription.phase){
  uint8_t socket_state=get8(EVENTS,3);
  if(!socket_state||(int32_t)(now-subscription.deadline)>=0){
   control_stats.notify_errors++;command(EVENTS,CLOSE);subscription.phase=0;return;
  }
  if(subscription.phase==1&&socket_state==0x17){
   char body[768],message[1400];
   char *p=append(body,"<?xml version=\"1.0\"?><e:propertyset xmlns:e=\"urn:schemas-upnp-org:event-1-0\"><e:property><LastChange>"
       "&lt;Event xmlns=&quot;urn:schemas-upnp-org:metadata-1-0/AVT/&quot;&gt;&lt;InstanceID val=&quot;0&quot;&gt;"
       "&lt;TransportState val=&quot;");
   p=append(p,transport_state_name(state));
   p=append(p,"&quot;/&gt;&lt;TransportStatus val=&quot;OK&quot;/&gt;&lt;TransportPlaySpeed val=&quot;1&quot;/&gt;"
       "&lt;CurrentTransportActions val=&quot;");
   p=append(p,transport_actions(state));
   p=append(p,"&quot;/&gt;&lt;CurrentTrack val=&quot;");
   p=number(p,current->uri[0]?1u:0u);
   p=append(p,"&quot;/&gt;&lt;CurrentTrackDuration val=&quot;");
   p=timestamp(p,media_duration());
   p=append(p,"&quot;/&gt;&lt;/InstanceID&gt;&lt;/Event&gt;</LastChange></e:property></e:propertyset>");
   char *out=append(message,"NOTIFY ");
   out=append(out,subscription.path);out=append(out," HTTP/1.1\r\nHOST: ");
   for(unsigned i=0;i<4;i++){if(i)out=append(out,".");out=number(out,subscription.ip[i]);}
   out=append(out,":");out=number(out,subscription.port);
   out=append(out,"\r\nCONTENT-TYPE: text/xml; charset=\"utf-8\"\r\nNT: upnp:event\r\nNTS: upnp:propchange\r\nSID: ");
   out=append(out,subscription.sid);out=append(out,"\r\nSEQ: ");out=number(out,subscription.seq);
   out=append(out,"\r\nCONNECTION: close\r\nCONTENT-LENGTH: ");out=number(out,(unsigned)(p-body));
   out=append(out,"\r\n\r\n");out=append(out,body);
   if(send_data(EVENTS,message,(size_t)(out-message))){
    control_stats.notify_sent++;subscription.phase=2;subscription.pending=false;
    if(++subscription.seq==0)subscription.seq=1;
   }
  }else if(subscription.phase==2){
   unsigned n=available(EVENTS);
   if(n>=12||socket_state==0x1c){
    char status[13]={0};
    if(n>=12&&read_data(EVENTS,(uint8_t *)status,12)
        &&(starts(status,"HTTP/1.1 200")||starts(status,"HTTP/1.0 200")))
     control_stats.notify_ok++;
    else control_stats.notify_errors++;
    command(EVENTS,CLOSE);subscription.phase=0;
   }
  }
  return;
 }
 if(!subscription.pending)return;
 uint8_t dst[]={subscription.ip[0],subscription.ip[1],subscription.ip[2],subscription.ip[3],
     subscription.port>>8,subscription.port};
 static uint16_t local_port=55000;
 if(++local_port<55000)local_port=55000;
 subscription.pending=false;subscription.phase=1;subscription.deadline=now+1000000u;
 if(!open_socket(EVENTS,1|TCP_NO_DELAYED_ACK,local_port)
     ||!reg(EVENTS,0x0c,true,dst,sizeof dst)||!command(EVENTS,CONNECT)){
  control_stats.notify_errors++;subscription.phase=0;command(EVENTS,CLOSE);
 }
}

#define XML "<?xml version=\"1.0\"?>"
#define SCPD XML "<scpd xmlns=\"urn:schemas-upnp-org:service-1-0\"><specVersion><major>1</major><minor>0</minor></specVersion>"
#define ACTION(name,args) "<action><name>" name "</name><argumentList>" args "</argumentList></action>"
#define ARG(name,dir,var) "<argument><name>" name "</name><direction>" dir "</direction><relatedStateVariable>" var "</relatedStateVariable></argument>"
#define VAR(name,type) "<stateVariable sendEvents=\"no\"><name>" name "</name><dataType>" type "</dataType></stateVariable>"
#define INSTANCE ARG("InstanceID","in","InstanceID")
#define SERVICE(type,id,slug,event) "<service><serviceType>" type "</serviceType><serviceId>urn:upnp-org:serviceId:" id "</serviceId><SCPDURL>/" slug ".xml</SCPDURL><controlURL>/" slug "</controlURL><eventSubURL>" event "</eventSubURL></service>"
static const char av_type[]="urn:schemas-upnp-org:service:AVTransport:1";
static const char cm_type[]="urn:schemas-upnp-org:service:ConnectionManager:1";

/* Preserve the XML-escaped values from the controller. HTTP redirects change
   only the fetch URL, not the identity or metadata of the selected track. */
static bool read_xml_text(char *out,size_t cap,const char *tag,const char *end_tag){
 out[0]=0;
 const char *value=find(request,tag);
 if(!value)return false;
 value+=length(tag);
 size_t n=0;
 while(value[n]&&value[n]!='<'&&n<cap-1)n++;
 if(!starts(value+n,end_tag))return false;
 for(size_t i=0;i<n;i++)out[i]=value[i];
 out[n]=0;
 return true;
}

static bool parse_decimal(const char **cursor,uint32_t *value){
 const char *p=*cursor;
 uint32_t n=0;
 if(*p<'0'||*p>'9')return false;
 do{
  unsigned digit=(unsigned)(*p++-'0');
  if(n>(UINT32_MAX-digit)/10u)return false;
  n=n*10u+digit;
 }while(*p>='0'&&*p<='9');
 *cursor=p;*value=n;
 return true;
}

static bool parse_seek_time(const char *p,uint32_t *seconds,uint32_t *millis){
 uint32_t h,m,s;
 if(!parse_decimal(&p,&h)||*p++!=':'||!parse_decimal(&p,&m)||*p++!=':'||!parse_decimal(&p,&s)
     ||h>UINT32_MAX/3600u||m>59u||s>59u)return false;
 uint64_t total=(uint64_t)h*3600u+m*60u+s;
 if(total>UINT32_MAX)return false;
 *millis=0;
 if(*p=='.'){
  ++p;
  if(*p<'0'||*p>'9')return false;
  for(unsigned scale=100;*p>='0'&&*p<='9';scale/=10)
   *millis+=(unsigned)(*p++-'0')*scale;
 }
 *seconds=(uint32_t)total;
 return !*p;
}

static bool valid_content_range(const char *value){
 if(!value||!starts(value,"bytes "))return false;
 value+=6;
 uint32_t first,last,total;
 if(!parse_decimal(&value,&first)||*value++!='-'||!parse_decimal(&value,&last)||*value++!='/')return false;
 if(first!=range_start||last!=range_end)return false;
 if(*value=='*')++value;
 else if(!parse_decimal(&value,&total)||total<=last)return false;
 while(*value==' '||*value=='\t')++value;
 return starts(value,"\r\n");
}

static unsigned metadata_duration(void){
 const char *res=find(current->track_metadata,"&lt;res ");
 if(!res)return 0;
 const char *duration=find(res," duration=&quot;");
 const char *end=find(res,"&gt;");
 if(!duration||!end||duration>=end)return 0;
 const char *p=duration+length(" duration=&quot;");
 if(end-p<8)return 0;
 unsigned parts[3]={0,0,0};
 for(unsigned i=0;i<3;i++){
  if(p[0]<'0'||p[0]>'9'||p[1]<'0'||p[1]>'9')return 0;
  parts[i]=(unsigned)(p[0]-'0')*10u+(unsigned)(p[1]-'0');
  p+=2;
  if(i<2&&*p++!=':')return 0;
 }
 if(parts[1]>=60||parts[2]>=60)return 0;
 return parts[0]*3600u+parts[1]*60u+parts[2];
}

static bool serve_control(void){
 static char body[12800];
 char *p=body;
 const char *status="200 OK";
 position_response=subscription_response=false;
 response_peer=0;
 if(starts(request,"GET /device.xml ")){
  p=append(p,XML "<root xmlns=\"urn:schemas-upnp-org:device-1-0\"><specVersion><major>1</major><minor>0</minor></specVersion><device><deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType><friendlyName>Laminary Endpoint</friendlyName><manufacturer>Laminary</manufacturer><modelName>Laminary Endpoint</modelName><UDN>");
  p=append(p,uuid);
  p=append(p,"</UDN><serviceList>"
      SERVICE("urn:schemas-upnp-org:service:AVTransport:1","AVTransport","av","/av/event")
      SERVICE("urn:schemas-upnp-org:service:ConnectionManager:1","ConnectionManager","cm","")
      SERVICE(RENDERING_CONTROL,"RenderingControl","rc","")
      "</serviceList></device></root>");
 }else if(starts(request,"GET /av.xml ")){
  p=append(p,SCPD "<actionList>" ACTION("SetAVTransportURI",INSTANCE ARG("CurrentURI","in","AVTransportURI") ARG("CurrentURIMetaData","in","AVTransportURIMetaData"))
      ACTION("SetNextAVTransportURI",INSTANCE ARG("NextURI","in","NextAVTransportURI")
             ARG("NextURIMetaData","in","NextAVTransportURIMetaData"))
      ACTION("Play",INSTANCE ARG("Speed","in","TransportPlaySpeed"))
      ACTION("Stop",INSTANCE)
      ACTION("Pause",INSTANCE)
      ACTION("Seek",INSTANCE ARG("Unit","in","SeekMode") ARG("Target","in","SeekTarget"))
      ACTION("GetMediaInfo",INSTANCE ARG("NrTracks","out","NumberOfTracks") ARG("MediaDuration","out","CurrentMediaDuration")
             ARG("CurrentURI","out","AVTransportURI") ARG("CurrentURIMetaData","out","AVTransportURIMetaData")
             ARG("NextURI","out","NextAVTransportURI") ARG("NextURIMetaData","out","NextAVTransportURIMetaData")
             ARG("PlayMedium","out","PlaybackStorageMedium") ARG("RecordMedium","out","RecordStorageMedium")
             ARG("WriteStatus","out","RecordMediumWriteStatus"))
      ACTION("GetDeviceCapabilities",INSTANCE ARG("PlayMedia","out","PossiblePlaybackStorageMedia")
             ARG("RecMedia","out","PossibleRecordStorageMedia") ARG("RecQualityModes","out","PossibleRecordQualityModes"))
      ACTION("GetTransportSettings",INSTANCE ARG("PlayMode","out","CurrentPlayMode") ARG("RecQualityMode","out","CurrentRecordQualityMode"))
      ACTION("GetCurrentTransportActions",INSTANCE ARG("Actions","out","CurrentTransportActions"))
      ACTION("GetTransportInfo",INSTANCE ARG("CurrentTransportState","out","TransportState")
             ARG("CurrentTransportStatus","out","TransportStatus") ARG("CurrentSpeed","out","TransportPlaySpeed"))
      ACTION("GetPositionInfo",INSTANCE ARG("Track","out","CurrentTrack")
             ARG("TrackDuration","out","CurrentTrackDuration") ARG("TrackMetaData","out","CurrentTrackMetaData")
             ARG("TrackURI","out","CurrentTrackURI") ARG("RelTime","out","RelativeTimePosition")
             ARG("AbsTime","out","AbsoluteTimePosition") ARG("RelCount","out","RelativeCounterPosition")
             ARG("AbsCount","out","AbsoluteCounterPosition"))
      "</actionList><serviceStateTable>" VAR("NumberOfTracks","ui4") VAR("CurrentMediaDuration","string")
      VAR("NextAVTransportURI","string") VAR("NextAVTransportURIMetaData","string")
      VAR("PlaybackStorageMedium","string") VAR("RecordStorageMedium","string") VAR("RecordMediumWriteStatus","string")
      VAR("PossiblePlaybackStorageMedia","string") VAR("PossibleRecordStorageMedia","string") VAR("PossibleRecordQualityModes","string")
      VAR("CurrentPlayMode","string") VAR("CurrentRecordQualityMode","string") VAR("CurrentTransportActions","string")
      "<stateVariable sendEvents=\"no\"><name>SeekMode</name><dataType>string</dataType><allowedValueList>"
      "<allowedValue>REL_TIME</allowedValue><allowedValue>ABS_TIME</allowedValue></allowedValueList></stateVariable>"
      VAR("SeekTarget","string") VAR("CurrentTrack","ui4") VAR("CurrentTrackDuration","string")
      VAR("CurrentTrackMetaData","string") VAR("CurrentTrackURI","string")
      VAR("RelativeTimePosition","string") VAR("AbsoluteTimePosition","string")
      VAR("RelativeCounterPosition","i4") VAR("AbsoluteCounterPosition","i4") VAR("InstanceID","ui4") VAR("AVTransportURI","string")
      VAR("AVTransportURIMetaData","string") VAR("TransportPlaySpeed","string")
      VAR("TransportState","string") VAR("TransportStatus","string") "<stateVariable sendEvents=\"yes\"><name>LastChange</name><dataType>string</dataType></stateVariable></serviceStateTable></scpd>");
 }else if(starts(request,"GET /rc.xml ")){
  p=append(p,SCPD "<actionList>"
      ACTION("ListPresets",INSTANCE ARG("CurrentPresetNameList","out","PresetNameList"))
      ACTION("SelectPreset",INSTANCE ARG("PresetName","in","PresetName"))
      "</actionList><serviceStateTable>" VAR("InstanceID","ui4") VAR("PresetNameList","string")
      VAR("PresetName","string") "</serviceStateTable></scpd>");
 }else if(starts(request,"GET /cm.xml ")){
  p=append(p,SCPD "<actionList>" ACTION("GetProtocolInfo",ARG("Source","out","SourceProtocolInfo") ARG("Sink","out","SinkProtocolInfo"))
      "</actionList><serviceStateTable>" VAR("SourceProtocolInfo","string")
      VAR("SinkProtocolInfo","string") "</serviceStateTable></scpd>");
 }else if(starts(request,"SUBSCRIBE /av/event ")||starts(request,"UNSUBSCRIBE /av/event ")){
  status=handle_subscription();*p=0;
 }else if(starts(request,"POST ")){
  control_stats.soap_requests++;
  const char *action=header(request,"SOAPACTION");
  const char *hash=action?find(action,"#"):0;
  const char *name=0,*type=av_type;
  bool ok=true;
  unsigned fault=0;
  if(hash&&starts(hash,"#SetNextAVTransportURI")){
   name="SetNextAVTransportURI";
   next_uri_requests++;next_uri_tick=timer_us();
   next_prefetch_tick=next_ready_tick=0;
   ok=read_xml_text(queued->track_uri,sizeof queued->track_uri,"<NextURI>","</NextURI>");
   if(ok&&queued->track_uri[0])
    ok=parse_http_url(queued->track_uri,queued->host,&queued->port,queued->uri,sizeof queued->uri,true);
   else queued->uri[0]=0;
   queued->track_metadata[0]=0;
   if(ok&&queued->uri[0])
    read_xml_text(queued->track_metadata,sizeof queued->track_metadata,"<NextURIMetaData>","</NextURIMetaData>");
   command(queued->socket,CLOSE);
   queued->playing=queued_failed=transition_wait=false;
   queued->diagnostics.failure=0;
   queued_pending=ok&&queued->uri[0];
   if(queued_pending)next_uri_accepted++;
   if(!ok)queued->uri[0]=queued->track_uri[0]=0;
   subscription.pending=true;
  }else if(hash&&starts(hash,"#SetAVTransportURI")){
   name="SetAVTransportURI";
   current->uri[0]=0;
   ok=read_xml_text(current->track_uri,sizeof current->track_uri,"<CurrentURI>","</CurrentURI>")&&parse_uri(current->track_uri);
   current->media_rate=current->duration_frames=current->track_duration=current->position_base_frames=0;
   if(ok){
    read_xml_text(current->track_metadata,sizeof current->track_metadata,"<CurrentURIMetaData>","</CurrentURIMetaData>");
    current->track_duration=metadata_duration();
   }else current->uri[0]=current->track_uri[0]=current->track_metadata[0]=0;
   subscription.pending=true;control_stats.set_uri_tick=timer_us();
   stop_pending=UPNP_URI_REPLACED;start_pending=false;
  }else if(hash&&starts(hash,"#Play")){
   control_stats.play_tick=timer_us();
   name="Play";ok=current->uri[0]!=0;start_pending=ok&&!current->playing;
   if(current->playing&&is_paused()){
    current->media_progress=timer_us();
    current->media_poll_tick=current->media_progress;
    current->media_wait=WAIT_NONE;
    set_paused(false);
   }
  }else if(hash&&starts(hash,"#Pause")){
   name="Pause";ok=current->playing&&current->media_state==SAMPLES;
   if(ok)set_paused(true);
   else fault=701;
  }else if(hash&&starts(hash,"#Seek")){
   name="Seek";
   char unit[16],target[32];
   uint32_t seconds,millis;
   if(!read_xml_text(unit,sizeof unit,"<Unit>","</Unit>")
       ||length(unit)!=8||(!starts(unit,"REL_TIME")&&!starts(unit,"ABS_TIME")))fault=710;
   else if(!current->playing||current->media_state!=SAMPLES||current->range_inflight||!current->range_advertised)fault=701;
   else if(!read_xml_text(target,sizeof target,"<Target>","</Target>")
       ||!parse_seek_time(target,&seconds,&millis))fault=711;
   else{
    uint64_t frame=(uint64_t)seconds*current->media_rate+(uint64_t)millis*current->media_rate/1000u;
    if(frame>=current->duration_frames)fault=711;
    else{seek_frame=(uint32_t)frame;seek_pending=true;}
   }
   ok=!fault;
  }else if(hash&&starts(hash,"#Stop")){
   control_stats.stop_tick=timer_us();
   name="Stop";stop_pending=UPNP_STOP;start_pending=false;
  }else if(hash&&starts(hash,"#GetMediaInfo")){
   name="GetMediaInfo";
  }else if(hash&&starts(hash,"#GetDeviceCapabilities")){
   name="GetDeviceCapabilities";
  }else if(hash&&starts(hash,"#GetTransportSettings")){
   name="GetTransportSettings";
  }else if(hash&&starts(hash,"#GetCurrentTransportActions")){
   name="GetCurrentTransportActions";
  }else if(hash&&starts(hash,"#GetTransportInfo")){
   name="GetTransportInfo";
  }else if(hash&&starts(hash,"#GetPositionInfo")){
   name="GetPositionInfo";
  }else if(starts(request,"POST /rc ")&&hash&&starts(hash,"#ListPresets")){
   name="ListPresets";type=rendering;
  }else if(starts(request,"POST /rc ")&&hash&&starts(hash,"#SelectPreset")){
   name="SelectPreset";type=rendering;
   ok=find(request,"<PresetName>FactoryDefaults</PresetName>")!=0;
  }else if(hash&&starts(hash,"#GetProtocolInfo")){
   name="GetProtocolInfo";type=cm_type;
  }
  p=append(p,XML "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>");
  if(!name||!ok){
   control_stats.faults++;
   size_t n=0;
   if(hash){
    for(const char *token=hash+1;n+1<sizeof control_stats.rejected;token++){
     unsigned c=(unsigned char)*token;
     if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'))break;
     control_stats.rejected[n++]=(char)c;
    }
   }
   control_stats.rejected[n]=0;
   status="500 Internal Server Error";
   p=append(p,"<s:Fault><faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail><UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\"><errorCode>");
   p=number(p,fault?fault:name?714u:401u);
   p=append(p,"</errorCode><errorDescription>");
   p=append(p,fault==701?"Transition not available":fault==710?"Seek mode not supported":
       fault==711?"Illegal seek target":name?"Illegal MIME-type":"Invalid Action");
   p=append(p,"</errorDescription></UPnPError></detail></s:Fault>");
  }else{
   p=append(p,"<u:");p=append(p,name);p=append(p,"Response xmlns:u=\"");p=append(p,type);p=append(p,"\">");
   if(starts(name,"ListPresets")){
    p=append(p,"<CurrentPresetNameList>FactoryDefaults</CurrentPresetNameList>");
   }else if(starts(name,"GetProtocolInfo")){
    p=append(p,"<Source></Source><Sink>");p=append(p,sink);p=append(p,"</Sink>");
   }else if(starts(name,"GetMediaInfo")){
    p=append(p,current->uri[0]?"<NrTracks>1</NrTracks>":"<NrTracks>0</NrTracks>");
    p=append(p,"<MediaDuration>");p=timestamp(p,media_duration());
    p=append(p,"</MediaDuration><CurrentURI>");p=append(p,current->track_uri);
    p=append(p,"</CurrentURI><CurrentURIMetaData>");p=append(p,current->track_metadata);
    p=append(p,"</CurrentURIMetaData><NextURI>");p=append(p,queued->track_uri);
    p=append(p,"</NextURI><NextURIMetaData>");p=append(p,queued->track_metadata);
    p=append(p,"</NextURIMetaData><PlayMedium>");
    p=append(p,current->uri[0]?"NETWORK":"NONE");
    p=append(p,"</PlayMedium><RecordMedium>NOT_IMPLEMENTED</RecordMedium><WriteStatus>NOT_IMPLEMENTED</WriteStatus>");
   }else if(starts(name,"GetDeviceCapabilities")){
    p=append(p,"<PlayMedia>NETWORK</PlayMedia><RecMedia>NOT_IMPLEMENTED</RecMedia><RecQualityModes>NOT_IMPLEMENTED</RecQualityModes>");
   }else if(starts(name,"GetTransportSettings")){
    p=append(p,"<PlayMode>NORMAL</PlayMode><RecQualityMode>NOT_IMPLEMENTED</RecQualityMode>");
   }else if(starts(name,"GetCurrentTransportActions")){
    p=append(p,"<Actions>");p=append(p,transport_actions(transport_state()));p=append(p,"</Actions>");
   }else if(starts(name,"GetPositionInfo")){
    uint32_t read=__atomic_load_n(&audio_queue.read_index,__ATOMIC_ACQUIRE);
    int32_t consumed=(int32_t)(read-track_read_start);
    unsigned elapsed=current->media_rate?
        (unsigned)((current->position_base_frames+(uint32_t)(consumed>0?consumed:0))/current->media_rate):0;
    unsigned duration=media_duration();
    if(duration&&elapsed>duration)elapsed=duration;
    position_response=true;
    control_stats.position_requests++;
    control_stats.position_tick=timer_us();
    control_stats.position_seconds=elapsed;
    response_peer=record_position_peer(control_stats.position_tick,elapsed);
    p=append(p,current->uri[0]?"<Track>1</Track>":"<Track>0</Track>");
    p=append(p,"<TrackDuration>");
    p=timestamp(p,duration);
    p=append(p,"</TrackDuration><TrackMetaData>");
    p=append(p,current->track_metadata);
    p=append(p,"</TrackMetaData><TrackURI>");
    p=append(p,current->track_uri);
    p=append(p,"</TrackURI><RelTime>");
    p=timestamp(p,elapsed);
    p=append(p,"</RelTime><AbsTime>");
    p=timestamp(p,elapsed);
    p=append(p,"</AbsTime><RelCount>2147483647</RelCount><AbsCount>2147483647</AbsCount>");
   }else if(starts(name,"GetTransportInfo")){
    p=append(p,"<CurrentTransportState>");p=append(p,transport_state_name(transport_state()));
    p=append(p,"</CurrentTransportState><CurrentTransportStatus>OK</CurrentTransportStatus><CurrentSpeed>1</CurrentSpeed>");
   }
   p=append(p,"</u:");p=append(p,name);p=append(p,"Response>");
  }
  p=append(p,"</s:Body></s:Envelope>");
 }else{
  if(starts(request,"SUBSCRIBE ")||starts(request,"UNSUBSCRIBE "))control_stats.events++;
  status="404 Not Found";*p=0;
 }
 char *out=append(response,"HTTP/1.1 ");
 out=append(out,status);
 if(starts(request,"POST "))out=append(out,"\r\nEXT:");
 if(subscription_response){
  out=append(out,"\r\nSID: ");out=append(out,subscription.sid);
  out=append(out,"\r\nTIMEOUT: Second-");out=number(out,subscription.timeout);
 }
 out=append(out,"\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nConnection: close\r\nContent-Length: ");
 out=number(out,(unsigned)(p-body));out=append(out,"\r\n\r\n");out=append(out,body);
 response_len=(size_t)(out-response);
 response_offset=0;
 return true;
}
static void control(uint32_t now){
 uint8_t state=get8(CONTROL,3);
 if(!state){
  request_len=0;control_sending=control_closing=false;control_progress=now;
  if(open_socket(CONTROL,1,CONTROL_PORT))command(CONTROL,LISTEN);
  return;
 }
 if(state==0x14){control_progress=now;return;}
 if(control_closing){
  /* The peer has acknowledged the full response. Bound how long its FIN can
     keep the single control listener unavailable to subsequent SOAP calls. */
  if(now-control_progress>=100000u)command(CONTROL,CLOSE);
  return;
 }
 if(now-control_progress>=3000000u){control_stats.timeouts++;command(CONTROL,CLOSE);return;}
 if(control_sending){
  uint8_t ir=get8(CONTROL,2);
  if(ir&0x08){control_stats.timeouts++;command(CONTROL,CLOSE);return;}
  if(response_offset){
   if(!(ir&0x10))return;
   if(response_offset==response_len){
    if(position_response)control_stats.position_acks++;
    if(response_peer)response_peer->acks++;
    if(subscription_response)subscription.armed=true;

    if(command(CONTROL,8)){
     control_closing=true;control_progress=now;
    }else command(CONTROL,CLOSE);
    return;
   }
  }
  size_t chunk=response_len-response_offset;
  if(chunk>1024)chunk=1024;
  if(get16(CONTROL,0x20)<chunk)return;
  if(!put8(CONTROL,2,0x10)||!send_data(CONTROL,response+response_offset,chunk)){
   command(CONTROL,CLOSE);return;
  }
  response_offset+=chunk;control_progress=now;
  return;
 }
 if(state!=0x17&&state!=0x1c)return;
 unsigned n=available(CONTROL);
 if(n){
  size_t space=sizeof request-request_len-1;
  if(!space){command(CONTROL,CLOSE);return;}
  if(n>space)n=(unsigned)space;
  if(!read_data(CONTROL,(uint8_t *)request+request_len,n))return;
  control_progress=now;
  request_len+=n;request[request_len]=0;
 }
 if(!request_len){
  if(state==0x1c)command(CONTROL,8);
  return;
 }
 const char *body=find(request,"\r\n\r\n");
 if(!body)return;
 size_t body_size=0;
 const char *len=header(request,"Content-Length");
 if(len)while(*len>='0'&&*len<='9'&&body_size<sizeof request)body_size=body_size*10+(unsigned)(*len++-'0');
 if(body_size>sizeof request-(size_t)(body+4-request)-1){command(CONTROL,CLOSE);return;}
 if(request_len-(size_t)(body+4-request)<body_size)return;
 if(serve_control())control_sending=true;
 else command(CONTROL,CLOSE);
}

static uint32_t le(const uint8_t *p,unsigned n){
 uint32_t value=0;for(unsigned i=0;i<n;i++)value|=(uint32_t)p[i]<<(8*i);return value;
}
static void stop_media(media_stream *stream){
 command(stream->socket,CLOSE);stream->playing=false;stream->range_inflight=false;
 if(stream==current){start_pending=seek_pending=false;set_paused(false);}
}
static int media_failed(media_stream *stream,const char *reason,int result){
 stream->diagnostics.failure=reason;
 stop_media(stream);
 return result;
}
static bool connect_media(media_stream *stream,uint32_t now){
 uint8_t destination[]={stream->host[0],stream->host[1],stream->host[2],stream->host[3],stream->port>>8,stream->port};
 static uint16_t local_port=49154;
 if(++local_port<49154)local_port=49154;
 if(!open_socket(stream->socket,1|TCP_NO_DELAYED_ACK,local_port)||!reg(stream->socket,0x0c,true,destination,sizeof destination)
     ||!command(stream->socket,CONNECT)){
  media_failed(stream,"tcp_connect_command",UPNP_ERROR);
  return false;
 }
 stream->media_state=HEADERS;stream->media_progress=now;stream->playing=true;
 stream->media_request_sent=stream->eof_recorded=false;
 if(stream->range_inflight)return true;
 stream->bits=0;stream->remaining=0;
 stream->media_rate=stream->duration_frames=stream->position_base_frames=0;
 stream->wav_offset=stream->pcm_data_start=0;stream->range_advertised=false;
 if(stream==current)track_read_start=pcm_write_position(&audio_queue);
 return true;
}
static bool start_media(media_stream *stream,uint32_t now){
 stream->diagnostics.failure=0;
 stream->diagnostics.http_status=stream->diagnostics.signature=stream->diagnostics.wav_format=stream->diagnostics.socket_state=0;
 stream->diagnostics.wav_rate=stream->diagnostics.wav_channels=stream->diagnostics.wav_bits=stream->diagnostics.wav_align=0;
 stream->diagnostics.wav_chunk=stream->diagnostics.wav_chunk_size=0;
 stream->diagnostics.tcp_empty_us=stream->diagnostics.tcp_batch_wait_us=stream->diagnostics.pcm_backpressure_us=0;
 stream->diagnostics.poll_us=stream->diagnostics.control_us=stream->diagnostics.media_reg_us=0;
 stream->diagnostics.media_read_us=stream->diagnostics.pcm_ingest_us=0;
 stream->redirects=0;
 stream->media_wait=WAIT_NONE;
 return connect_media(stream,now);
}

static int redirect_media(media_stream *stream,const char *location,uint32_t now){
 if(!location)return media_failed(stream,"http_redirect_no_location",UPNP_ERROR);
 if(++stream->redirects>4)return media_failed(stream,"http_redirect_limit",UPNP_ERROR);
 if(starts(location,"https://"))return media_failed(stream,"http_redirect_https",UPNP_ERROR);
 char target[sizeof stream->uri];
 size_t n=0;
 while(location[n]&&location[n]!='\r'&&location[n]!='\n'&&n<sizeof target-1){
  target[n]=location[n];n++;
 }
 if(!n||(location[n]&&location[n]!='\r'&&location[n]!='\n'))
  return media_failed(stream,"http_redirect_location",UPNP_ERROR);
 while(n&&(target[n-1]==' '||target[n-1]=='\t'))n--;
 target[n]=0;
 if(target[0]=='/'&&target[1]!='/')append(stream->uri,target);
 else if(!parse_http_url(target,stream->host,&stream->port,stream->uri,sizeof stream->uri,true))return media_failed(stream,"http_redirect_location",UPNP_ERROR);
 return connect_media(stream,now)?0:UPNP_ERROR;
}
static int media(media_stream *stream,uint32_t now,uint8_t *packet,size_t capacity,pcm_format *format){
 char *media_header=stream->media_header;

 account_media_wait(stream,now);
 const uint8_t state=get8(stream->socket,3);
 stream->diagnostics.socket_state=state;
 if(stream->media_state==SAMPLES&&!stream->remaining){stop_media(stream);return UPNP_EOF;}
 if(!state)return media_failed(stream,stream->media_request_sent?"tcp_closed":"tcp_connect_closed",UPNP_ERROR);
 if((int32_t)(now-stream->media_progress)>=5000000)return media_failed(stream,stream->media_request_sent?"http_read_timeout":"tcp_connect_timeout",UPNP_TIMEOUT);
 if(stream->media_state==HEADERS&&!stream->media_request_sent&&state==0x17){
  char get[1200],*p=append(get,"GET ");
  p=append(p,stream->uri);p=append(p," HTTP/1.0\r\nHost: ");
  for(unsigned i=0;i<4;i++){if(i)p=append(p,".");p=number(p,stream->host[i]);}
  p=append(p,":");p=number(p,stream->port);
  if(stream->range_inflight){
   p=append(p,"\r\nRange: bytes=");p=number(p,range_start);
   p=append(p,"-");p=number(p,range_end);
  }
  p=append(p,"\r\nConnection: close\r\n\r\n");
  if(!send_data(stream->socket,get,(size_t)(p-get)))return 0;
  stream->media_request_sent=true;stream->header_size=0;
 }
 if(state!=0x17&&state!=0x1c)return 0;
 unsigned n=available(stream->socket);
 if(stream->media_state==SAMPLES&&!capacity){stream->media_wait=WAIT_PCM;return 0;}
 if(!n){
  if(stream->media_state==SAMPLES)stream->media_wait=WAIT_TCP;
  if(state==0x1c)return media_failed(stream,"http_early_eof",UPNP_ERROR);
  return 0;
 }
 uint8_t data[16];
 size_t count=0;
 switch(stream->media_state){
 case HEADERS: count=1;break;
 case RIFF: count=12;break;
 case CHUNK: count=8;break;
 case FORMAT: count=16;break;
 case SKIP: count=n<stream->remaining?n:stream->remaining;if(count>capacity)count=capacity;break;
 case SAMPLES:{
  unsigned frame=stream->bits/4;
  /* Batch high-rate TCP payloads to amortize SPI and socket-register overhead. */
  if(stream->media_rate>=176400u&&state==0x17&&n<2880u&&n<stream->remaining){
   stream->media_wait=WAIT_BATCH;
   return 0;
  }
  count=n<stream->remaining?n:stream->remaining;
  if(!capacity)return 0;
  size_t limit=capacity;
  if(stream->media_rate<176400u&&limit>1152u)limit=1152u;
  if(count>limit)count=limit;
  count-=count%frame;
  break;
 }
 }
 if(!count||count>n)return 0;
 /* The network driver uses SPI DMA only when reading into its packet buffer. */
 uint8_t *out=(stream->media_state==SAMPLES||stream->media_state==SKIP)?packet:data;
 uint32_t started=timer_us();
 if(!read_data(stream->socket,out,count))return media_failed(stream,"socket_read",UPNP_ERROR);
 stream->diagnostics.media_read_us+=(uint32_t)(timer_us()-started);
 stream->media_progress=now;
 if(stream->media_state!=HEADERS&&stream->media_state!=SAMPLES){
  if(count>UINT32_MAX-stream->wav_offset)return media_failed(stream,"wav_offset",UPNP_ERROR);
  stream->wav_offset+=(uint32_t)count;
 }
 switch(stream->media_state){
 case HEADERS:
  if(stream->header_size+1>=sizeof stream->media_header)return media_failed(stream,"http_header_too_long",UPNP_ERROR);
  media_header[stream->header_size++]=(char)data[0];media_header[stream->header_size]=0;
  if(stream->header_size>=4&&starts(media_header+stream->header_size-4,"\r\n\r\n")){
   if(!starts(media_header,"HTTP/1.0 ")&&!starts(media_header,"HTTP/1.1 "))
    return media_failed(stream,"http_status_line",UPNP_ERROR);
   const char *code=media_header+9;
   stream->diagnostics.http_status=0;
   for(unsigned i=0;i<3;i++){
    if(code[i]<'0'||code[i]>'9')return media_failed(stream,"http_status_line",UPNP_ERROR);
    stream->diagnostics.http_status=stream->diagnostics.http_status*10+(unsigned)(code[i]-'0');
   }
   switch(stream->diagnostics.http_status){
   case 301: case 302: case 303: case 307: case 308:
    return redirect_media(stream,header(media_header,"Location"),now);
   case 200:
    if(stream->range_inflight)return media_failed(stream,"seek_range_ignored",UPNP_ERROR);
    break;
   case 206:
    if(!stream->range_inflight||!valid_content_range(header(media_header,"Content-Range")))
     return media_failed(stream,"seek_content_range",UPNP_ERROR);
    break;
   default:
    return media_failed(stream,"http_status",UPNP_ERROR);
   }
   if(header(media_header,"Transfer-Encoding"))return media_failed(stream,"http_transfer_encoding",UPNP_ERROR);
   if(stream->range_inflight){
    stream->remaining=range_end-range_start+1;
    stream->position_base_frames=seek_frame;track_read_start=pcm_write_position(&audio_queue);
    stream->range_inflight=false;subscription.pending=true;stream->media_state=SAMPLES;
   }else{
    stream->range_advertised=header_value(header(media_header,"Accept-Ranges"),"bytes")
        ||find(stream->track_metadata,"DLNA.ORG_OP=01")||find(stream->track_metadata,"DLNA.ORG_OP=11");
    stream->media_state=RIFF;
   }
  }
  break;
 case RIFF:
  stream->diagnostics.signature=le(data,4);
  if(stream->diagnostics.signature!=0x46464952||le(data+8,4)!=0x45564157)
   return media_failed(stream,"wav_signature",UPNP_ERROR);
  stream->media_state=CHUNK;break;
 case CHUNK:
  stream->chunk_size=le(data+4,4);
  stream->diagnostics.wav_chunk=le(data,4);
  stream->diagnostics.wav_chunk_size=stream->chunk_size;
  if(le(data,4)==0x20746d66){
   if(stream->chunk_size<16)goto invalid;
   stream->media_state=FORMAT;
  }else if(le(data,4)==0x61746164){
   if(!stream->bits)return media_failed(stream,"wav_data_before_fmt",UPNP_ERROR);
   /* Streaming WAV may advertise an approximate data size. Decode full frames only. */
   stream->chunk_size-=stream->chunk_size%(stream->bits/4);
   stream->pcm_data_start=stream->wav_offset;
   if(stream->chunk_size>UINT32_MAX-stream->pcm_data_start||stream->chunk_size>=0x7ffffff0u)stream->range_advertised=false;
   stream->remaining=stream->chunk_size;stream->duration_frames=stream->chunk_size/(stream->bits/4);stream->media_state=SAMPLES;
  }else{
   if(stream->chunk_size==UINT32_MAX)goto invalid;
   stream->remaining=stream->chunk_size+(stream->chunk_size&1);stream->media_state=stream->remaining?SKIP:CHUNK;
  }
  break;
 case FORMAT:{
  unsigned rate=le(data+4,4),width=le(data+14,2);
  stream->diagnostics.wav_format=le(data,2);
  stream->diagnostics.wav_rate=rate;
  stream->diagnostics.wav_channels=le(data+2,2);
  stream->diagnostics.wav_bits=width;
  stream->diagnostics.wav_align=le(data+12,2);
  if(stream->diagnostics.wav_format!=1||le(data+2,2)!=2||(width!=16&&width!=24&&width!=32)
      ||le(data+12,2)!=width/4||!rate||rate>384000)goto invalid;
  if(rate%44100&&rate%48000)goto invalid;
  stream->bits=width;stream->media_rate=rate;
  stream->remaining=stream->chunk_size-16+(stream->chunk_size&1);stream->media_state=stream->remaining?SKIP:CHUNK;
  break;
 }
 case SKIP:
  stream->remaining-=(uint32_t)count;if(!stream->remaining)stream->media_state=CHUNK;
  break;
 case SAMPLES:
  stream->remaining-=(uint32_t)count;
  *format=(pcm_format){stream->media_rate,(uint8_t)stream->bits,2,3};
  return (int)count;
 }
 return 0;
invalid:
 return media_failed(stream,"wav_format_or_chunk",UPNP_ERROR);
}

static void clear_queued(void){
 command(queued->socket,CLOSE);
 queued->playing=queued_pending=queued_failed=transition_wait=false;
 queued->uri[0]=queued->track_uri[0]=queued->track_metadata[0]=0;
}

static void prefetch_next(uint32_t now,uint8_t *packet){
 if(!queued_pending||queued_failed)return;
 if(!queued->playing){
  next_prefetch_tick=now;
  if(!start_media(queued,now))queued_failed=true;
  return;
 }
 if(queued->media_state==SAMPLES)return;
 pcm_format unused;
 if(media(queued,now,packet,PCM_HTTP_MAX,&unused)<0)queued_failed=true;
 else if(queued->media_state==SAMPLES)next_ready_tick=timer_us();
}

static void promote_next(uint32_t now,bool continuous){
 command(current->socket,CLOSE);
 current->playing=false;
 media_stream *old=current;current=queued;queued=old;
 queued_pending=queued_failed=transition_wait=false;
 queued->uri[0]=queued->track_uri[0]=queued->track_metadata[0]=0;
 current->media_progress=current->media_poll_tick=now;
 current->media_wait=WAIT_NONE;
 track_read_start=pcm_write_position(&audio_queue);
 if(continuous)gapless_transitions++;
 subscription.pending=true;
}

void upnp_record_ingest(uint32_t elapsed){current->diagnostics.pcm_ingest_us+=elapsed;}

int upnp_poll(uint32_t now,uint8_t *packet,size_t capacity,pcm_format *format){
 if(!enabled)return 0;
 uint32_t poll_started=now;
 if(now-last_control_poll>=2000u){
  last_control_poll=now;
  if(!search_mask)discover();
  discovery_send(now);
  control(timer_us());
  /* SOAP handlers can record a new resume or subscription timestamp. */
  event_poll(timer_us());
  now=timer_us();
  if(current->playing)current->diagnostics.control_us+=(uint32_t)(now-poll_started);
 }
 if(stop_pending){
  int result=stop_pending;
  stop_pending=0;
  if(current->playing)control_stats.stream_end_tick=now;
  stop_media(current);
  clear_queued();
  return result;
 }
 if(start_pending){start_pending=false;if(!start_media(current,now))return -1;}
 if(seek_pending){
  seek_pending=false;current->range_inflight=true;current->redirects=0;
  range_start=current->pcm_data_start+seek_frame*(current->bits/4);
  range_end=current->pcm_data_start+current->duration_frames*(current->bits/4)-1;
  current->media_wait=WAIT_NONE;
  if(!connect_media(current,now))return UPNP_ERROR;
  return UPNP_SEEK;
 }
 if(!current->playing||(is_paused()&&!current->range_inflight))return 0;
 bool at_end=current->media_state==SAMPLES&&!current->remaining;
 if(queued_pending&&!queued_failed&&current->media_state==SAMPLES
     &&current->remaining<=current->media_rate*(current->bits/4)*4u
     &&(!capacity||at_end)&&now-queued_poll_tick>=1000u){
  queued_poll_tick=now;
  prefetch_next(now,packet);
 }
 if(at_end&&!current->eof_recorded){
  current->eof_recorded=true;
  eof_tick=now;
  next_state_at_eof=!queued_pending?"no_next_uri":queued_failed?"prefetch_error":
      !queued->playing?"queued":queued->media_state!=SAMPLES?"loading":
      queued->media_rate!=current->media_rate?"different_rate":"ready";
 }
 if(at_end&&queued_pending){
  if(queued->playing&&queued->media_state==SAMPLES){
   if(current->media_rate==queued->media_rate&&!transition_wait&&pcm_count(&audio_queue)){
    promote_next(now,true);
   }else{
    if(pcm_count(&audio_queue)){transition_wait=false;return 0;}
    if(!transition_wait){transition_wait=true;transition_tick=now;return 0;}
    if(now-transition_tick<20000u)return 0;
    promote_next(now,false);
    return UPNP_URI_REPLACED;
   }
  }else if(!queued_failed){
   if(pcm_count(&audio_queue))return 0;
   if(!transition_wait){transition_wait=true;transition_tick=now;return 0;}
   if(now-transition_tick<20000u)return 0;
   if(queued->playing){
    promote_next(now,false);
    return UPNP_URI_REPLACED;
   }
  }
 }
 int result=media(current,now,packet,capacity,format);
 current->diagnostics.poll_us+=(uint32_t)(timer_us()-poll_started);
 if(result<0)control_stats.stream_end_tick=now;
 return result;
}
