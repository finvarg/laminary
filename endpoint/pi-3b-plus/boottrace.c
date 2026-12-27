/* Diagnostic build only. Write the content of a preallocated, recognized
 * one-sector TRACE.TXT in our own image. Never modify FAT, directory, MBR,
 * another file, or runtime audio/network activity. */
#include "boottrace.h"
#include "hw.h"
#include "sd_card.h"
#define MARK "LAMINARY_BOOT_TRACE_V1"
static uint8_t sector[512],logbuf[512];
static unsigned used;
static uint32_t trace_lba;
static bool enabled;
static bool match(const uint8_t *p,const char *s){while(*s){if(*p++!=(uint8_t)*s++)return false;}return true;}
static void append(const char *s){while(*s&&used<sizeof logbuf-1)logbuf[used++]=(uint8_t)*s++;}
static void hex32(uint32_t n){
 const char *h="0123456789ABCDEF";
 for(unsigned i=0;i<8&&used<sizeof logbuf-1;i++)logbuf[used++]=h[(n>>(28u-i*4u))&15u];
}
static bool trace_find(void){
 if(!sd_card_read(0,sector)||!match(sector+384,"LAMINARY-NET-IP1")||le16(sector+510)!=0xaa55u)return false;
 uint32_t start=le32(sector+454),total=le32(sector+458);
 if(start!=2048u||total!=131072u||sector[450]!=0x0cu)return false;
 if(!sd_card_read(start,sector)||le16(sector+510)!=0xaa55u||
    le16(sector+11)!=512||sector[13]!=1||sector[16]!=2||le32(sector+44)!=2)return false;
 uint32_t res=le16(sector+14),fat=le32(sector+36);
 if(res!=32u||!fat||fat>2048u||le32(sector+32)!=total)return false;
 uint32_t first=start+res+2u*fat;
 if(first>=start+total||!sd_card_read(first,sector))return false;
 uint32_t cl=0;
 for(unsigned i=0;i<512;i+=32){
  const uint8_t *e=sector+i;
  if(e[0]==0)break;
  if(e[0]==0xe5||e[11]!=0x20||!match(e,"TRACE   TXT"))continue;
  if(le32(e+28)!=512u)return false;
  cl=((uint32_t)le16(e+20)<<16)|le16(e+26);
  break;
 }
 if(cl<3||cl>=total-(first-start)+2u)return false;
 if(!sd_card_read(start+res+cl/128u,sector))return false;
 if((le32(sector+(cl%128u)*4u)&0x0fffffffu)<0x0ffffff8u)return false;
 uint32_t lba=first+cl-2;
 if(!sd_card_read(lba,sector)||!match(sector,MARK))return false;
 trace_lba=lba;
 return true;
}
void boottrace_start(void){
 if(!sd_card_init()||!trace_find())return;
 for(unsigned i=0;i<sizeof logbuf;i++)logbuf[i]=' ';
 used=0;enabled=true;append(MARK "\r\n" "0.2.1 " BUILD_ID "\r\n");
 boottrace_note("C_ENTRY SD_OK",0,0);
}
static void append_note(const char *msg,uint32_t a,uint32_t b){
 append(msg);append(" ");hex32(a);append(" ");hex32(b);append("\r\n");
}
void boottrace_note(const char *msg,uint32_t a,uint32_t b){
 if(!enabled)return;
 append_note(msg,a,b);
 if(!sd_card_write(trace_lba,logbuf))enabled=false;
}
void boottrace_finish(void){enabled=false;}

/* A second checkpoint replaces the verbose enumeration log after successful
 * enumeration. This remains a single-sector, preallocated diagnostic file. */
static bool restart_log(bool reinit){
 if(!enabled){
  if(!reinit||!sd_card_init()||!trace_find())return false;
  enabled=true;
 }
 for(unsigned i=0;i<sizeof logbuf;i++)logbuf[i]=' ';
 used=0;append(MARK "\r\n" "0.2.1 " BUILD_ID "\r\n");
 return true;
}
void boottrace_checkpoint(const char *msg,uint32_t a,uint32_t b){
 if(!restart_log(true))return;
 append_note(msg,a,b);
 if(!sd_card_write(trace_lba,logbuf))enabled=false;
}
/* Completed boot, then eight seconds idle. Exactly one sector write.
 * Retry SD initialization only if no network jobs could have arrived. */
void boottrace_runtime(uint32_t rx,uint32_t zero,uint32_t eth,uint32_t tx,uint32_t rxerr,uint32_t txerr,uint32_t irq,uint32_t size,uint32_t hcchar,uint32_t phy,uint32_t arp_req,uint32_t arp_resp,uint32_t tx_complete){
 if(!restart_log(eth==0))return;
 append("LAN_OK RUNTIME_IDLE_8S\r\n");
 append_note("USB_RX/ZERO",rx,zero);
 append_note("ETH_RX/TX",eth,tx);
 append_note("USB_RXERR/TXERR",rxerr,txerr);
 append_note("IRQ/HCTSIZ",irq,size);
 append_note("HCCHAR/PHY",hcchar,phy);
 append_note("ARP_REQ/RESP",arp_req,arp_resp);
 append_note("TX_COMPLETE",tx_complete,0);
 (void)sd_card_write(trace_lba,logbuf);
 enabled=false;
}
