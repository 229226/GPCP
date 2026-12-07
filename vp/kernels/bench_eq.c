/* 段 5 kernel 的 A/B benchmark。
 * 编成 RV64 后用 qemu-riscv64 跑，rdcycle 计时。
 * 通过 -DWITH_STUB 决定是否链接 cgracc 生成的桩（启用 CGRA 路径）。
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#ifdef WITH_STUB
extern unsigned cgracc_stub_err;
extern unsigned long long gpcp_vp_cycles(void);
extern unsigned gpcp_vp_run_count(void);
#endif

#define N 24
typedef int fx_t;

void eq_llr_kernel(const fx_t *h_re, const fx_t *h_im,
                   const fx_t *g_re, const fx_t *g_im,
                   fx_t *eq_re, fx_t *eq_im, fx_t *pow_sum);

static inline uint64_t rdcycle(void) {
    uint64_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

static fx_t h_re[N], h_im[N], g_re[N], g_im[N];
static fx_t eq_re[N], eq_im[N], pow_sum;

int main(int argc, char **argv) {
    int reps = argc > 1 ? atoi(argv[1]) : 1000;
    int i, r;
    uint64_t t0, t1;
    fx_t chk = 0;

    for (i = 0; i < N; ++i) {
        h_re[i] = ((i * 7919) % 1000) - 500;
        h_im[i] = ((i * 6271) % 1000) - 500;
        g_re[i] = ((i * 5651) % 1000) - 500;
        g_im[i] = ((i * 4457) % 1000) - 500;
    }

    t0 = rdcycle();
    for (r = 0; r < reps; ++r)
        eq_llr_kernel(h_re, h_im, g_re, g_im, eq_re, eq_im, &pow_sum);
    t1 = rdcycle();

    for (i = 0; i < N; ++i) chk += eq_re[i] + eq_im[i];
#ifdef WITH_STUB
    printf("CGRA  reps=%d host_cycles=%llu vp_cycles=%llu per_call=%.1f "
           "runs=%u chk=%d stub_err=%u\n",
           reps, (unsigned long long)(t1 - t0),
           gpcp_vp_cycles(), (double)gpcp_vp_cycles() / reps,
           gpcp_vp_run_count(), chk, cgracc_stub_err);
#else
    printf("C     reps=%d cycles=%llu per_call=%.1f chk=%d\n",
           reps, (unsigned long long)(t1 - t0),
           (double)(t1 - t0) / reps, chk);
#endif
    return 0;
}
