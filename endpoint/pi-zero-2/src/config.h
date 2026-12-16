#ifndef CONFIG_H
#define CONFIG_H
#include <stdbool.h>
#include <stdint.h>
typedef struct {unsigned ip,port,tcp,spi,prebuffer,block;bool disable_web_during_playback;} endpoint_config;
void config_copy(endpoint_config *destination,const endpoint_config *source);
bool config_command(endpoint_config *c,const char *s);
#endif
