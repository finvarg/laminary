#include "pcm.h"
static uint32_t sample(const uint8_t *p,unsigned bytes) {
    uint32_t x=0;
    for(unsigned i=0;i<bytes;i++) x|=(uint32_t)p[i]<<(8*i);
    return x<<(32-8*bytes);
}
static pcm_result ingest(pcm_queue *q,pcm_format f,const uint8_t *p,size_t n,bool allow_width_change) {
    if(!p || !n) goto invalid;
    if(!f.rate || f.rate>384000 || f.channels!=2 || (f.bits!=16 && f.bits!=24 && f.bits!=32)) goto invalid;
    unsigned width=f.bits/8, stride=2*width;
    if(n%stride) goto invalid;
    size_t frames=n/stride;
    if(q->configured && (q->format.rate!=f.rate || (!allow_width_change&&q->format.bits!=f.bits) || q->format.channels!=f.channels || q->format.mask!=f.mask)) return PCM_FORMAT_CHANGE;
    uint32_t write=__atomic_load_n(&q->write_index,__ATOMIC_RELAXED);
    uint32_t read=__atomic_load_n(&q->read_index,__ATOMIC_ACQUIRE);
    if(frames>PCM_CAPACITY-(uint32_t)(write-read)) { q->overflow++; return PCM_FULL; }
    if(!q->configured||q->format.bits!=f.bits) { q->format=f; q->configured=true; q->format_changes++; }
    size_t index=write%PCM_CAPACITY;
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    if(width==4 && ((uintptr_t)p&3u)==0){
        const uint8_t *src=__builtin_assume_aligned(p,4);
        for(size_t i=0;i<frames;i++){
            pcm_frame frame;
            __builtin_memcpy(&frame,src+i*sizeof frame,sizeof frame);
            q->frames[index]=frame;
            index=(index+1)%PCM_CAPACITY;
        }
    }else
#endif
    {
        for(size_t i=0;i<frames;i++){
            const uint8_t *frame=p+i*stride;
            q->frames[index]=(pcm_frame){sample(frame,width),sample(frame+width,width)};
            index=(index+1)%PCM_CAPACITY;
        }
    }
    q->received+=frames;
    __atomic_store_n(&q->write_index,write+(uint32_t)frames,__ATOMIC_RELEASE);
    return PCM_OK;
invalid: q->rejected++; return PCM_INVALID;
}
pcm_result pcm_ingest(pcm_queue *q,const uint8_t *p,size_t n){
    if(!p || n<=5 || n>SCREAM_MAX){q->rejected++;return PCM_INVALID;}
    pcm_format f={(p[0]&128?44100u:48000u)*(p[0]&127u),p[1],p[2],
        (uint16_t)(p[3]|((uint16_t)p[4]<<8))};
    return ingest(q,f,p+5,n-5,false);
}
pcm_result pcm_ingest_http(pcm_queue *q,pcm_format f,const uint8_t *p,size_t n){
    if(n>PCM_HTTP_MAX){q->rejected++;return PCM_INVALID;}
    return ingest(q,f,p,n,true);
}
uint32_t pcm_write_position(const pcm_queue *q){
    return __atomic_load_n(&q->write_index,__ATOMIC_ACQUIRE);
}
size_t pcm_count(const pcm_queue *q){
    uint32_t read=__atomic_load_n(&q->read_index,__ATOMIC_ACQUIRE);
    uint32_t count=pcm_write_position(q)-read;
    return count>PCM_CAPACITY?PCM_CAPACITY:count;
}
void pcm_discard_to(pcm_queue *q,uint32_t write_position){
    __atomic_store_n(&q->read_index,write_position,__ATOMIC_RELEASE);
}
size_t pcm_take(pcm_queue *q,pcm_frame *out,size_t count) {
    uint32_t read=__atomic_load_n(&q->read_index,__ATOMIC_RELAXED);
    size_t available=pcm_write_position(q)-read;
    size_t n=count<available?count:available;
    for(size_t i=0;i<n;i++)out[i]=q->frames[(read+i)%PCM_CAPACITY];
    if(n){pcm_discard_to(q,read+(uint32_t)n);q->emitted+=n;}
    if(n<count)q->underrun++;
    return n;
}
void pcm_reset_format(pcm_queue *q){
    pcm_discard_to(q,pcm_write_position(q));
    q->configured=false;
}