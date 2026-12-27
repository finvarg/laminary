#include "native_web.h"
#include "runtime.h"
#include "web_page_native.h"
uint32_t web_temperature;
static unsigned length(const char *s){unsigned n=0;while(s[n])n++;return n;}
static char *text(char *p,const char *s){while(*s)*p++=*s++;return p;}
static char *number(char *p,unsigned n){char b[12];unsigned i=0;do{b[i++]=(char)('0'+n%10);n/=10;}while(n);while(i)*p++=b[--i];return p;}
static bool prefix(const char *p,const char *s){while(*s){if(*p++!=*s++)return false;}return true;}
static char lower(char c){return c>='A'&&c<='Z'?(char)(c+32):c;}
static bool has_action_header(const char *p){
 while(*p){const char *q=p,*s="x-laminary:";while(*s&&lower(*q)==*s){q++;s++;}if(!*s){while(*q==' '||*q=='\t')q++;if(q[0]=='1'&&q[1]=='\r')return true;}
  while(*p&&*p!='\n')p++;if(*p)p++;}
 return false;
}
static void response(web_job *j,const char *code,const char *type,const char *body,unsigned n){
 j->body=body;j->body_len=n;char *p=j->header;
 p=text(p,"HTTP/1.1 ");p=text(p,code);p=text(p,"\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: ");
 p=text(p,type);p=text(p,"\r\nContent-Length: ");p=number(p,n);p=text(p,"\r\nX-Content-Type-Options: nosniff\r\n\r\n");
 j->header_len=(unsigned)(p-j->header);
}
static void plain(web_job *j,const char *code,const char *s){response(j,code,"text/plain; charset=utf-8",s,length(s));}
void web_busy(web_job *j){j->action=0;plain(j,"409 Conflict","Stop the sender before applying changes.");}
static bool parse_action(const char *p,web_job *j){
 unsigned action=0;
 if(prefix(p,"buffer=")){action=WEB_ACTION_BUFFER;p+=7;}
 else if(prefix(p,"block=")){action=WEB_ACTION_BLOCK;p+=6;}
 else if(prefix(p,"port=")){action=WEB_ACTION_PORT;p+=5;}
 else if(prefix(p,"web_disabled=")){action=WEB_ACTION_DISABLE;p+=13;}
 else if(prefix(p,"usb_pace=")){action=WEB_ACTION_USB_PACE;p+=9;}
 else if(prefix(p,"input_mode=")){action=WEB_ACTION_UPNP;p+=11;}
 else if(prefix(p,"reset=")){action=WEB_ACTION_RESET;p+=6;}
 else return false;
 unsigned n=0,i=0;while(*p>='0'&&*p<='9'){if(++i>5)return false;n=n*10u+(unsigned)(*p++-'0');}
 if(!i||*p!=' ')return false;
 if(action==WEB_ACTION_BUFFER&&(n<1||n>40))return false;
 if(action==WEB_ACTION_BLOCK&&n!=64&&n!=128&&n!=256)return false;
 if(action==WEB_ACTION_PORT&&(!n||n>65535||n==4012||n==80))return false;
 if((action==WEB_ACTION_DISABLE||action==WEB_ACTION_UPNP)&&n>1)return false;
 if(action==WEB_ACTION_RESET&&n!=1)return false;
 if(action==WEB_ACTION_USB_PACE&&n!=0&&n!=125&&n!=250&&n!=1000)return false;
 j->action=action;j->value=n;return true;
}
void web_handle(web_job *j){
 const char *q=j->request;j->action=0;j->value=0;
 if(prefix(q,"GET / ")){response(j,"200 OK","text/html; charset=utf-8",(const char *)web_page_native,web_page_native_len);return;}
 if(prefix(q,"GET /status ")){response(j,"200 OK","application/json",j->status,j->status_len);return;}
 if(prefix(q,"GET /favicon.ico ")){response(j,"204 No Content","text/plain","",0);return;}
 if(prefix(q,"POST /command?")){
  if(!has_action_header(q)){plain(j,"403 Forbidden","Missing local interface header.");return;}
  if(!parse_action(q+14,j)){plain(j,"400 Bad Request","Invalid setting.");return;}
  plain(j,"200 OK","OK");return;
 }
 plain(j,"404 Not Found","Not found.");
}
#ifndef NATIVE_HOST_TEST
#include "hw.h"
static void temperature_update(void){
 static uint32_t last;uint32_t now=TIMER;
 if(last&&(uint32_t)(now-last)<5000000u)return;
 last=now;uint32_t id=0,t=0;
 if(firmware_property(0x00030006u,4,8,&id,&t)&&id==0&&t>0&&t<150000u)shared_store(&web_temperature,t);
}
void web_main(void){
 core_stage[CORE_WEB]=7;shared_store(&core_ready[CORE_WEB],1);notify_cores();
 for(;;){
  if(!(shared_load(&web_streaming)&&shared_load(&web_disabled))){
   for(unsigned i=0;i<WEB_SLOTS;i++){
    web_job *j=&web_jobs[i];
    if(shared_load(&web_streaming)&&shared_load(&web_disabled))break;
    if(shared_load(&j->state)==WEB_REQUEST){if(prefix(j->request,"GET /status ")&&!shared_load(&web_streaming))temperature_update();web_handle(j);shared_store(&j->state,WEB_READY);notify_cores();}
   }
  }else{
   /* Finish a published job, but do not perform HTTP work during playback. */
   for(unsigned i=0;i<WEB_SLOTS;i++){
    web_job *j=&web_jobs[i];
    if(shared_load(&j->state)==WEB_REQUEST){web_busy(j);shared_store(&j->state,WEB_READY);notify_cores();}
   }
  }
  wait_event();
 }
}
#endif
