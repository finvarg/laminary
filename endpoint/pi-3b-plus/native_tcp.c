/* Native bounded TCP listener for HTTP. One unacknowledged segment per peer.
 * No dynamic allocation, external library, W5500 register/socket emulation.
 * The network core owns all transport state; web jobs cross cores by
 * acquire/release publication and a slot is never reused while the worker runs. */
#include "native_tcp.h"
#include "native_web.h"
#include "hw.h"

#define HTTP_PORT 80u
#define MSS 1200u
#define SYN 0x02u
#define FIN 0x01u
#define RST 0x04u
#define PSH 0x08u
#define ACK 0x10u
#define TIMEOUT 10000000u
#define RTO 250000u
#define MAX_RETRY 6u

enum { FREE, SYN_RCVD, ESTABLISHED, CLOSING, DEAD };
typedef struct {
 unsigned state;
 uint8_t mac[6];
 uint32_t ip;
 uint16_t port, mss, window;
 uint32_t rcv_nxt, snd_una, snd_nxt, last_activity, tx_tick;
 unsigned tx_flags,tx_len,tx_offset,sent,request_len,retries;
 uint32_t tx_seq;
 bool ack_due,peer_fin,job_started,job_ready,fin_acked;
} connection;
static connection con[WEB_SLOTS];
web_job web_jobs[WEB_SLOTS];
static tcp_send_fn send_segment;
static tcp_snapshot_fn snapshot;
static tcp_action_fn apply;
static uint32_t nonce;
static unsigned cursor;
static uint8_t output[24+MSS];

static uint32_t load(const uint32_t *p){return __atomic_load_n(p,__ATOMIC_ACQUIRE);}
static void store(uint32_t *p,uint32_t v){__atomic_store_n(p,v,__ATOMIC_RELEASE);}
static void wake(void){
#ifdef __aarch64__
 __asm__ volatile("dsb sy; sev" ::: "memory");
#endif
}
static bool seq_after(uint32_t a,uint32_t b){return (int32_t)(a-b)>0;}
static void drop(unsigned i){
 connection *c=&con[i];c->state=DEAD;
 if(load(&web_jobs[i].state)!=WEB_REQUEST){store(&web_jobs[i].state,WEB_IDLE);c->state=FREE;}
}
void tcp_init(tcp_send_fn send,tcp_snapshot_fn snap,tcp_action_fn action){
 send_segment=send;snapshot=snap;apply=action;
}
void tcp_abort_all(void){for(unsigned i=0;i<WEB_SLOTS;i++)if(con[i].state!=FREE)drop(i);}
static bool send_frame(connection *c,uint32_t seq,unsigned flags,unsigned offset,unsigned len,unsigned slot){
 unsigned h=(flags&SYN)?24:20;
 put_be16(output,HTTP_PORT);put_be16(output+2,c->port);
 put_be32(output+4,seq);put_be32(output+8,c->rcv_nxt);
 output[12]=(uint8_t)(h/4u<<4);output[13]=(uint8_t)flags;
 unsigned room=c->job_started?1u:WEB_REQUEST_CAP-c->request_len;
 put_be16(output+14,(uint16_t)room);put_be16(output+16,0);put_be16(output+18,0);
 if(flags&SYN){output[20]=2;output[21]=4;put_be16(output+22,MSS);}
 if(len){
  const web_job *j=&web_jobs[slot];
  for(unsigned k=0;k<len;k++){
   unsigned x=offset+k;
   output[h+k]=(uint8_t)(x<j->header_len?j->header[x]:j->body[x-j->header_len]);
  }
 }
 if(!send_segment(c->mac,c->ip,output,h+len))return false;
 c->ack_due=false;return true;
}
static bool transmit(unsigned i,unsigned flags,unsigned off,unsigned len,uint32_t now){
 connection *c=&con[i];
 if(!send_frame(c,c->snd_nxt,flags,off,len,i))return false;
 c->tx_flags=flags;c->tx_len=len;c->tx_offset=off;c->tx_seq=c->snd_nxt;
 c->snd_nxt+=len+((flags&(SYN|FIN))?1u:0u);c->tx_tick=now;c->retries=0;
 return true;
}
static unsigned peer_mss(const uint8_t *p,unsigned h){
 unsigned result=536;
 for(unsigned i=20;i<h;){
  unsigned type=p[i++];if(!type)break;if(type==1)continue;
  if(i>=h)break;unsigned size=p[i++];
  if(size<2||size-2>h-i)break;
  if(type==2&&size==4){unsigned v=be16(p+i);if(v>=64)result=v;}
  i+=size-2;
 }
 return result>MSS?MSS:result;
}
static bool request_done(const char *p,unsigned n){
 if(n<4)return false;
 return p[n-4]=='\r'&&p[n-3]=='\n'&&p[n-2]=='\r'&&p[n-1]=='\n';
}
static void enqueue(unsigned i){
 connection *c=&con[i];web_job *j=&web_jobs[i];
 if(c->job_started)return;
 c->job_started=true;j->request_len=c->request_len;j->request[j->request_len]=0;
 j->status_len=snapshot(j->status,sizeof j->status);
 store(&j->state,WEB_REQUEST);wake();
}
void tcp_receive(const uint8_t mac[6],uint32_t source,const uint8_t *p,unsigned n,uint32_t now){
 if(n<20||be16(p+2)!=HTTP_PORT)return;
 unsigned h=(p[12]>>4)*4;if(h<20||h>n)return;
 unsigned flags=p[13],len=n-h;uint16_t port=be16(p);
 uint32_t seq=be32(p+4),ack=be32(p+8);
 unsigned i,free=WEB_SLOTS;
 for(i=0;i<WEB_SLOTS;i++){
  if(con[i].state==FREE){if(free==WEB_SLOTS)free=i;continue;}
  if(con[i].state!=DEAD&&con[i].ip==source&&con[i].port==port)break;
 }
 if(i==WEB_SLOTS){
  if(!(flags&SYN)||(flags&(ACK|RST|FIN))||free==WEB_SLOTS)return;
  i=free;connection *c=&con[i];*c=(connection){0};
  c->ip=source;c->port=port;c->state=SYN_RCVD;c->mss=(uint16_t)peer_mss(p,h);
  c->window=be16(p+14);c->rcv_nxt=seq+1;c->last_activity=now;
  c->snd_una=c->snd_nxt=(now*2654435761u)^source^((uint32_t)port<<16)^++nonce;
  copy_bytes(c->mac,mac,6);
  (void)transmit(i,SYN|ACK,0,0,now);return;
 }
 connection *c=&con[i];
 if(flags&RST){drop(i);return;}
 if((flags&SYN)&&!(flags&ACK)&&c->state==SYN_RCVD){
  /* Same SYN retransmitted before the handshake completed. */
  if(seq+1==c->rcv_nxt&&c->tx_flags){c->tx_tick=now-RTO;}
  return;
 }
 if((flags&SYN)||!(flags&ACK))return;
 if(seq_after(ack,c->snd_nxt)||seq_after(c->snd_una,ack))return;
 c->last_activity=now;c->window=be16(p+14);
 if(c->tx_flags&&ack==c->snd_nxt){
  c->snd_una=ack;
  if(c->tx_flags&SYN)c->state=ESTABLISHED;
  if(c->tx_flags&FIN)c->fin_acked=true;
  c->sent+=c->tx_len;c->tx_flags=0;c->tx_len=0;
 }
 if(c->state==SYN_RCVD)return;
 if(len||(flags&FIN)){
  if(seq!=c->rcv_nxt){c->ack_due=true;return;}
  if(len){
   if(!c->job_started){
    unsigned room=WEB_REQUEST_CAP-c->request_len;
    unsigned take=len<room?len:room;
    copy_bytes((uint8_t *)web_jobs[i].request+c->request_len,p+h,take);
    c->request_len+=take;
    /* Search for the header terminator, not only the end of a TCP segment. */
    unsigned end=0;
    for(unsigned k=4;k<=c->request_len;k++)if(request_done(web_jobs[i].request,k)){end=k;break;}
    if(end||c->request_len==WEB_REQUEST_CAP){if(end)c->request_len=end;enqueue(i);}
   }
   c->rcv_nxt+=len;
  }
  if(flags&FIN){c->rcv_nxt++;c->peer_fin=true;if(!c->job_started)enqueue(i);}
  c->ack_due=true;
 }
}
void tcp_poll(uint32_t now){
 /* One slot per call, at most one transmit attempt. */
 unsigned i=cursor++%WEB_SLOTS;connection *c=&con[i];web_job *j=&web_jobs[i];
 if(c->state==FREE)return;
 if(c->state==DEAD){if(load(&j->state)!=WEB_REQUEST){store(&j->state,WEB_IDLE);c->state=FREE;}return;}
 if((uint32_t)(now-c->last_activity)>=TIMEOUT){drop(i);return;}
 if(c->tx_flags&&(uint32_t)(now-c->tx_tick)>=RTO){
  if(c->retries>=MAX_RETRY){drop(i);return;}
  if(send_frame(c,c->tx_seq,c->tx_flags,c->tx_offset,c->tx_len,i)){
   c->tx_tick=now;c->retries++;
  }
  return;
 }
 if(c->state==SYN_RCVD){if(!c->tx_flags)(void)transmit(i,SYN|ACK,0,0,now);return;}
 if(c->job_started&&!c->job_ready&&load(&j->state)==WEB_READY){
  c->job_ready=true;
  if(j->action&&!apply(j->action,j->value))web_busy(j);
 }
 if(c->ack_due){if(!send_frame(c,c->snd_nxt,ACK,0,0,i))return;}
 if(c->tx_flags)return;
 if(c->state==CLOSING){
  if(c->fin_acked&&c->peer_fin)drop(i);
  else if(c->fin_acked&&(uint32_t)(now-c->last_activity)>1000000u)drop(i);
  return;
 }
 if(!c->job_ready)return;
 unsigned total=j->header_len+j->body_len;
 if(c->sent<total){
  unsigned len=total-c->sent;
  if(len>c->mss)len=c->mss;if(len>c->window)len=c->window;
  if(len)(void)transmit(i,ACK|PSH,c->sent,len,now);
 }else if(transmit(i,FIN|ACK,0,0,now))c->state=CLOSING;
}
