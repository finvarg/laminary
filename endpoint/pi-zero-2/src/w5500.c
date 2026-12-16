#include "w5500.h"
static bool reg(wiz *w,uint16_t a,bool wr,uint8_t *b,size_t n) {return w->transfer(w->context,a,(uint8_t)(1+4*w->socket),wr,b,n);}
static bool word(wiz *w,uint16_t a,uint16_t *v) {uint8_t b[2]; if(!reg(w,a,false,b,2))return false; *v=(uint16_t)((b[0]<<8)|b[1]);return true;}
static bool putword(wiz *w,uint16_t a,uint16_t v) {uint8_t b[2]={(uint8_t)(v>>8),(uint8_t)v};return reg(w,a,true,b,2);}
int wiz_udp_receive(wiz *w,uint8_t *out,size_t cap) {
    uint16_t n,m,rd; uint8_t h[8];
    if(!w || !w->transfer || w->socket>7 || !out)return -1;
    for(unsigned i=0;i<8;i++){if(!word(w,0x26,&n)||!word(w,0x26,&m))return -1;if(n==m)goto stable;} return -1;
stable:
    if(n<8)return 0;
    if(!word(w,0x28,&rd))return -1;
    uint8_t block=(uint8_t)(3+4*w->socket);
    if(!w->transfer(w->context,rd,block,false,h,8))return -1;
    uint16_t len=(uint16_t)((h[6]<<8)|h[7]);
    if((unsigned)len+8>n)return 0;
    bool fits=len>0 && len<=cap;
    if(fits && !w->transfer(w->context,(uint16_t)(rd+8),block,false,out,len))return -1;
    if(!putword(w,0x28,(uint16_t)(rd+8+len)))return -1;
    uint8_t cmd=0x40;
    if(!reg(w,1,true,&cmd,1))return -1;
    for(unsigned i=0;i<1000;i++){if(!reg(w,1,false,&cmd,1))return -1;if(!cmd)return fits?(int)len:-2;}
    return -1;
}
int wiz_tcp_receive(wiz *w,uint8_t *out,size_t length) {
    uint16_t n,m,rd; uint8_t cmd=0x40;
    if(!w||!w->transfer||w->socket>7||!out||!length||length>16384)return -1;
    for(unsigned i=0;i<8;i++){if(!word(w,0x26,&n)||!word(w,0x26,&m))return -1;if(n==m)goto stable;}return -1;
stable:
    if(n<length)return 0;
    if(!word(w,0x28,&rd)||!w->transfer(w->context,rd,(uint8_t)(3+4*w->socket),false,out,length)||!putword(w,0x28,(uint16_t)(rd+length))||!reg(w,1,true,&cmd,1))return -1;
    for(unsigned i=0;i<1000;i++){if(!reg(w,1,false,&cmd,1))return -1;if(!cmd)return (int)length;}
    return -1;
}
