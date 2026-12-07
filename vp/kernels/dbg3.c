#include <stdio.h>
#include <stdint.h>
extern void gpcp_vp_reset(void);
extern void gpcp_vp_dma_begin_write(uint32_t,const uint32_t*,uint32_t);
extern void gpcp_vp_dma_begin_read(uint32_t,uint32_t*,uint32_t);
extern void gpcp_vp_dma_wait(void);
extern void gpcp_vp_array_begin(uint32_t,uint32_t,uint32_t,uint32_t);
extern void gpcp_vp_array_wait(void);
extern uint64_t gpcp_vp_cycles(void);
static uint32_t in[384], out[96];
int main(void){
  int i; gpcp_vp_reset();
  gpcp_vp_dma_begin_write(0,in,384); gpcp_vp_dma_wait();
  printf("prefetch %llu\n",(unsigned long long)gpcp_vp_cycles());
  for(i=0;i<4;i++){
    uint64_t a=gpcp_vp_cycles();
    if(i+1<4) gpcp_vp_dma_begin_write(((i+1)&1)*1024,in,384);
    gpcp_vp_array_begin(0,230,0,i&1); gpcp_vp_array_wait(); gpcp_vp_dma_wait();
    uint64_t b=gpcp_vp_cycles();
    gpcp_vp_dma_begin_read((i&1)*1024,out,96); gpcp_vp_dma_wait();
    printf("batch %d: +%llu (loop %llu) total %llu\n",i,
      (unsigned long long)(gpcp_vp_cycles()-b),(unsigned long long)(b-a),
      (unsigned long long)gpcp_vp_cycles());
  }
  return 0;
}
