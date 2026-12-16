#include "pcm.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    static pcm_queue q;
    uint8_t p[]={129,16,2,3,0,0xff,0x7f,0,0x80};
    pcm_frame out[2];
    assert(pcm_ingest(&q,p,sizeof p)==PCM_OK);
    assert(q.format.rate==44100 && pcm_count(&q)==1);
    assert(pcm_take(&q,out,1)==1 && out[0].left==0x7fff0000u && out[0].right==0x80000000u);
    assert(pcm_take(&q,out,1)==0 && q.underrun==1);
    p[0]=8; assert(pcm_ingest(&q,p,sizeof p)==PCM_FORMAT_CHANGE);
    pcm_reset_format(&q); assert(pcm_ingest(&q,p,sizeof p)==PCM_OK && q.format.rate==384000);
    assert(pcm_ingest(&q,p,sizeof p-1)==PCM_INVALID);
    pcm_reset_format(&q);
    uint8_t p24[]={2,24,2,3,0,0xff,0xff,0x7f,0,0,0x80};
    assert(pcm_ingest(&q,p24,sizeof p24)==PCM_OK);
    assert(pcm_take(&q,out,1)==1 && out[0].left==0x7fffff00u && out[0].right==0x80000000u);
    pcm_reset_format(&q);
    uint8_t p32[]={4,32,2,3,0,0x78,0x56,0x34,0x12,0xef,0xcd,0xab,0x89};
    for(size_t i=0;i<PCM_CAPACITY;i++) assert(pcm_ingest(&q,p32,sizeof p32)==PCM_OK);
    assert(pcm_ingest(&q,p32,sizeof p32)==PCM_FULL && q.overflow==1);
    assert(pcm_take(&q,out,2)==2 && out[0].left==0x12345678u && out[1].right==0x89abcdefu);
    assert(pcm_ingest(&q,p32,sizeof p32)==PCM_OK);
    puts("PASS: 16/24/32-bit identity, rates, malformed packet, format change, queue wrap, overflow, underrun");
}
