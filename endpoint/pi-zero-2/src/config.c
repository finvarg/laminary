#include "config.h"
static bool match(const char **s,const char *p){const char *q=*s;while(*p)if(*q++!=*p++)return false;*s=q;return true;}
static bool number(const char *s,unsigned *v){unsigned n=0;if(*s<'0'||*s>'9')return false;while(*s>='0'&&*s<='9'){if(n>65535)return false;n=n*10+(unsigned)(*s++-'0');}if(*s&&*s!=' ')return false;*v=n;return true;}
bool config_valid_ip(uint32_t address)
{
 unsigned first = address >> 24, last = address & 255;
 return first && first != 127 && first < 224 && last && last < 255;
}
void config_ip_bytes(uint32_t address, uint8_t bytes[4])
{
 for (unsigned i = 0; i < 4; i++) bytes[i] = (uint8_t)(address >> (24 - 8 * i));
}
static bool parse_ip(const char *text, uint32_t current, uint32_t *address)
{
 unsigned value = 0, digits = 0, dots = 0;
 uint32_t result = 0;
 for (;; text++) {
  unsigned char ch = *text;
  if (ch >= '0' && ch <= '9') {
   if (digits == 3 || (digits && value == 0)) return false;
   value = value * 10 + ch - '0';
   if (value > 255) return false;
   digits++;
  } else {
   if (!digits) return false;
   result = result << 8 | value;
   if (ch == '.') {
    if (++dots > 3) return false;
    digits = value = 0;
    continue;
   }
   if (ch && ch != ' ') return false;
   if (!dots) result |= current & 0xffffff00u;
   else if (dots != 3) return false;
   if (!config_valid_ip(result)) return false;
   *address = result;
   return true;
  }
 }
}
void config_copy(endpoint_config *destination,const endpoint_config *source){
 destination->ip=source->ip;
 destination->port=source->port;
 destination->tcp=source->tcp;
 destination->spi=source->spi;
 destination->prebuffer=source->prebuffer;
 destination->block=source->block;
 destination->disable_web_during_playback=source->disable_web_during_playback;
}
bool config_command(endpoint_config *c,const char *s){
 unsigned n;const char *p=s;
 if(match(&p,"protocol=")){if(match(&p,"udp")&&(!*p||*p==' ')){c->tcp=0;return true;}p=s+9;if(match(&p,"tcp")&&(!*p||*p==' ')){c->tcp=1;return true;}return false;}
 if(match(&p,"buffer=")&&number(p,&n)&&n>=1&&n<=40){c->prebuffer=n;return true;}
 p=s;if(match(&p,"port=")&&number(p,&n)&&n>=1&&n<=65535&&n!=80){c->port=n;return true;}
 p=s;if(match(&p,"ip="))return parse_ip(p,c->ip,&c->ip);
 p=s;if(match(&p,"spi=")&&number(p,&n)&&(n==8||n==10||n==12||n==16||n==32||n==64)){c->spi=n;return true;}
 p=s;if(match(&p,"web_disabled=")&&number(p,&n)&&n<=1){c->disable_web_during_playback=n!=0;return true;}
 p=s;if(match(&p,"block=")&&number(p,&n)&&(n==64||n==128||n==256)){c->block=n;return true;}
 return false;
}
