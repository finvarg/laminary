#include "config.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    endpoint_config c = {IPV4(192,168,1,82),4011,0,8,8,256,true};
    assert(config_command(&c,"protocol=tcp ") && c.tcp == 1);
    assert(config_command(&c,"protocol=udp ") && !c.tcp);
    assert(config_command(&c,"buffer=40 ") && c.prebuffer == 40);
    assert(!config_command(&c,"buffer=41 "));
    assert(config_command(&c,"port=4010 ") && c.port == 4010);
    assert(!config_command(&c,"port=80 "));
    assert(config_command(&c,"ip=83 ") && c.ip == IPV4(192,168,1,83));
    assert(config_command(&c,"ip=10.12.34.56 ") && c.ip == IPV4(10,12,34,56));
    assert(config_command(&c,"ip=57 ") && c.ip == IPV4(10,12,34,57));
    assert(!config_command(&c,"ip=256 "));
    assert(!config_command(&c,"ip=10.20.300.40 "));
    assert(!config_command(&c,"ip=10.20.30.040 "));
    assert(!config_command(&c,"ip=10.20.30 "));
    assert(!config_command(&c,"ip=10.20.30.0 "));
    assert(!config_command(&c,"ip=10.20.30.255 "));
    assert(!config_command(&c,"ip=10.20.30.40&port=1 "));
    assert(!config_command(&c,"ip=127.0.0.1 "));
    assert(!config_command(&c,"ip=224.1.1.1 "));
    assert(c.ip == IPV4(10,12,34,57));
    uint8_t bytes[4];
    config_ip_bytes(c.ip,bytes);
    assert(bytes[0] == 10 && bytes[1] == 12 && bytes[2] == 34 && bytes[3] == 57);
    assert(config_command(&c,"spi=16 ") && c.spi == 16);
    assert(!config_command(&c,"spi=7 "));
    assert(config_command(&c,"block=128 ") && c.block == 128);
    assert(!config_command(&c,"block=512 "));
    assert(config_command(&c,"web_disabled=0 ") && !c.disable_web_during_playback);
    assert(config_command(&c,"web_disabled=1 ") && c.disable_web_during_playback);
    assert(!config_command(&c,"web_disabled=2 "));
    puts("PASS endpoint configuration");
}
