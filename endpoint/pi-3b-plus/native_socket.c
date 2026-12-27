/* Native bounded TCP connections: two media streams, one event callback,
 * one passive UPnP control listener. No chip registers or socket emulation.
 * Ownership: network core only; caller consumes bytes and gets real window
 * backpressure. One outstanding segment per socket. */
#include "native_socket.h"
#include "hw.h"
#include "native_bulk.h"
#define SYN 2u
#define ACK 16u
#define FIN 1u
#define RST 4u
#define PSH 8u
#define MSS 1200u
#define RTO 250000u
#define RETRIES 10u
enum phase { DEAD,LISTEN,ARP,SYN_OUT,SYN_IN,OPEN,PEER_FIN,FIN_WAIT };
typedef struct {
 enum phase phase;
 uint32_t ip,una,snd,rcv,last_tx,last_rx;
 uint16_t local,remote,mss,window,last_window;
 uint8_t mac[6],*rx;
 unsigned cap,rd,wr,tx_len,tx_sent,tx_acked,tries;
 bool mac_ready,ack_due,finish,peer_fin;
 uint8_t tx[1536];
} socket;
static socket sockets[NS_COUNT];
static _Alignas(64) uint8_t media_a[8192],media_b[4096],events[1024],control[8192];
static tcp_send_fn send_segment;
static ns_arp_fn request_arp;
static uint32_t nonce;
static unsigned port=49153,cursor;
uint32_t ns_rx_bytes,ns_retransmissions;
static uint8_t segment[24+MSS];
static unsigned used(const socket *s){return s->wr-s->rd;}
static unsigned room(const socket *s){return s->cap-used(s);}
static void reset(socket *s){uint8_t *rx=s->rx;unsigned cap=s->cap;volatile uint8_t *p=(volatile uint8_t *)s;for(unsigned i=0;i<offsetof(socket,tx);i++)p[i]=0;s->rx=rx;s->cap=cap;}
static bool after(uint32_t a,uint32_t b){return (int32_t)(a-b)>0;}
static bool send(socket *s,uint32_t seq,unsigned flags,unsigned off,unsigned n){
 unsigned h=flags&SYN?24:20;
 put_be16(segment,s->local);put_be16(segment+2,s->remote);
 put_be32(segment+4,seq);put_be32(segment+8,(flags&ACK)?s->rcv:0);
 segment[12]=(uint8_t)(h/4u<<4);segment[13]=(uint8_t)flags;
 unsigned window=room(s);put_be16(segment+14,(uint16_t)window);
 put_be16(segment+16,0);put_be16(segment+18,0);
 if(flags&SYN){segment[20]=2;segment[21]=4;put_be16(segment+22,MSS);}
 if(n)copy_bytes(segment+h,s->tx+off,n);
 if(!send_segment(s->mac,s->ip,segment,h+n))return false;
 s->ack_due=false;s->last_window=(uint16_t)window;return true;
}
void ns_init(tcp_send_fn t,ns_arp_fn a){
 send_segment=t;request_arp=a;
 sockets[NS_MEDIA_A].rx=media_a;sockets[NS_MEDIA_A].cap=sizeof media_a;
 sockets[NS_MEDIA_B].rx=media_b;sockets[NS_MEDIA_B].cap=sizeof media_b;
 sockets[NS_EVENTS].rx=events;sockets[NS_EVENTS].cap=sizeof events;
 sockets[NS_CONTROL].rx=control;sockets[NS_CONTROL].cap=sizeof control;
}
static unsigned next_port(void){
 for(unsigned i=0;i<16382;i++){
  if(++port>65534)port=49154;bool used=false;
  for(unsigned j=0;j<NS_COUNT;j++)if(sockets[j].phase!=DEAD&&sockets[j].local==port)used=true;
  if(!used)return port;
 }
 return 0;
}
void ns_close(unsigned id){
 socket *s=&sockets[id];
 if(s->phase==OPEN||s->phase==PEER_FIN||s->phase==FIN_WAIT||s->phase==SYN_IN)(void)send(s,s->snd,RST|ACK,0,0);
 reset(s);
}
bool ns_connect(unsigned id,uint32_t ip,unsigned remote){
 if(id>=NS_CONTROL||!remote||remote>65535||!ip)return false;
 ns_close(id);socket *s=&sockets[id];unsigned local=next_port();if(!local)return false;
 s->ip=ip;s->local=(uint16_t)local;s->remote=(uint16_t)remote;s->mss=536;s->phase=ARP;
 return true;
}
bool ns_listen(unsigned id,unsigned local){
 if(id!=NS_CONTROL||!local||local>65535)return false;
 ns_close(id);sockets[id].phase=LISTEN;sockets[id].local=(uint16_t)local;return true;
}
enum ns_state ns_state(unsigned id){
 switch(sockets[id].phase){case LISTEN:return NS_LISTEN;case ARP:case SYN_IN:case SYN_OUT:return NS_CONNECTING;
 case OPEN:return NS_ESTABLISHED;case PEER_FIN:return NS_PEER_CLOSED;case FIN_WAIT:return NS_CLOSING;default:return NS_CLOSED;}
}
uint32_t ns_peer(unsigned id){return sockets[id].ip;}
unsigned ns_available(unsigned id){return used(&sockets[id]);}
bool ns_read(unsigned id,uint8_t *p,unsigned n){
 socket *s=&sockets[id];if(n>used(s))return false;
 unsigned off=s->rd&(s->cap-1u),first=s->cap-off;if(first>n)first=n;
 bulk_copy(p,s->rx+off,first);if(n>first)bulk_copy(p+first,s->rx,n-first);
 s->rd+=n;
 /* Do not send an ACK for every byte of a parsed HTTP header. Reopen
  * the window in MSS-sized steps, or promptly from zero. */
 unsigned win=room(s);if(win>s->last_window&&(win-s->last_window>=MSS||s->last_window==0))s->ack_due=true;
 return true;
}
bool ns_sending(unsigned id){socket *s=&sockets[id];return s->tx_len!=0;}
bool ns_send(unsigned id,const char *data,unsigned len){
 socket *s=&sockets[id];if((s->phase!=OPEN&&s->phase!=PEER_FIN)||s->finish||s->tx_len||!len||len>sizeof s->tx)return false;
 copy_bytes(s->tx,(const uint8_t *)data,len);s->tx_len=len;s->tx_sent=s->tx_acked=0;return true;
}
bool ns_shutdown(unsigned id){
 socket *s=&sockets[id];if(s->phase!=OPEN&&s->phase!=PEER_FIN)return false;s->finish=true;return true;
}
static unsigned peer_mss(const uint8_t *p,unsigned h){
 unsigned m=536;
 for(unsigned i=20;i<h;){unsigned t=p[i++];if(!t)break;if(t==1)continue;if(i>=h)break;unsigned k=p[i++];if(k<2||k-2>h-i)break;if(t==2&&k==4){unsigned v=be16(p+i);if(v>=64)m=v;}i+=k-2;}
 return m>MSS?MSS:m;
}
void ns_arp(const uint8_t mac[6],uint32_t ip){
 for(unsigned i=0;i<NS_COUNT;i++){socket *s=&sockets[i];if(s->phase==ARP&&s->ip==ip){copy_bytes(s->mac,mac,6);s->mac_ready=true;}}
}
void ns_receive(const uint8_t mac[6],uint32_t ip,const uint8_t *p,unsigned n,uint32_t now){
 if(n<20)return;unsigned h=(p[12]>>4)*4;if(h<20||h>n)return;
 unsigned src=be16(p),dst=be16(p+2),flags=p[13],len=n-h;
 uint32_t seq=be32(p+4),ack=be32(p+8);
 socket *s=0;
 for(unsigned i=0;i<NS_COUNT;i++){socket *c=&sockets[i];if(c->phase!=DEAD&&c->local==dst&&(c->phase==LISTEN||(c->remote==src&&c->ip==ip))){s=c;break;}}
 if(!s)return;
 if(s->phase==LISTEN){
  if(!(flags&SYN)||(flags&(ACK|RST|FIN)))return;
  s->ip=ip;s->remote=(uint16_t)src;s->mss=(uint16_t)peer_mss(p,h);s->window=be16(p+14);
  s->rcv=seq+1;s->una=s->snd=now*2654435761u^ip^++nonce;s->last_rx=now;s->phase=SYN_IN;copy_bytes(s->mac,mac,6);return;
 }
 if(flags&RST){reset(s);return;}
 if(s->phase==SYN_OUT){
  if((flags&(SYN|ACK))!=(SYN|ACK)||s->snd==s->una||ack!=s->snd)return;
  s->rcv=seq+1;s->una=ack;s->mss=(uint16_t)peer_mss(p,h);s->window=be16(p+14);s->tries=0;s->last_rx=now;s->ack_due=true;s->phase=OPEN;return;
 }
 if(s->phase==SYN_IN){
  if((flags&SYN)&&!(flags&ACK)&&seq+1==s->rcv){if(s->snd!=s->una)s->last_tx=now-RTO;return;}
  if(!(flags&ACK)||(flags&SYN)||s->snd==s->una||ack!=s->snd||seq!=s->rcv)return;
  s->una=ack;s->phase=OPEN;s->tries=0;
 }
 if(s->phase!=OPEN&&s->phase!=PEER_FIN&&s->phase!=FIN_WAIT)return;
 if((flags&SYN)||!(flags&ACK)){s->ack_due=true;return;}
 if(after(ack,s->snd))return;
 if(after(ack,s->una)){
  unsigned delta=ack-s->una;s->una=ack;s->tries=0;
  if(s->tx_len){
   if(delta>s->tx_sent-s->tx_acked){reset(s);return;}
   s->tx_acked+=delta;
   if(s->tx_acked==s->tx_len){s->tx_len=s->tx_sent=s->tx_acked=0;}
  }
 }
 s->window=be16(p+14);s->last_rx=now;
 if(len||(flags&FIN)){
  if(seq!=s->rcv||len>room(s)||s->peer_fin){s->ack_due=true;return;}
  unsigned off=s->wr&(s->cap-1u),first=s->cap-off;if(first>len)first=len;
  bulk_copy(s->rx+off,p+h,first);if(len>first)bulk_copy(s->rx,p+h+first,len-first);
  s->wr+=len;s->rcv+=len;ns_rx_bytes+=len;
  if(flags&FIN){s->rcv++;s->peer_fin=true;if(s->phase==OPEN)s->phase=PEER_FIN;}
  s->ack_due=true;
 }
}
static void poll_one(socket *s,uint32_t now){
 if(s->phase==DEAD||s->phase==LISTEN)return;
 if(s->phase==ARP){
  if(s->mac_ready){s->phase=SYN_OUT;s->una=s->snd=now*2654435761u^s->ip^++nonce;s->tries=0;}
  else{if(!s->tries||now-s->last_tx>=RTO){if(s->tries>=RETRIES){reset(s);return;}if(request_arp(s->ip)){s->last_tx=now;s->tries++;}}return;}
 }
 if(s->phase==SYN_OUT||s->phase==SYN_IN){
  if(!s->tries||now-s->last_tx>=RTO){
   if(s->tries>=RETRIES){reset(s);return;}
   unsigned flags=SYN|(s->phase==SYN_IN?ACK:0);
   if(send(s,s->una,flags,0,0)){s->snd=s->una+1;s->last_tx=now;if(s->tries)ns_retransmissions++;s->tries++;}
  }return;
 }
 if(s->phase==FIN_WAIT){
  if(s->ack_due){if(!send(s,s->snd,ACK,0,0))return;}
  if(s->una==s->snd&&s->peer_fin){reset(s);return;}
  if(s->una!=s->snd&&now-s->last_tx>=RTO){
   if(s->tries>=RETRIES){reset(s);return;}if(send(s,s->una,FIN|ACK,0,0)){s->last_tx=now;s->tries++;ns_retransmissions++;}
  }return;
 }
 if(s->tx_len&&s->tx_sent!=s->tx_acked){
  if(now-s->last_tx>=RTO){
   if(s->tries>=RETRIES){reset(s);return;}
   if(send(s,s->una,ACK|PSH,s->tx_acked,s->tx_sent-s->tx_acked)){s->last_tx=now;s->tries++;ns_retransmissions++;}
   return;
  }
 }
 if(s->tx_len&&s->tx_sent==s->tx_acked){
  unsigned n=s->tx_len-s->tx_sent;if(n>s->mss)n=s->mss;if(n>s->window)n=s->window;
  if(n){if(send(s,s->snd,ACK|PSH,s->tx_sent,n)){s->snd+=n;s->tx_sent+=n;s->last_tx=now;s->tries=0;}return;}
  /* Persist probe: send just one byte at SND.NXT after a closed peer
   * window. If not accepted it remains unacknowledged and is retried
   * by the normal bounded retransmission path. */
  if(!s->window&&now-s->last_tx>=RTO){
   if(send(s,s->snd,ACK|PSH,s->tx_sent,1)){s->snd++;s->tx_sent++;s->last_tx=now;s->tries=0;}return;
  }
 }
 if(s->finish&&!s->tx_len){if(send(s,s->snd,FIN|ACK,0,0)){s->snd++;s->phase=FIN_WAIT;s->last_tx=now;s->tries=0;}return;}
 if(s->ack_due)(void)send(s,s->snd,ACK,0,0);
}
void ns_poll(uint32_t now){poll_one(&sockets[cursor++%NS_COUNT],now);}
