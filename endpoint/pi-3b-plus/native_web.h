#ifndef NATIVE_WEB_H
#define NATIVE_WEB_H
#include <stdint.h>
#include <stddef.h>

#define WEB_REQUEST_CAP 8192u
#define WEB_STATUS_CAP 8192u
#define WEB_SLOTS 4u
enum { WEB_IDLE, WEB_REQUEST, WEB_READY };
enum { WEB_ACTION_NONE, WEB_ACTION_BUFFER, WEB_ACTION_BLOCK, WEB_ACTION_PORT, WEB_ACTION_DISABLE, WEB_ACTION_RESET, WEB_ACTION_USB_PACE, WEB_ACTION_UPNP };

typedef struct {
 uint32_t state;
 char request[WEB_REQUEST_CAP+1];
 unsigned request_len, status_len;
 char status[WEB_STATUS_CAP];
 char header[256];
 unsigned header_len, body_len;
 const char *body;
 unsigned action,value;
} web_job;
extern web_job web_jobs[WEB_SLOTS];
extern uint32_t web_temperature;
void web_main(void);
void web_handle(web_job *j);
void web_busy(web_job *j);
#endif
