#ifndef LAMINARY_PI3_POWER_H
#define LAMINARY_PI3_POWER_H
#include <stdint.h>
/* Firmware readback only: 0=off, 1=on, 2=absent, 3=unknown.
 * Logical reset/power-domain state is not a measurement of rail voltage. */
enum { POWER_OFF=0, POWER_ON=1, POWER_ABSENT=2, POWER_UNKNOWN=3 };
typedef struct {
 uint32_t wifi,bluetooth,uart0,uart1,i2c1,spi,hdmi,composite,v3d,h264,isp,usb;
} pi3_power_snapshot;
extern pi3_power_snapshot pi3_power;
void pi3_power_init(uint32_t board_rev);
#endif
