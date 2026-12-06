/* Host/ARM-independent unit fixture: use the exact media reader, no hardware access. */
#include "src/audio_in.c"
#include <assert.h>
static void sample(unsigned char value){
    pthread_mutex_lock(&fan_lock);size_t i=(size_t)(fan_seq%FAN_SLOTS);
    memset(fan[i].b,value,160);fan[i].n=160;fan_seq++;pthread_mutex_unlock(&fan_lock);
}
int main(void){
    uint64_t a=UINT64_MAX,b=UINT64_MAX;unsigned char frame[2048];size_t n=sizeof(frame);
    g_audio_in_enable=1;
    assert(audio_in_read_frame(frame,&n,&a)!=0);
    n=sizeof(frame);assert(audio_in_read_frame(frame,&n,&b)!=0);
    sample(0x55);sample(0xaa);
    n=sizeof(frame);assert(!audio_in_read_frame(frame,&n,&a)&&n==160&&frame[0]==0x55);
    n=sizeof(frame);assert(!audio_in_read_frame(frame,&n,&b)&&n==160&&frame[0]==0x55);
    n=sizeof(frame);assert(!audio_in_read_frame(frame,&n,&a)&&n==160&&frame[0]==0xaa);
    n=sizeof(frame);assert(!audio_in_read_frame(frame,&n,&b)&&n==160&&frame[0]==0xaa);
    n=sizeof(frame);assert(audio_in_read_frame(frame,&n,&a)!=0);
    for(int i=0;i<FAN_SLOTS+1;i++)sample(0x77);
    n=sizeof(frame);assert(audio_in_read_frame(frame,&n,&a)!=0&&a==fan_seq);
    sample(0x88);n=sizeof(frame);assert(!audio_in_read_frame(frame,&n,&a)&&frame[0]==0x88);
    g_audio_in_enable=0;n=sizeof(frame);assert(audio_in_read_frame(frame,&n,&b)!=0&&n==0);
    puts("PASS independent audio readers, bounded backlog, disabled microphone gate");
    return 0;
}
