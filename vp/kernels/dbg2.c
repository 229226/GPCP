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
  printf("prefetch done %llu\n",(unsigned long long)gpcp_vp_cycles());
  for(i=0;i<2;i++){
    uint32_t page=i&1;
    if(i+1<2) gpcp_vp_dma_begin_write(((i+1)&1)*1024,in,384);
    printf(" i%d begin-w done %llu\n",i,(unsigned long long)gpcp_vp_cycles());
    gpcp_vp_array_begin(0,230,0,page); gpcp_vp_array_wait();
    printf(" i%d arr done %llu\n",i,(unsigned long long)gpcp_vp_cycles());
    gpcp_vp_dma_wait();
    printf(" i%d dma-w done %llu\n",i,(unsigned long long)gpcp_vp_cycles());
    gpcp_vp_dma_begin_read(page*1024,out,96); gpcp_vp_dma_wait();
    printf(" i%d out done %llu\n",i,(unsigned long long)gpcp_vp_cycles());
  }
  return 0;
}
