#ifndef KOS_AICA_DSP_MODEL_H
#define KOS_AICA_DSP_MODEL_H
#include <dc/sound/dsp.h>
static int64_t div_floor(int64_t n,int64_t d) { return n>=0?n/d:-((-n+d-1)/d); }
static int32_t clip(int64_t n) { return (int32_t)(n>8388607?8388607:(n < -8388608?-8388608:n)); }
typedef struct {
    int16_t memory[65536];int32_t temporary[128],input_memory[32],output[16];
    unsigned counter;
} model_t;
/* Original selected-subset scheduling model. NOT a hardware emulator. Decode
   fields independently and reject operations outside the emitted subset. */
static int sample(model_t *m,const snd_dsp_program_t *p,const int32_t *inputs) {
    int64_t accumulator=0;
    int32_t yregister=0,pending[4]={0};
    unsigned step,mask=(8192u<<(unsigned)p->ring_size)-1;
    for(step=0;step<128;step++) {
        const uint16_t *w=p->steps[step].word;
        unsigned ira=(w[1]>>7)&63,tra=(w[0]>>9)&127;
        unsigned ysel=(w[1]>>13)&3;
        if(ira>49 || (ysel!=1 && ysel!=2) || (w[2]&0x80f0)) return -1;
        if((w[3]&0x01ff) || (w[0]&1) || (w[1]&1)) return -1;
        int32_t input=ira<32?m->input_memory[ira]:inputs[ira];
        int32_t temporary=m->temporary[(m->counter+tra)&127];
        int64_t b=(w[2]&2)?0:((w[2]&1)?accumulator:temporary);
        int coefficient=p->coefficients[step];
        int32_t shifted=clip(accumulator),x=(w[1]&0x8000)?input:temporary;
        if(coefficient>=32768) coefficient-=65536;
        coefficient=ysel==1?coefficient/8:(int)div_floor(yregister,2048);
        if(w[1]&0x40) m->input_memory[(w[1]>>1)&31]=pending[step&3];
        if(w[2]&8) yregister=input;
        if(w[2]&4) b=-b;
        accumulator=div_floor((int64_t)x*coefficient,4096)+b;
        if(w[0]&0x100) m->temporary[(m->counter+((w[0]>>1)&127))&127]=shifted;
        if(w[2]&0x6000) {
            unsigned address=(p->addresses[(w[3]>>9)&63]+m->counter)&mask;
            if(!(step&1) || !(w[3]&0x8000)) return -1;
            /* Reads crossing a sample boundary need a persistent pipeline. */
            if((w[2]&0x2000) && step==127) return -1;
            if(w[2]&0x2000) pending[(step+2)&3]=(int32_t)m->memory[address]*256;
            if(w[2]&0x4000) m->memory[address]=(int16_t)div_floor(shifted,256);
        }
        if(w[2]&0x1000) m->output[(w[2]>>8)&15]=(int32_t)div_floor(shifted,256);
    }
    m->counter=(m->counter-1)&mask;
    return 0;
}
#endif
