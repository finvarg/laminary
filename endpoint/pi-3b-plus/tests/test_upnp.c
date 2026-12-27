/* Host-side packet integration test of the actual native sockets and
 * the complete Zero 2 W UPnP state machine. Synthetic PCM (not music). */
#include "native_upnp.h"
#include "runtime.h"
#include "hw.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define IP 0xc0a80132u
#define WAV_MAX_BYTES (192000u*8u*2u)
static unsigned rate=44100,bits=16,wav_bytes=44100u*4u*2u;
static const uint8_t mac[6]={2,1,2,3,4,5};
pcm_queue audio_queue;
uint32_t audio_paused;
static uint32_t now=1000000;
static unsigned ssdp,alive,seek_connects,redirects,notify,pcm_total,seek_events,stop_events,eof_events;
static struct {uint8_t p[1500];unsigned n;} tx[32];
static unsigned tx_rd,tx_wr;
static bool emit(const uint8_t m[6],uint32_t ip,const uint8_t *p,unsigned n){
 assert(ip==IP&&!memcmp(m,mac,6)&&n<=sizeof tx[0].p&&tx_wr-tx_rd<32);
 unsigned i=tx_wr++%32;memcpy(tx[i].p,p,n);tx[i].n=n;return true;
}
static bool arp(uint32_t ip){assert(ip==IP);upnp_arp(mac,ip);return true;}
static bool udp(const uint8_t m[6],uint32_t ip,unsigned src,unsigned dst,const char *p,unsigned n){
 assert(n<1024);char b[1024];memcpy(b,p,n);b[n]=0;
 if(ip==SSDP_IP){assert(src==1900&&dst==1900);if(strstr(b,"ssdp:alive"))alive++;}
 else {assert(ip==IP&&!memcmp(m,mac,6)&&dst==54321&&strstr(b,"LOCATION:"));ssdp++;}
 return true;
}
static void packet(unsigned src,unsigned dst,unsigned flags,uint32_t seq,uint32_t ack,const void *body,unsigned n){
 uint8_t p[1500]={0};assert(n+20<=sizeof p);put_be16(p,src);put_be16(p+2,dst);put_be32(p+4,seq);put_be32(p+8,ack);
 p[12]=0x50;p[13]=(uint8_t)flags;put_be16(p+14,65535);if(n)memcpy(p+20,body,n);upnp_tcp(mac,IP,p,n+20,now);
}
static struct {
 unsigned port;uint32_t seq,ack;bool connected,done;char request[8192],reply[14000];unsigned req_size,reply_size;
} ctl;
typedef struct {unsigned local,remote;uint32_t seq,ack;unsigned win;bool closed,responding,fin;char req[1600];unsigned req_len,sent,size;uint8_t body[WAV_MAX_BYTES+1024];} peer;
static peer peers[8];
static peer *get_peer(unsigned local,unsigned remote){
 for(unsigned i=0;i<8;i++)if(peers[i].local==local&&!peers[i].closed)return &peers[i];
 for(unsigned i=0;i<8;i++)if(!peers[i].local||peers[i].closed){memset(&peers[i],0,sizeof peers[i]);peers[i].local=local;peers[i].remote=remote;peers[i].seq=0xffff0000u+local;return &peers[i];}
 assert(0);return NULL;
}
static void response(peer *c){
 char *r=c->req;char head[512];unsigned bytes=wav_bytes;bool approx=strstr(r,"/approx.wav")!=0;
 if(c->remote==9000){
  if(!strstr(r,"\r\n\r\n"))return;
  char *cl=strstr(r,"CONTENT-LENGTH: ");assert(cl);unsigned len=0;sscanf(cl,"CONTENT-LENGTH: %u",&len);
  if(strlen(strstr(r,"\r\n\r\n")+4)<len)return;
  assert(strstr(r,"NOTIFY /events")&&strstr(r,"LastChange"));notify++;
  c->size=(unsigned)sprintf((char *)c->body,"HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");c->responding=true;return;
 }
 if(!strstr(r,"\r\n\r\n"))return;
 assert(!strncmp(r,"GET ",4));
 if(strstr(r,"GET /redirect ")){
  redirects++;c->size=(unsigned)sprintf((char *)c->body,"HTTP/1.1 301 Moved Permanently\r\nLocation: /first.wav\r\nContent-Length: 0\r\n\r\n");c->responding=true;return;
 }
 const char *range=strstr(r,"Range: bytes=");
 if(range){
  unsigned first,last;assert(sscanf(range,"Range: bytes=%u-%u",&first,&last)==2);
  assert(first==44u+rate*(bits/4u)&&last==44u+wav_bytes-1u);seek_connects++;
  bytes=last-first+1;int h=sprintf(head,"HTTP/1.1 206 Partial Content\r\nContent-Range: bytes %u-%u/%u\r\nContent-Length: %u\r\n\r\n",first,last,wav_bytes+44u,bytes);
  memcpy(c->body,head,(size_t)h);memset(c->body+h,0x33,bytes);c->size=(unsigned)h+bytes;
 }else{
  int h=sprintf(head,"HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nAccept-Ranges: bytes\r\nContent-Length: %u\r\n\r\n",bytes+44);
  memcpy(c->body,head,(size_t)h);uint8_t *w=c->body+h;
  memcpy(w,"RIFF",4);put_le32(w+4,bytes+36);memcpy(w+8,"WAVEfmt ",8);put_le32(w+16,16);put_le16(w+20,1);put_le16(w+22,2);
  put_le32(w+24,rate);put_le32(w+28,rate*(bits/4u));put_le16(w+32,bits/4u);put_le16(w+34,bits);memcpy(w+36,"data",4);put_le32(w+40,approx?0xffffffd0u:bytes);
  memset(w+44,strstr(r,"second.wav")?0x22:0x11,bytes);c->size=(unsigned)h+44+bytes;
 }
 c->responding=true;
}
static void send_peer_data(peer *c){
 if(!c->responding||c->closed||c->fin)return;
 if(c->sent==c->size){
  /* A FIN following the final data byte. */
  packet(c->remote,c->local,0x11,c->seq,c->ack,0,0);c->seq++;c->fin=true;return;
 }
 unsigned n=c->size-c->sent;if(n>1200)n=1200;if(n>c->win)n=c->win;if(!n)return;
 packet(c->remote,c->local,0x18,c->seq,c->ack,c->body+c->sent,n);c->seq+=n;c->sent+=n;c->win-=n;
}
static void process_tx(void){
 while(tx_rd<tx_wr){
  unsigned i=tx_rd++%32;const uint8_t *p=tx[i].p;unsigned h=(p[12]>>4)*4,len=tx[i].n-h,src=be16(p),dst=be16(p+2),flags=p[13];
  uint32_t seq=be32(p+4),ack=be32(p+8);
  if(src==UPNP_PORT&&dst==ctl.port){
   if(flags&4){ctl.done=true;continue;}
   if(flags&2){ctl.ack=seq+1;packet(ctl.port,UPNP_PORT,0x10,ctl.seq,ctl.ack,0,0);ctl.connected=true;continue;}
   if(len){
    assert(seq==ctl.ack&&ctl.reply_size+len<sizeof ctl.reply);
    memcpy(ctl.reply+ctl.reply_size,p+h,len);ctl.reply_size+=len;ctl.reply[ctl.reply_size]=0;ctl.ack+=len;
    packet(ctl.port,UPNP_PORT,0x10,ctl.seq,ctl.ack,0,0);
   }
   if(flags&1){ctl.ack++;packet(ctl.port,UPNP_PORT,0x11,ctl.seq++,ctl.ack,0,0);ctl.done=true;}
   continue;
  }
  peer *c=get_peer(src,dst);
  if(flags&4){c->closed=true;continue;}
  c->win=be16(p+14);
  if(flags&2){c->ack=seq+1;packet(dst,src,0x12,c->seq++,c->ack,0,0);continue;}
  if(len){
   assert(seq==c->ack&&c->req_len+len<sizeof c->req);
   memcpy(c->req+c->req_len,p+h,len);c->req_len+=len;c->req[c->req_len]=0;c->ack+=len;
   packet(dst,src,0x10,c->seq,c->ack,0,0);
   if(!c->responding)response(c);
  }
  if(flags&1){c->ack++;packet(dst,src,0x11,c->seq++,c->ack,0,0);c->closed=true;continue;}
  if((flags&0x10)&&ack==c->seq)send_peer_data(c);
 }
}
static void pump(void){
 now+=100;pcm_format f;uint8_t data[PCM_HTTP_MAX];
 unsigned target=rate*120u/1000u;if(target>PCM_CAPACITY/2)target=PCM_CAPACITY/2;
 unsigned cap=pcm_count(&audio_queue)<=target?PCM_HTTP_MAX:0;
 int n=upnp_poll(now,data,cap,&f);
 if(n>0){assert(pcm_ingest_http(&audio_queue,f,data,(unsigned)n)==PCM_OK);pcm_total+=(unsigned)n/(f.bits/4u);}
 else if(n==UPNP_SEEK){seek_events++;pcm_reset_format(&audio_queue);}
 else if(n==UPNP_STOP||n==UPNP_URI_REPLACED){stop_events++;pcm_reset_format(&audio_queue);}
 else if(n==UPNP_EOF){eof_events++;pcm_reset_format(&audio_queue);}
 else if(n<0){upnp_diagnostics d;upnp_get_diagnostics(&d);fprintf(stderr,"UPnP failure: %s (%d)\n",d.failure?d.failure:"none",n);assert(0);}
 unsigned consume=rate/10000u;
 if(!audio_paused&&pcm_count(&audio_queue)>consume){pcm_frame out[20];(void)pcm_take(&audio_queue,out,consume);}
 process_tx();
}
static void ticks(unsigned n){while(n--)pump();}
static void http(const char *r){
 static unsigned sport=40000;
 ticks(30);memset(&ctl,0,sizeof ctl);ctl.port=++sport;ctl.seq=0xfffffff0;packet(ctl.port,UPNP_PORT,2,ctl.seq++,0,0,0);
 for(unsigned i=0;!ctl.connected&&i<20000;i++)pump();assert(ctl.connected);
 unsigned len=(unsigned)strlen(r),off=0;
 while(off<len){unsigned n=len-off;if(n>500)n=500;packet(ctl.port,UPNP_PORT,0x18,ctl.seq,ctl.ack,r+off,n);ctl.seq+=n;off+=n;pump();}
 for(unsigned i=0;!ctl.done&&i<40000;i++)pump();
 assert(ctl.done&&strstr(ctl.reply,"HTTP/1.1 200 OK"));ticks(30);
}
static void soap(const char *action,const char *body){
 char r[8192];snprintf(r,sizeof r,"POST /av HTTP/1.1\r\nSOAPACTION: \"urn:schemas-upnp-org:service:AVTransport:1#%s\"\r\nContent-Length: %u\r\n\r\n%s",action,(unsigned)strlen(body),body);http(r);
}
static void set_uri(const char *path){char body[512];snprintf(body,sizeof body,"<CurrentURI>http://192.168.1.50:8080/%s</CurrentURI>",path);soap("SetAVTransportURI",body);}
static void wait_pcm(unsigned target){for(unsigned i=0;pcm_total<target&&i<200000;i++)pump();assert(pcm_total>=target);}
int main(int argc,char **argv){
 bool seek=argc>1&&!strcmp(argv[1],"seek"),approximate=argc>1&&!strcmp(argv[1],"approximate");
 bool highres=argc>1&&(!strcmp(argv[1],"highres")||!strcmp(argv[1],"highres24"));if(highres){rate=192000;bits=!strcmp(argv[1],"highres24")?24:32;wav_bytes=rate*(bits/4u)*2u;}
 upnp_init(emit,udp,arp);upnp_enable(true);ticks(50);
 const char *search="M-SEARCH * HTTP/1.1\r\nMAN: \"ssdp:discover\"\r\nST: ssdp:all\r\n\r\n";
 upnp_ssdp(mac,IP,54321,(const uint8_t *)search,strlen(search));ticks(2000);assert(ssdp==6&&alive);
 http("GET /device.xml HTTP/1.1\r\n\r\n");assert(strstr(ctl.reply,"<controlURL>/av</controlURL>")&&strstr(ctl.reply,"<eventSubURL>/av/event</eventSubURL>"));
 http("GET /av.xml HTTP/1.1\r\n\r\n");assert(strstr(ctl.reply,"SetNextAVTransportURI")&&strstr(ctl.reply,"Seek")&&strstr(ctl.reply,"LastChange"));
 http("SUBSCRIBE /av/event HTTP/1.1\r\nCALLBACK: <http://192.168.1.50:9000/events>\r\nNT: upnp:event\r\nTIMEOUT: Second-300\r\n\r\n");assert(strstr(ctl.reply,"SID: uuid:"));
 char sid[48];const char *id=strstr(ctl.reply,"SID: ")+5;unsigned k=0;while(id[k]!='\r'&&k<sizeof sid-1){sid[k]=id[k];k++;}sid[k]=0;
 char renewal[256];snprintf(renewal,sizeof renewal,"SUBSCRIBE /av/event HTTP/1.1\r\nSID: %s\r\nTIMEOUT: Second-300\r\n\r\n",sid);http(renewal);
 set_uri(approximate?"approx.wav":"redirect");
 soap("Play","<Speed>1</Speed>");wait_pcm(8000);
 upnp_diagnostics d;upnp_get_diagnostics(&d);
 assert(d.wav_rate==rate&&d.wav_bits==bits&&d.http_status==200);
 if(approximate)assert(d.wav_size_adjusted);else assert(redirects==1&&d.http_redirects==1);
 soap("GetPositionInfo","");assert(strstr(ctl.reply,"<TrackURI>http://192.168.1.50:8080/"));
 soap("Pause","");assert(audio_paused);unsigned saved=pcm_total;ticks(2000);assert(pcm_total==saved);
 soap("Play","<Speed>1</Speed>");assert(!audio_paused);
 if(seek){
  soap("Seek","<Unit>REL_TIME</Unit><Target>00:00:01.000</Target>");
  for(unsigned i=0;!seek_connects&&i<30000;i++)pump();
  assert(seek_connects==1&&seek_events==1);
  wait_pcm(saved+10000);
  upnp_get_diagnostics(&d);assert(d.http_status==206);
 }else if(!approximate){
  unsigned previous_stops=stop_events;
  soap("SetNextAVTransportURI","<NextURI>http://192.168.1.50:8080/second.wav</NextURI><NextURIMetaData></NextURIMetaData>");
  for(unsigned i=0;i<200000;i++){pump();upnp_get_diagnostics(&d);if(d.gapless_transitions)break;}
  assert(d.gapless_transitions==1&&d.next_uri_accepted==1&&stop_events==previous_stops);
  soap("GetMediaInfo","");assert(strstr(ctl.reply,"<CurrentURI>http://192.168.1.50:8080/second.wav"));
 }
 soap("Stop","");ticks(2000);upnp_get_diagnostics(&d);
 assert(!upnp_active()&&d.control_faults==0&&notify&&d.notify_ok&&d.position_acks);
 char r[256];snprintf(r,sizeof r,"UNSUBSCRIBE /av/event HTTP/1.1\r\nSID: %s\r\n\r\n",sid);http(r);
 upnp_enable(false);assert(!upnp_enabled());
 printf("Native full UPnP PASS (%s): SOAP, SSDP, WAV, redirect, Pause/Play, %s, NOTIFY, position, Stop, Unsubscribe\n",seek?"seek":approximate?"approximate":highres?(bits==24?"192/24 gapless":"192/32 gapless"):"gapless",seek?"Range/206":approximate?"approximate sizes":"NextURI gapless");
}
