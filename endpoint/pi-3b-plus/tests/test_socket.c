#include "native_socket.h"
#include "hw.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define IP 0xc0a80132u
static const uint8_t mac[6]={2,1,2,3,4,5};
static uint8_t last[1500];static unsigned last_len,sends,local;static uint32_t now=1000,seq=0xfffffff0u,ack;
static bool emit(const uint8_t *m,uint32_t ip,const uint8_t *p,unsigned n){assert(ip==IP&&!memcmp(m,mac,6)&&n<=sizeof last);memcpy(last,p,n);last_len=n;sends++;return true;}
static bool arp(uint32_t ip){assert(ip==IP);ns_arp(mac,ip);return true;}
static void tick(void){for(unsigned i=0;i<8;i++)ns_poll(now);}
static void incoming(unsigned flags,uint32_t s,uint32_t a,unsigned win,const uint8_t *data,unsigned n){
 uint8_t p[1500]={0};put_be16(p,8080);put_be16(p+2,local);put_be32(p+4,s);put_be32(p+8,a);p[12]=0x50;p[13]=(uint8_t)flags;put_be16(p+14,(uint16_t)win);
 if(n)memcpy(p+20,data,n);ns_receive(mac,IP,p,n+20,now);
}
int main(void){
 ns_init(emit,arp);assert(ns_connect(NS_MEDIA_A,IP,8080));tick();assert(last[13]==2);local=be16(last);uint32_t syn=be32(last+4);
 now+=300000;tick();assert(last[13]==2&&be32(last+4)==syn&&ns_retransmissions==1);
 ack=syn+1;incoming(0x12,seq++,ack,4096,0,0);tick();assert(ns_state(NS_MEDIA_A)==NS_ESTABLISHED);
 char req[1200];memset(req,'x',sizeof req);assert(ns_send(NS_MEDIA_A,req,sizeof req));tick();assert(last[13]==0x18&&last_len==556);unsigned n=last_len-20;
 incoming(0x10,seq,ack+10,4096,0,0);now+=300000;tick();assert(be32(last+4)==ack+10&&last_len==20+n-10);
 incoming(0x10,seq,ack+n,4096,0,0);ack+=n;tick();assert(last_len==556);
 incoming(0x10,seq,ack+536,4096,0,0);ack+=536;tick();assert(last_len==148);
 incoming(0x10,seq,ack+128,4096,0,0);ack+=128;assert(!ns_sending(NS_MEDIA_A));
 uint8_t payload[1200],out[1200];memset(payload,0x55,sizeof payload);
 incoming(0x18,seq+20,ack,4096,payload,20);assert(!ns_available(NS_MEDIA_A));
 incoming(0x18,seq,ack,4096,payload,1200);incoming(0x18,seq,ack,4096,payload,1200);seq+=1200;
 assert(ns_available(NS_MEDIA_A)==1200&&ns_read(NS_MEDIA_A,out,1200)&&!memcmp(out,payload,1200));
 // Exhaust actual receive window and then reopen it.
 unsigned remaining=8192;while(remaining){unsigned k=remaining<1200?remaining:1200;incoming(0x18,seq,ack,4096,payload,k);seq+=k;remaining-=k;}
 tick();assert(be16(last+14)==0&&ns_available(NS_MEDIA_A)==8192);
 assert(ns_read(NS_MEDIA_A,out,1200));tick();assert(be16(last+14)==1200);
 while(ns_available(NS_MEDIA_A)){unsigned k=ns_available(NS_MEDIA_A);if(k>sizeof out)k=sizeof out;assert(ns_read(NS_MEDIA_A,out,k));}
 incoming(0x10,seq,ack,0,0,0);assert(ns_send(NS_MEDIA_A,"x",1));now+=300000;tick();assert(last_len==21&&last[20]=='x');
 incoming(0x10,seq,++ack,4096,0,0);assert(!ns_sending(NS_MEDIA_A));
 incoming(0x11,seq++,ack,4096,0,0);assert(ns_state(NS_MEDIA_A)==NS_PEER_CLOSED);
 assert(ns_shutdown(NS_MEDIA_A));tick();assert(last[13]==0x11);
 incoming(0x10,seq,ack+1,4096,0,0);tick();assert(ns_state(NS_MEDIA_A)==NS_CLOSED);
 puts("Native socket PASS: SYN/retransmit, split TX, partial ACK recovery, reorder/duplicate, zero-window reopening/persist, FIN.");
}
