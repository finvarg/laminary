/* Raspberry Pi 3 Model B+ only. Called once before any other core is
 * released and before the network receive FIFO is enabled. No shared
 * PLL/SDRAM/I2S/USB/LAN or I2C0 power/clock changes. */
#include "pi3_power.h"
#include "hw.h"
#define GET_POWER 0x00020001u
#define SET_POWER 0x00028001u
#define GET_CLOCK 0x00030001u
#define GET_DOMAIN 0x00030030u
#define GET_EXP_GPIO 0x00030041u
#define SET_EXP_GPIO 0x00038041u
pi3_power_snapshot pi3_power={3,3,3,3,3,3,3,3,3,3,3,3};
/* Firmware GPIO base is 128 (Raspberry Pi firmware GPIO driver).
 * Pi 3B+ DTB: expander 0 BT_ON, 1 WL_ON, 3 LAN_RUN. Never touch 3,
 * the status LED, the camera GPIOs or any unlabelled expander outputs. */
static uint32_t exp_state(uint32_t pin){
 uint32_t a=pin,b=0;
 if(!firmware_property(GET_EXP_GPIO,8,8,&a,&b)||a!=0||b>1u)return POWER_UNKNOWN;
 return b;
}
static uint32_t exp_off(uint32_t pin){
 uint32_t initial=exp_state(pin);
 if(initial!=POWER_ON)return initial;
 uint32_t a=pin,b=0;
 if(!firmware_property(SET_EXP_GPIO,8,8,&a,&b)||a!=0)return POWER_UNKNOWN;
 sleep_us(1000);
 return exp_state(pin);
}
static uint32_t state(uint32_t tag,uint32_t id){
 uint32_t a=id,b=0;
 if(!firmware_property(tag,tag==GET_DOMAIN?8:4,8,&a,&b)||a!=id)return POWER_UNKNOWN;
 if(tag!=GET_DOMAIN&&(b&2u))return POWER_ABSENT;
 return b<=1u?b:POWER_UNKNOWN;
}
static uint32_t off(uint32_t id){
 uint32_t initial=state(GET_POWER,id);
 if(initial!=POWER_ON)return initial;
 uint32_t a=id,b=2; /* OFF | WAIT */
 if(!firmware_property(SET_POWER,8,8,&a,&b)||a!=id)return POWER_UNKNOWN;
 return state(GET_POWER,id);
}
void pi3_power_init(uint32_t board_rev){
 if(!(board_rev&(1u<<23))||((board_rev>>4)&255u)!=0x0du)return;
 pi3_power.bluetooth=exp_off(128);
 pi3_power.wifi=exp_off(129);
 pi3_power.uart0=off(1);
 pi3_power.uart1=off(2);
 pi3_power.i2c1=off(5);
 /* Native 3B+ has no SPI network adapter; SPI is not used. */
 pi3_power.spi=off(7);
 /* Only audit these firmware-managed domains: never force off a domain
  * underneath the VideoCore firmware. Headless config prevents init. */
 pi3_power.hdmi=state(GET_DOMAIN,6);
 pi3_power.composite=state(GET_DOMAIN,8);
 pi3_power.v3d=state(GET_CLOCK,5);
 pi3_power.h264=state(GET_CLOCK,6);
 pi3_power.isp=state(GET_CLOCK,7);
 pi3_power.usb=state(GET_POWER,3);
}
