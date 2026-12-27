/* LAN7800 register protocol and fixed single-Ethernet-frame USB transfers.
 * Register definitions follow Microchip LAN7800 family documentation. */
#include "lan.h"
#include "boottrace.h"
static usb_device device;
uint8_t lan_mac[6]={2,0x53,0x43,0x52,3,0x52};
uint32_t lan_rx_frames,lan_rx_bad,lan_tx_frames,lan_tx_busy,lan_phy_status;
static uint8_t tx[1536];
static bool read_reg(uint16_t reg,uint32_t *value){
 uint8_t v[4];if(usb_control(&device,0xc0,0xa1,0,reg,v,4)!=4)return false;
 *value=le32(v);return true;
}
static bool write_reg(uint16_t reg,uint32_t value){
 uint8_t v[4];put_le32(v,value);
 return usb_control(&device,0x40,0xa0,0,reg,v,4)==4;
}
static bool modify(uint16_t reg,uint32_t clear,uint32_t set){
 uint32_t v;return read_reg(reg,&v)&&write_reg(reg,(v&~clear)|set);
}
static bool wait_reg(uint16_t reg,uint32_t mask,uint32_t wanted){
 uint32_t t=TIMER,v;
 do{if(!read_reg(reg,&v))return false;if((v&mask)==wanted)return true;sleep_us(1000);}
 while((uint32_t)(TIMER-t)<1000000u);return false;
}
static bool mdio_read(unsigned reg,uint32_t *v){
 return wait_reg(0x120,1,0)&&write_reg(0x120,(1u<<11)|(reg<<6)|1u)&&wait_reg(0x120,1,0)&&read_reg(0x124,v);
}
bool lan_init(void){
 if(!usb_enumerate(&device))return false;
 usb_diag.stage=7;boottrace_note("7 LAN_RESET",usb_diag.lan_vidpid,0);uint32_t a=0,b=0;
 if(firmware_property(0x00010003,0,8,&a,&b)&&a&&(a&1u)==0){
  put_le32(lan_mac,a);lan_mac[4]=(uint8_t)b;lan_mac[5]=(uint8_t)(b>>8);
 }
 if(!read_reg(0,&usb_diag.lan_id)||(usb_diag.lan_id>>16)!=0x7800)return false;
 if(!modify(0x010,0,2)||!wait_reg(0x010,2,0))return false;
 uint32_t low=le32(lan_mac),high=le16(lan_mac+4);
 if(!write_reg(0x11c,low)||!write_reg(0x118,high)||
    !write_reg(0x404,low)||!write_reg(0x400,high|0x80000000u))return false;
 usb_diag.stage=8;boottrace_note("8 MAC",usb_diag.lan_id,0);
 /* No multi-Ethernet-frame aggregation. No checksum offload.
  * FIFO capacity 12 KiB, USB HS maximum packet size 512 B. */
 if(!write_reg(0x090,24)||!write_reg(0x094,0x800)||
    !modify(0x010,0x10,0x00300000)||
    !modify(0x080,0x40,0x20)||
    !write_reg(0x0c8,23)||!write_reg(0x0cc,23)||
    !write_reg(0x098,0)||!write_reg(0x00c,0xffffffffu)||
    !write_reg(0x10c,0)||!write_reg(0x0d0,0)||
    !write_reg(0x0b0,0x402))return false;
 usb_diag.stage=9;boottrace_note("9 PHY",0,0);
 if(!modify(0x014,0,0x10)||!wait_reg(0x014,0x90,0x80)||
    !modify(0x100,0x00070000u,0x1800))return false;
 /* PHY BMSR link bit is latched-low. Allow autonegotiation to settle
  * before opening the receive FIFO, rather than arming USB during a
  * one-second boot pause. A disconnected cable is not a fatal error. */
 uint32_t t=TIMER;
 do{
  uint32_t first=0,second=0;
  if(!mdio_read(1,&first)||!mdio_read(1,&second))break;
  lan_phy_status=second;
  if(second&4u)break;
  sleep_us(25000);
 }while((uint32_t)(TIMER-t)<5000000u);
 return true;
}
bool lan_start(void){
 /* Called immediately before the network loop, after all LED/SD/core
  * startup work. Do not accumulate Ethernet frames with RX DMA halted. */
 usb_diag.stage=10;
 if(!modify(0x108,0,1)||!modify(0x0c4,0,0x80000000u)||
    !modify(0x104,0x3fff0010u,(1518u<<16)|1u)||!modify(0x0c0,0,0x80000000u))return false;
 return usb_bulk_start(&device);
}
int lan_poll(uint8_t **data,bool streaming){
 uint8_t *p;int n=usb_bulk_receive(&device,&p,streaming);
 if(n<=0)return n;
 if(n<10){lan_rx_bad++;usb_bulk_release(&device);return -1;}
 uint32_t cmd=le32(p);unsigned len=cmd&0x3fffu;
 if((cmd&0x00400000u)||len<18u||len>(unsigned)n-10u||(unsigned)n-10u-len>3u){
  lan_rx_bad++;usb_bulk_release(&device);return -1;
 }
 *data=p+10;lan_rx_frames++;return (int)len-4;
}
void lan_release(void){usb_bulk_release(&device);}
bool lan_send(const uint8_t *frame,unsigned len){
 if(len>1514||len<14)return false;
 put_le32(tx,(len&0xfffffu)|0x00400000u);put_le32(tx+4,0);copy_bytes(tx+8,frame,len);
 if(!usb_bulk_send(&device,tx,len+8)){lan_tx_busy++;return false;}
 lan_tx_frames++;return true;
}

/* Only the SSDP destination is admitted, and only in UPnP mode. */
bool lan_ssdp(bool enabled){
 if(!enabled)return write_reg(0x408,0);
 return write_reg(0x40c,0x7f5e0001u)&&write_reg(0x408,0x8000faffu);
}
