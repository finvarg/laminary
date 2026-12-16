#include "w5500.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
typedef struct {uint8_t rx[16384]; uint16_t rd,n; unsigned ack;} mock;
static bool bus(void *ctx,uint16_t a,uint8_t block,bool wr,uint8_t *p,size_t n){
 mock *m=ctx;
 if(block==3&&!wr){for(size_t i=0;i<n;i++)p[i]=m->rx[(a+i)%sizeof m->rx];return true;}
 if(block!=1)return false;
 if(a==0x26&&!wr&&n==2){p[0]=m->n>>8;p[1]=m->n;return true;}
 if(a==0x28&&n==2){if(wr)m->rd=(uint16_t)((p[0]<<8)|p[1]);else{p[0]=m->rd>>8;p[1]=m->rd;}return true;}
 if(a==1&&n==1){if(wr){assert(*p==0x40);m->ack++;m->n=0;}else *p=0;return true;}return false;
}
int main(void){mock m={0};wiz w={bus,&m,0};uint8_t out[16];assert(wiz_udp_receive(&w,out,sizeof out)==0);m.rd=16380;m.n=12;uint8_t pkt[12]={1,2,3,4,0,1,0,4,9,8,7,6};for(unsigned i=0;i<12;i++)m.rx[(m.rd+i)%sizeof m.rx]=pkt[i];assert(wiz_udp_receive(&w,out,sizeof out)==4);assert(!memcmp(out,pkt+8,4)&&m.rd==16392&&m.ack==1);m.rd=65530;m.n=3;assert(wiz_tcp_receive(&w,out,4)==0);m.n=4;for(unsigned i=0;i<4;i++)m.rx[(m.rd+i)%sizeof m.rx]=(uint8_t)(i+1);assert(wiz_tcp_receive(&w,out,4)==4&&m.rd==65534&&out[3]==4);puts("PASS W5500 UDP and TCP, partial TCP, ring wrap, RECV acknowledgement");}
