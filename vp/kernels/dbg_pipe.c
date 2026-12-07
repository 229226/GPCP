#include <stdio.h>
#include <stdint.h>
extern void gpcp_vp_reset(void);
extern void gpcp_vp_dma_begin_write(uint32_t,const uint32_t*,uint32_t);
extern void gpcp_vp_dma_wait(void);
extern void gpcp_vp_array_begin(uint32_t,uint32_t,uint32_t,uint32_t);
extern void gpcp_vp_array_wait(void);
extern uint64_t gpcp_vp_cycles(void);
static uint32_t in[384];
int main(void){
  gpcp_vp_reset();
  printf("start %llu\n",(unsigned long long)gpcp_vp_cycles());
  gpcp_vp_dma_begin_write(0,in,384); printf("after dma_begin %llu\n",(unsigned long long)gpcp_vp_cycles());
  gpcp_vp_dma_wait(); printf("after dma_wait %llu\n",(unsigned long long)gpcp_vp_cycles());
  gpcp_vp_array_begin(0,230,0,0); printf("after arr_begin %llu\n",(unsigned long long)gpcp_vp_cycles());
  gpcp_vp_array_wait(); printf("after arr_wait %llu\n",(unsigned long long)gpcp_vp_cycles());
  return 0;
}
