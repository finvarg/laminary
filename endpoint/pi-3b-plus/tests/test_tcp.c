#include "native_tcp.h"
#include "native_web.h"
#include "hw.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t last[1600];static unsigned last_len,sends,applied;
static unsigned action,value;static uint32_t now=1000;
static const uint8_t mac[6]={2,1,2,3,4,5};
static const uint32_t ip=0xc0a80132;
static const unsigned sport=50234;static unsigned dport=80;
static uint32_t peer_seq=0xffffff00u, server_seq;
static bool emit(const uint8_t *m,uint32_t dst,const uint8_t *p,unsigned n){
 assert(!memcmp(m,mac,6)&&dst==ip&&n<=sizeof last);
 memcpy(last,p,n);last_len=n;sends++;return true;
}
static unsigned snapshot(char *p,unsigned n){const char *v="{\"ok\":true}";assert(n>=strlen(v));memcpy(p,v,strlen(v));return strlen(v);}
static bool apply(unsigned a,unsigned v){action=a;value=v;applied++;return true;}
static void packet(uint8_t flags,uint32_t seq,uint32_t ack,const char *data,unsigned len){
 uint8_t p[1500]={0};assert(len+20<=sizeof p);put_be16(p,sport);put_be16(p+2,dport);put_be32(p+4,seq);put_be32(p+8,ack);
 p[12]=0x50;p[13]=flags;put_be16(p+14,4096);if(len)memcpy(p+20,data,len);
 tcp_receive(mac,ip,p,len+20,now);
}
static void worker(void){for(unsigned i=0;i<WEB_SLOTS;i++)if(web_jobs[i].state==WEB_REQUEST){web_handle(&web_jobs[i]);web_jobs[i].state=WEB_READY;}}
static void poll(void){for(unsigned i=0;i<16;i++){worker();tcp_poll(now);}}
static void connect_peer(void){
 packet(2,peer_seq,0,0,0);poll();assert(last[13]==0x12);
 server_seq=be32(last+4)+1;peer_seq++;
 packet(0x10,peer_seq,server_seq,0,0);poll();
}
static char body[16000];
static unsigned request(const char *s,bool retry){
 unsigned n=strlen(s),part=n/2,prior=sends;
 packet(0x18,peer_seq,server_seq,s,part);peer_seq+=part;poll();
 assert(sends>prior&&last[13]==0x10);
 // A duplicated first segment receives an ACK, not a second request.
 packet(0x18,peer_seq-part,server_seq,s,part);poll();
 packet(0x18,peer_seq,server_seq,s+part,n-part);peer_seq+=n-part;poll();
 unsigned result=0;
 for(unsigned i=0;i<100;i++){
  unsigned h=(last[12]>>4)*4,len=last_len-h;
  if(last[13]&1){
   assert(!len);server_seq=be32(last+4)+1;
   packet(0x11,peer_seq,server_seq,0,0);peer_seq++;poll();break;
  }
  assert(len&&be32(last+4)==server_seq);
  assert(result+len<sizeof body);
  if(retry){unsigned old=sends;now+=300000;poll();assert(sends>old&&be32(last+4)==server_seq&&last_len==h+len);retry=false;}
  memcpy(body+result,last+h,len);result+=len;server_seq+=len;
  packet(0x10,peer_seq,server_seq,0,0);poll();
 }
 body[result]=0;return result;
}
int main(void){
 tcp_init(emit,snapshot,apply);
 connect_peer();
 unsigned n=request("GET /status HTTP/1.1\r\nHost: endpoint\r\n\r\n",true);
 assert(n>12&&strstr(body,"HTTP/1.1 200 OK")&&strstr(body,"{\"ok\":true}"));
 connect_peer();n=request("GET / HTTP/1.1\r\nHost: endpoint\r\n\r\n",false);
 assert(n>5000&&strstr(body,"Laminary Endpoint")&&strstr(body,"Disable web interface during playback")&&strstr(body,"<select id=\"input_mode\"")&&strstr(body,">UPnP</option>")&&!strstr(body,"UPnP (PCM WAV)"));
 connect_peer();request("POST /command?buffer=16 HTTP/1.1\r\nX-Laminary: 1\r\n\r\n",false);
 assert(strstr(body,"200 OK")&&applied==1&&action==WEB_ACTION_BUFFER&&value==16);
 connect_peer();request("POST /command?block=64 HTTP/1.1\r\n\r\n",false);
 assert(strstr(body,"403 Forbidden")&&applied==1);
 connect_peer();request("POST /command?buffer=999 HTTP/1.1\r\nX-Laminary: 1\r\n\r\n",false);
 assert(strstr(body,"400 Bad Request")&&applied==1);
 connect_peer();request("POST /command?reset=1 HTTP/1.1\r\nX-Laminary: 1\r\n\r\n",false);
 assert(strstr(body,"200 OK")&&applied==2&&action==WEB_ACTION_RESET&&value==1);
 connect_peer();request("POST /command?usb_pace=125 HTTP/1.1\r\nX-Laminary: 1\r\n\r\n",false);
 assert(strstr(body,"200 OK")&&applied==3&&action==WEB_ACTION_USB_PACE&&value==125);
 connect_peer();request("POST /command?usb_pace=126 HTTP/1.1\r\nX-Laminary: 1\r\n\r\n",false);
 assert(strstr(body,"400 Bad Request")&&applied==3);
 connect_peer();request("POST /command?input_mode=1 HTTP/1.1\r\nX-Laminary: 1\r\n\r\n",false);
 assert(strstr(body,"200 OK")&&applied==4&&action==WEB_ACTION_UPNP&&value==1);
 connect_peer();request("POST /command?input_mode=0 HTTP/1.1\r\nX-Laminary: 1\r\n\r\n",false);
 assert(strstr(body,"200 OK")&&applied==5&&action==WEB_ACTION_UPNP&&value==0);
 connect_peer();request("POST /command?input_mode=2 HTTP/1.1\r\nX-Laminary: 1\r\n\r\n",false);
 assert(strstr(body,"400 Bad Request")&&applied==5);
 puts("Native TCP/HTTP PASS: SYN/ACK, split request, duplicate, RTO, multi-segment HTML, FIN, validated settings.");
}
