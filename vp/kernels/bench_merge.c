/* 合并粒度 A/B：96 元素一次调用 vs 4×24 元素分次调用。
 * RV64 + QEMU，rdcycle 计时 C 版；CGRA 版用 gpcp_vp_cycles()。
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#define N 96
typedef int fx_t;

void eq_llr_kernel(const fx_t *hg, fx_t *out);   /* 桩或 C 实现 */

#ifdef WITH_STUB
extern unsigned cgracc_stub_err;
extern unsigned long long gpcp_vp_cycles(void);
extern unsigned gpcp_vp_run_count(void);
#endif

static inline uint64_t rdcycle(void) {
    uint64_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

static fx_t hg[4 * N], out[N];

int main(int argc, char **argv) {
    int reps = argc > 1 ? atoi(argv[1]) : 100;
    int i, r;
    uint64_t t0, t1;
    fx_t chk = 0;

    for (i = 0; i < 4 * N; ++i)
        hg[i] = ((i * 7919) % 2000) - 1000;

    t0 = rdcycle();
    for (r = 0; r < reps; ++r)
        eq_llr_kernel(hg, out);
    t1 = rdcycle();

    for (i = 0; i < N; ++i) chk += out[i];
#ifdef WITH_STUB
    printf("CGRA-96  reps=%d vp_cycles=%llu per_call=%.1f runs=%u chk=%d err=%u\n",
           reps, gpcp_vp_cycles(), (double)gpcp_vp_cycles()/reps,
           gpcp_vp_run_count(), chk, cgracc_stub_err);
#else
    printf("C-96     reps=%d cycles=%llu per_call=%.1f chk=%d\n",
           reps, (unsigned long long)(t1-t0), (double)(t1-t0)/reps, chk);
#endif
    (void)chk;
    return 0;
}
