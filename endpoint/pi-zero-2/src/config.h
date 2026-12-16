#ifndef CONFIG_H
#define CONFIG_H
#include <stdbool.h>
#include <stdint.h>
typedef struct {
 uint32_t ip;
 unsigned port,tcp,spi,prebuffer,block;
 bool disable_web_during_playback;
} endpoint_config;
#define IPV4(a,b,c,d) ((uint32_t)(a)<<24 | (uint32_t)(b)<<16 | (uint32_t)(c)<<8 | (uint32_t)(d))
bool config_valid_ip(uint32_t address);
void config_ip_bytes(uint32_t address, uint8_t bytes[4]);
void config_copy(endpoint_config *destination,const endpoint_config *source);
bool config_command(endpoint_config *c,const char *s);
#endif
