#ifndef NATIVE_LAN_H
#define NATIVE_LAN_H
#include "usb.h"
extern uint8_t lan_mac[6];
extern uint32_t lan_rx_frames,lan_rx_bad,lan_tx_frames,lan_tx_busy,lan_phy_status;
bool lan_init(void);
bool lan_start(void);
bool lan_ssdp(bool enabled);
int lan_poll(uint8_t **data,bool streaming);
void lan_release(void);
bool lan_send(const uint8_t *frame,unsigned len);
#endif
