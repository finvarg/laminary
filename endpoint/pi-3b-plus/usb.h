#ifndef NATIVE_USB_H
#define NATIVE_USB_H
#include "hw.h"
typedef struct {
 uint8_t address,ep0,ep_in,ep_out;
 uint16_t packet_in,packet_out;
 uint16_t vid,pid;
 uint8_t klass,config;
} usb_device;
typedef struct {
 uint32_t stage,chip,root_port,hub1,hub2,lan_vidpid,lan_id,board_revision;
 uint32_t hub1_ports,hub2_ports,hub1_power_mode,hub2_power_mode,hub1_power_mask,hub2_power_mask,hub1_known_mask,hub2_known_mask;
 uint32_t last_irq,last_size,control_errors,rx_nak,rx_errors,rx_complete,rx_zero,rx_zero_active,rx_nak_active,tx_errors,tx_complete,rx_max_us;
} usb_stats;
extern usb_stats usb_diag;
extern unsigned usb_pace_us;
bool usb_enumerate(usb_device *lan);
int usb_control(const usb_device *d,uint8_t type,uint8_t req,uint16_t value,uint16_t index,void *buf,uint16_t len);
bool usb_bulk_start(const usb_device *d);
void usb_rx_regs(uint32_t *character,uint32_t *interrupt,uint32_t *size);
int usb_bulk_receive(const usb_device *d,uint8_t **data,bool streaming);
void usb_bulk_release(const usb_device *d);
bool usb_bulk_send(const usb_device *d,const uint8_t *data,unsigned len);
#endif
