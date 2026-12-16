#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "w5500.h"
#include "pcm.h"
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define GPIO 0x3f200000u
#define SPI 0x3f204000u
#define CS 1u
#define TA (1u<<7)
static void gpio_alt(unsigned p,unsigned alt){ unsigned a=GPIO+4*(p/10),s=(p%10)*3; REG(a)=(REG(a)&~(7u<<s))|(alt<<s); }
static bool waitmask(uint32_t m){for(unsigned i=0;i<1000000;i++)if(REG(SPI)&m)return true;return false;}
static bool spi_byte(uint8_t tx,uint8_t *rx){if(!waitmask(1u<<18))return false;REG(SPI+4)=tx;if(!waitmask(1u<<17))return false;*rx=(uint8_t)REG(SPI+4);return true;}
static bool transfer(void *ctx,uint16_t addr,uint8_t block,bool wr,uint8_t *p,size_t n){(void)ctx;uint8_t ignored;REG(SPI)=CS|0x30;REG(SPI)=CS|TA;bool ok=spi_byte(addr>>8,&ignored)&&spi_byte(addr,&ignored)&&spi_byte((uint8_t)((block<<3)|(wr?4:0)),&ignored);for(size_t i=0;ok&&i<n;i++){uint8_t r;ok=spi_byte(wr?p[i]:0,&r);if(ok&&!wr)p[i]=r;}if(ok)ok=waitmask(1u<<16);REG(SPI)=CS;return ok;}
static bool write8(uint16_t a,uint8_t b,uint8_t v){return transfer(0,a,b,true,&v,1);}
static bool read8(uint16_t a,uint8_t b,uint8_t *v){return transfer(0,a,b,false,v,1);}
static bool command(uint8_t v){if(!write8(1,1,v))return false;for(unsigned i=0;i<1000;i++){if(!read8(1,1,&v))return false;if(!v)return true;}return false;}
static pcm_queue q;
static uint8_t packet[SCREAM_MAX];
volatile uint32_t diagnostic_stage, diagnostic_packets, diagnostic_errors;
static const uint8_t ip[4]={192,168,1,82};
void kernel_main(void){
 for(unsigned p=7;p<=11;p++)gpio_alt(p,4);REG(SPI)=CS|0x30;REG(SPI+8)=64; /* conservative initial SPI divider */
 uint8_t v=0; diagnostic_stage=1;if(!read8(0x39,0,&v)||v!=4)goto fail;
 diagnostic_stage=2;if(!write8(0,0,0x80))goto fail;for(unsigned i=0;i<1000000;i++){if(!read8(0,0,&v))goto fail;if(!(v&0x80))break;if(i==999999)goto fail;}
 uint8_t mac[]={2,0x53,0x43,0x52,0,0x52},mask[]={255,255,255,0},gateway[]={0,0,0,0},addr[4];for(unsigned i=0;i<4;i++)addr[i]=ip[i];
 if(!transfer(0,1,0,true,gateway,4)||!transfer(0,5,0,true,mask,4)||!transfer(0,9,0,true,mac,6)||!transfer(0,15,0,true,addr,4))goto fail;
 for(unsigned s=0;s<8;s++){if(!write8(0x1e,(uint8_t)(1+4*s),s?0:16)||!write8(0x1f,(uint8_t)(1+4*s),s?0:2))goto fail;}
 uint8_t port[]={0x0f,0xab}; /* 4011 */
 if(!write8(0,1,2)||!transfer(0,4,1,true,port,2)||!command(1)||!read8(3,1,&v)||v!=0x22)goto fail;
 diagnostic_stage=3;wiz w={transfer,0,0};pcm_frame out[288];
 for(;;){int n=wiz_udp_receive(&w,packet,sizeof packet);if(n>0){diagnostic_packets++;pcm_result r=pcm_ingest(&q,packet,(size_t)n);if(r==PCM_FORMAT_CHANGE){pcm_reset_format(&q);r=pcm_ingest(&q,packet,(size_t)n);}if(r==PCM_OK)while(pcm_count(&q))pcm_take(&q,out,pcm_count(&q)>288?288:pcm_count(&q));else diagnostic_errors++;}else if(n<0)diagnostic_errors++;}
fail: diagnostic_stage=0xffffffffu;for(;;)__asm__ volatile("wfe");
}
