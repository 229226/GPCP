#include <stdio.h>
#include <stdint.h>
#define acs_ab ref_acs_ab
#define acs_ba ref_acs_ba
#include "../../cgracc/build/probe/acs_dec_asg.c"
#undef acs_ab
#undef acs_ba
int main(void){
  int pa[64]={0}, pb[64]={0}, acc[2]={0};
  ref_acs_ab(pa,pb,acc,10,20);
  printf("pb0=%d pb1=%d acc0=%u acc1=%u\n",pb[0],pb[1],acc[0],acc[1]);
  return 0;
}
