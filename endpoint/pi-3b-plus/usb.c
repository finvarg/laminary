/* A deliberately restricted DWC2 host: high-speed, internal DMA,
 * one control channel at enumeration and two bulk channels at runtime.
 * No interrupt tasks, periodic transfers, split transactions or class drivers. */
#include "usb.h"
#include "boottrace.h"
#define USB(o) MMIO(0x3f980000u+(o))
#define CH(c,o) USB(0x500u+0x20u*(c)+(o))
#define CH_EN (1u<<31)
#define CH_DIS (1u<<30)
#define IRQ_DONE 1u
#define IRQ_HALTED 2u
#define IRQ_NAK (1u<<4)
#define IRQ_NYET (1u<<6)
#define IRQ_ERROR (4u|8u|128u|256u|512u|1024u)
#define PID_DATA0 0u
#define PID_DATA1 2u
#define PID_SETUP 3u
#define RX_BYTES 2048u
#define HPRT USB(0x440)
#define ROOT_RW (0x1000u|0x100u|0x80u|0x40u)
usb_stats usb_diag;
/* Zero is the dev9 immediate-rearm path. Experimental pacing is opt-in. */
unsigned usb_pace_us=1000u;
static uint32_t rx_retry_tick;
static bool rx_retry_wait;
static uint8_t control_buf[1024] __attribute__((aligned(64)));
static uint8_t setup_buf[64] __attribute__((aligned(64)));
static uint8_t rx_buffer[2][RX_BYTES] __attribute__((aligned(64)));
static uint8_t tx_buffer[2048] __attribute__((aligned(64)));
static uint8_t rx_slot,rx_pid,tx_pid;
static unsigned rx_offset,rx_size,tx_size,tx_offset;
static bool rx_pending,rx_held,tx_pending,controller_fault;
static uint32_t rx_start,tx_start;
static uint32_t mailbox[16] __attribute__((aligned(64)));
static bool mailbox_lost;
static uint32_t fw_status,fw_code,fw_tag_length,fw_value0,fw_value1;
bool firmware_property(uint32_t tag,uint32_t request_len,uint32_t len,uint32_t *a,uint32_t *b){
 fw_status=0;fw_code=fw_tag_length=fw_value0=fw_value1=0;
 if(mailbox_lost||len<4||len>8){fw_status=4;return false;}
 uint32_t t=TIMER;
 while(MMIO(0x3f00b8b8u)&0x80000000u){
  if((uint32_t)(TIMER-t)>100000u){fw_status=1;return false;}
 }
 mailbox[0]=24+len;mailbox[1]=0;mailbox[2]=tag;mailbox[3]=len;mailbox[4]=request_len;
 mailbox[5]=*a;if(len>4)mailbox[6]=*b;mailbox[5+len/4]=0;
 uint32_t token=(uint32_t)(uintptr_t)mailbox|8u;
 cache_prepare(mailbox,sizeof mailbox);MMIO(0x3f00b8a0u)=token;t=TIMER;
 uint32_t timeout=tag==0x00028001u?2000000u:250000u;
 do{if(MMIO(0x3f00b898u)&0x40000000u)continue;
  if(MMIO(0x3f00b880u)!=token)continue;
  cache_receive(mailbox,sizeof mailbox);
  fw_code=mailbox[1];fw_tag_length=mailbox[4];fw_value0=mailbox[5];fw_value1=len>4?mailbox[6]:0;
  if(fw_code!=0x80000000u||mailbox[2]!=tag||!(fw_tag_length&0x80000000u)||
     (fw_tag_length&0x7fffffffu)<(tag==0x00010003u?6u:len)){fw_status=3;return false;}
  *a=fw_value0;if(len>4)*b=fw_value1;return true;
 }while((uint32_t)(TIMER-t)<timeout);
 mailbox_lost=true;fw_status=2;return false;
}
static void trace_fw(const char *label){
 boottrace_note(label,fw_status,fw_code);
 boottrace_note("tag/val",fw_tag_length,fw_value1);
}
/* Pi 3B+ ACT is BCM GPIO29, active-high (board DTB); the red PWR LED
 * is expander GPIO2 and must not be used. No mailbox dependency. */
void stage_led(bool on){
 MMIO(0x3f200000u+8u)=(MMIO(0x3f200000u+8u)&~(7u<<27))|(1u<<27);
 MMIO(0x3f200000u+(on?0x1cu:0x28u))=1u<<29;sync_hw();
}
void stage_failure(unsigned stage){
 if(!stage)stage=1;
 for(;;){
  for(unsigned n=0;n<stage;n++){stage_led(true);sleep_us(200000);stage_led(false);sleep_us(200000);}
  sleep_us(1500000);
 }
}
static bool wait_mask(unsigned reg,uint32_t mask,uint32_t value,uint32_t us){
 uint32_t t=TIMER;do{if((USB(reg)&mask)==value)return true;}while((uint32_t)(TIMER-t)<us);return false;
}
static bool host_init(void){
 usb_diag.stage=1;uint32_t rev=0,unused=0;
 boottrace_note("1 BOARD",0,0);
 if(!firmware_property(0x00010002u,0,4,&rev,&unused)||!(rev&(1u<<23))||((rev>>4)&255u)!=0x0du)return false;
 usb_diag.board_revision=rev;boottrace_note("BOARD_OK",rev,0);
 uint32_t dev=3,power=0;
 bool got=firmware_property(0x00020001u,0,8,&dev,&power);
 boottrace_note("GET_POWER",got?dev:0xffffffffu,power);
 if(!got)trace_fw("GET_FW");
 if(!(got&&dev==3&&(power&3u)==1)){
  if(mailbox_lost)return false;
  dev=3;power=3;
  bool set=firmware_property(0x00028001u,0,8,&dev,&power);
  boottrace_note("SET_POWER",set?dev:0xffffffffu,power);
  if(!set||dev!=3||(power&3u)!=1){
   trace_fw("SET_FW");
   if(mailbox_lost)return false;
   dev=3;power=0;
   got=firmware_property(0x00020001u,0,8,&dev,&power);
   boottrace_note("VERIFY_POWER",got?dev:0xffffffffu,power);
   if(!got||dev!=3||(power&3u)!=1)return false;
  }
 }
 boottrace_note("USB_POWER_OK",dev,power);
 usb_diag.chip=USB(0x40);if((usb_diag.chip&0xffff0000u)!=0x4f540000u)return false;
 usb_diag.stage=2;boottrace_note("2 CORE",usb_diag.chip,0);USB(0x008)=0;USB(0x018)=0;
 USB(0x00c)&=~((1u<<20)|(1u<<22));
 if(!wait_mask(0x010,1u<<31,1u<<31,100000))return false;
 USB(0x010)=1;
 if(!wait_mask(0x010,1,0,100000))return false;
 sleep_us(100000);
 /* Internal high-speed UTMI+ PHY, 8 bit, host-only. */
 USB(0x00c)=(USB(0x00c)&~((1u<<30)|(1u<<17)|(1u<<19)|(1u<<9)|(1u<<8)|(1u<<6)|(1u<<4)|(1u<<3)))|(1u<<29);
 sleep_us(50000);
 if(!(USB(0x014)&1u)||((USB(0x048)>>3)&3u)!=2u)return false;
 /* Use internal DMA, keep global interrupts masked, clear burst-length bits. */
 USB(0x008)=(USB(0x008)&~0x1fu)|(1u<<5);USB(0xe00)=0;USB(0x400)&=~7u;
 /* Allocate host FIFO layout explicitly when the controller permits it.
  * BCM2837 has enough FIFO RAM for 3 x 1024 words. */
 if((USB(0x048)&(1u<<19))&&(USB(0x04c)>>16)>=3072u){
  USB(0x024)=1024u;USB(0x028)=(1024u<<16)|1024u;
  USB(0x100)=(1024u<<16)|2048u;
 }
 /* Flush all FIFOs before attempting enumeration. */
 USB(0x010)=(0x10u<<6)|(1u<<5);
 if(!wait_mask(0x010,1u<<5,0,100000))return false;
 USB(0x010)=1u<<4;if(!wait_mask(0x010,1u<<4,0,100000))return false;
 USB(0x014)=0xffffffffu;
 usb_diag.stage=3;boottrace_note("3 ROOT",USB(0x014),USB(0x048));HPRT=(HPRT&ROOT_RW)|0x1000u;
 if(!wait_mask(0x440,1,1,1000000u))return false;
 sleep_us(100000u);HPRT=(HPRT&ROOT_RW)|0x100u;sleep_us(50000u);
 HPRT=(HPRT&ROOT_RW)&~0x100u;sleep_us(30000u);
 usb_diag.root_port=HPRT;
 return (HPRT&5u)==5u&&((HPRT>>17)&3u)==0;
}
static bool channel_start(unsigned c,unsigned addr,unsigned ep,unsigned mps,bool in,unsigned type,unsigned pid,uint8_t *buf,unsigned n){
 if(controller_fault||(CH(c,0)&CH_EN)||!mps||n>0x7ffffu)return false;
 unsigned packets=n?(n+mps-1u)/mps:1u;
 CH(c,8)=0xffffffffu;CH(c,12)=0;CH(c,4)=0;
 CH(c,16)=n|(packets<<19)|(pid<<29);
 CH(c,20)=((uint32_t)(uintptr_t)buf&0x3fffffffu)|0xc0000000u;
 CH(c,0)=mps|(ep<<11)|(in?(1u<<15):0)|(type<<18)|(1u<<20)|(addr<<22)|CH_EN;
 sync_hw();return true;
}
static bool halt(unsigned c){
 if(!(CH(c,0)&CH_EN))return true;
 CH(c,0)|=CH_EN|CH_DIS;
 uint32_t t=TIMER;while(CH(c,0)&CH_EN){if((uint32_t)(TIMER-t)>100000u){controller_fault=true;return false;}}
 return true;
}
static int control_stage(const usb_device *d,bool in,unsigned pid,uint8_t *buf,unsigned len){
 unsigned off=0,remaining=len;uint32_t t=TIMER;
 cache_prepare(buf,len?len:64);
 for(;;){
  if(!channel_start(0,d->address,0,d->ep0,in,0,pid,buf+off,remaining))return -1;
  for(;;){uint32_t irq=CH(0,8);
   if(irq&IRQ_HALTED){
    uint32_t st=CH(0,16);usb_diag.last_irq=irq;usb_diag.last_size=st;
    if((irq&IRQ_DONE)&&!(irq&IRQ_ERROR)&&!in)return (int)len;
    unsigned left=st&0x7ffffu;if(left>remaining)return -1;
    unsigned done=remaining-left;off+=done;remaining=left;pid=(st>>29)&3u;
    if(irq&IRQ_ERROR)return -1;
    if(irq&IRQ_DONE){if(in)cache_receive(buf,len?len:64);return (int)off;}
    if(!(irq&(IRQ_NAK|IRQ_NYET)))return -1;
    if(off&3u)return -1;
    break;
   }
   if((uint32_t)(TIMER-t)>=250000u){halt(0);return -1;}
  }
  if((uint32_t)(TIMER-t)>=250000u)return -1;
  sleep_us(125);
 }
}
int usb_control(const usb_device *d,uint8_t type,uint8_t req,uint16_t value,uint16_t index,void *buf,uint16_t len){
 if(len>sizeof control_buf||(!buf&&len))return -1;
 setup_buf[0]=type;setup_buf[1]=req;put_le16(setup_buf+2,value);put_le16(setup_buf+4,index);put_le16(setup_buf+6,len);
 if(control_stage(d,false,PID_SETUP,setup_buf,8)!=8)goto fail;
 int n=0;bool in=(type&0x80)!=0;
 if(len){
  if(!in)copy_bytes(control_buf,buf,len);
  n=control_stage(d,in,PID_DATA1,control_buf,len);
  if(n<0||(!in&&n!=len))goto fail;
  if(in)copy_bytes(buf,control_buf,(unsigned)n);
 }
 if(control_stage(d,!in,PID_DATA1,control_buf,0)!=0)goto fail;
 return n;
fail:usb_diag.control_errors++;return -1;
}
static bool set_address(usb_device *d,uint8_t address){
 if(usb_control(d,0,5,address,0,0,0)<0)return false;
 sleep_us(10000);d->address=address;return true;
}
static bool identify(usb_device *d,uint8_t address){
 uint8_t desc[256];d->address=0;d->ep0=64;
 if(usb_control(d,0x80,6,0x100,0,desc,8)!=8||desc[7]!=64)return false;
 if(!set_address(d,address))return false;
 if(usb_control(d,0x80,6,0x100,0,desc,18)!=18)return false;
 d->vid=le16(desc+8);d->pid=le16(desc+10);d->klass=desc[4];
 if(usb_control(d,0x80,6,0x200,0,desc,9)!=9)return false;
 unsigned total=le16(desc+2);if(total<9||total>sizeof desc)return false;
 if(usb_control(d,0x80,6,0x200,0,desc,total)!=(int)total)return false;
 d->config=desc[5];
 bool interface_ok=false;
 for(unsigned i=0;i+2<=total;){
  unsigned n=desc[i];if(n<2||n>total-i)return false;
  if(desc[i+1]==4&&n>=9)interface_ok=(desc[i+3]==0);
  if(interface_ok&&desc[i+1]==5&&n>=7&&(desc[i+3]&3u)==2){
   uint8_t ep=desc[i+2];uint16_t mps=le16(desc+i+4)&0x7ffu;
   if(ep&0x80){d->ep_in=ep&15;d->packet_in=mps;}
   else{d->ep_out=ep&15;d->packet_out=mps;}
  }
  i+=n;
 }
 return usb_control(d,0,9,d->config,0,0,0)==0;
}
static bool hub_port1(const usb_device *hub,uint32_t *ports,uint32_t *mode){
 uint8_t desc[16],st[4];
 int n=usb_control(hub,0xa0,6,0x2900,0,desc,9);
 if(n<7||desc[1]!=0x29||!desc[2]||desc[2]>15u)return false;
 *ports=desc[2];*mode=le16(desc+3)&3u;
 /* Embedded port 1 only: no enumeration of external USB ports/devices. */
 if(usb_control(hub,0x23,3,8,1,0,0)<0)return false;
 sleep_us((uint32_t)desc[5]*2000u+100000u);
 uint32_t t=TIMER;
 do{
  if(usb_control(hub,0xa3,0,0,1,st,4)!=4)return false;
  if(le16(st)&1)break;
  sleep_us(20000);
 }while((uint32_t)(TIMER-t)<1000000u);
 if(!(le16(st)&1))return false;
 if(usb_control(hub,0x23,3,4,1,0,0)<0)return false;
 t=TIMER;
 do{
  sleep_us(20000);
  if(usb_control(hub,0xa3,0,0,1,st,4)!=4)return false;
  if(!(le16(st)&0x10u)&&(le16(st)&2u))break;
 }while((uint32_t)(TIMER-t)<500000u);
 if((le16(st)&0x403u)!=0x403u)return false;
 (void)usb_control(hub,0x23,1,20,1,0,0); /* C_PORT_RESET */
 (void)usb_control(hub,0x23,1,16,1,0,0); /* C_PORT_CONNECTION */
 sleep_us(30000);return true;
}
static void audit_hub_power(const usb_device *hub,unsigned ports,uint32_t *known,uint32_t *powered){
 for(unsigned port=1;port<=ports;port++){
  uint8_t st[4];if(usb_control(hub,0xa3,0,0,(uint16_t)port,st,4)!=4)continue;
  *known|=1u<<port;if(le16(st)&0x100u)*powered|=1u<<port;
 }
}
bool usb_enumerate(usb_device *lan){
 if(!host_init())return false;
 usb_device hub1={0},hub2={0};usb_diag.stage=4;boottrace_note("4 HUB1",usb_diag.root_port,0);
 if(!identify(&hub1,1))return false;
 usb_diag.hub1=((uint32_t)hub1.vid<<16)|hub1.pid;
 if(hub1.vid!=0x424||hub1.klass!=9||!hub_port1(&hub1,&usb_diag.hub1_ports,&usb_diag.hub1_power_mode))return false;
 usb_diag.stage=5;boottrace_note("5 HUB2",usb_diag.hub1,0);if(!identify(&hub2,2))return false;
 usb_diag.hub2=((uint32_t)hub2.vid<<16)|hub2.pid;
 if(hub2.vid!=0x424||hub2.klass!=9||!hub_port1(&hub2,&usb_diag.hub2_ports,&usb_diag.hub2_power_mode))return false;
 usb_diag.stage=6;boottrace_note("6 LAN",usb_diag.hub2,0);if(!identify(lan,3))return false;
 usb_diag.lan_vidpid=((uint32_t)lan->vid<<16)|lan->pid;
 if(!(lan->vid==0x424&&lan->pid==0x7800&&lan->ep_in&&lan->ep_out&&lan->packet_in==512&&lan->packet_out==512))return false;
 audit_hub_power(&hub1,usb_diag.hub1_ports,&usb_diag.hub1_known_mask,&usb_diag.hub1_power_mask);
 audit_hub_power(&hub2,usb_diag.hub2_ports,&usb_diag.hub2_known_mask,&usb_diag.hub2_power_mask);
 return true;
}
static bool arm_rx(const usb_device *d){
 unsigned remaining=RX_BYTES-rx_offset;
 if(!remaining||(rx_offset&3u))return false;
 if(!rx_offset){cache_prepare(rx_buffer[rx_slot],RX_BYTES);rx_start=TIMER;}
 rx_pending=channel_start(1,d->address,d->ep_in,d->packet_in,true,2,rx_pid,rx_buffer[rx_slot]+rx_offset,remaining);
 return rx_pending;
}
static void poll_tx(const usb_device *d){
 if(!tx_pending)return;
 uint32_t irq=CH(2,8);
 if(!(irq&IRQ_HALTED)){
  if((uint32_t)(TIMER-tx_start)<100000u)return;
  (void)halt(2);tx_pid=(CH(2,16)>>29)&3u;tx_pending=false;usb_diag.tx_errors++;return;
 }
 uint32_t st=CH(2,16);tx_pending=false;
 unsigned left=st&0x7ffffu;if(left>tx_size-tx_offset){usb_diag.tx_errors++;return;}
 tx_offset=tx_size-left;tx_pid=(st>>29)&3u;
 if(irq&IRQ_ERROR){usb_diag.tx_errors++;return;}
 if(irq&IRQ_DONE){usb_diag.tx_complete++;return;}
 if((irq&(IRQ_NAK|IRQ_NYET))&&left&&!(tx_offset&3u))
  tx_pending=channel_start(2,d->address,d->ep_out,d->packet_out,false,2,tx_pid,tx_buffer+tx_offset,left);
 if(!tx_pending)usb_diag.tx_errors++;
}
bool usb_bulk_start(const usb_device *d){rx_pid=tx_pid=PID_DATA0;rx_slot=0;rx_offset=0;rx_held=false;rx_retry_wait=false;return arm_rx(d);}
void usb_rx_regs(uint32_t *character,uint32_t *interrupt,uint32_t *size){
 *character=CH(1,0);*interrupt=CH(1,8);*size=CH(1,16);
}
int usb_bulk_receive(const usb_device *d,uint8_t **data,bool streaming){
 poll_tx(d);if(rx_held)return 0;
 if(!rx_pending){
  unsigned delay=usb_pace_us;
  if(streaming&&delay>125u)delay=125u;
  if(rx_retry_wait&&delay&&(uint32_t)(TIMER-rx_retry_tick)<delay)return 0;
  rx_retry_wait=false;(void)arm_rx(d);return 0;
 }
 uint32_t irq=CH(1,8);
 if(!(irq&IRQ_HALTED))return 0;
 uint32_t st=CH(1,16);usb_diag.last_irq=irq;usb_diag.last_size=st;
 rx_pending=false;unsigned left=st&0x7ffffu;
 if(left>RX_BYTES-rx_offset||(irq&IRQ_ERROR)){usb_diag.rx_errors++;rx_offset=0;return -1;}
 rx_offset=RX_BYTES-left;rx_pid=(st>>29)&3u;
 if(irq&IRQ_DONE){
  rx_size=rx_offset;unsigned elapsed=TIMER-rx_start;if(elapsed>usb_diag.rx_max_us)usb_diag.rx_max_us=elapsed;
  cache_receive(rx_buffer[rx_slot],RX_BYTES);*data=rx_buffer[rx_slot];
  rx_held=rx_size!=0;usb_diag.rx_complete++;
  if(!rx_size){
   usb_diag.rx_zero++;if(streaming)usb_diag.rx_zero_active++;
   if(usb_pace_us){rx_slot^=1;rx_offset=0;rx_retry_tick=TIMER;rx_retry_wait=true;return 0;}
  }
  /* Re-arm other DMA buffer now; caller processes this completion while
   * hardware receives the next one. */
  rx_slot^=1;rx_offset=0;(void)arm_rx(d);
  return (int)rx_size;
 }
 if(irq&(IRQ_NAK|IRQ_NYET)){usb_diag.rx_nak++;if(streaming)usb_diag.rx_nak_active++;
  if(usb_pace_us&&!rx_offset){rx_retry_tick=TIMER;rx_retry_wait=true;return 0;}
  if(!arm_rx(d)){usb_diag.rx_errors++;rx_offset=0;}return 0;}
 usb_diag.rx_errors++;rx_offset=0;return -1;
}
void usb_bulk_release(const usb_device *d){(void)d;rx_held=false;}
bool usb_bulk_send(const usb_device *d,const uint8_t *data,unsigned len){
 poll_tx(d);if(tx_pending||len>sizeof tx_buffer||!len)return false;
 copy_bytes(tx_buffer,data,len);cache_prepare(tx_buffer,len);tx_size=len;tx_offset=0;tx_start=TIMER;
 tx_pending=channel_start(2,d->address,d->ep_out,d->packet_out,false,2,tx_pid,tx_buffer,len);
 return tx_pending;
}
