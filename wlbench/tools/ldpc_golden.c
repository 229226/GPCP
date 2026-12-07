/* ldpc_golden —— 生成 wl_ldpc_golden.h 的 FNV 常量（构建期/维护期工具）
 *
 * 只做一件事：用与自检完全相同的确定性输入（LCG seed + 固定软 LLR 图案）
 * 跑 wl_ldpc_encode / wl_ldpc_decode，打印两个工作点的码字与译码结果 FNV-1a。
 * 把输出粘回 include/wl_ldpc_golden.h 即完成 golden 重建。
 *
 * 用法：make ldpc-golden   （或 gcc -Iinclude tools/ldpc_golden.c src/wl_ldpc.c）
 */
#include <stdio.h>

#include "wl_ldpc.h"

#define INFO_SEED 12345u
#define DEC_ITERS 12

static uint8_t  g_info[WL_LDPC_K_MAX];
static uint8_t  g_cw[WL_LDPC_N_MAX];
static int32_t  g_llr[WL_LDPC_N_MAX];

static void run_point(int zc, const char *tag)
{
    const int k = wl_ldpc_k(zc);
    const int n = wl_ldpc_n(zc);
    const int punct = wl_ldpc_punct(zc);
    wl_hrng rng;
    uint32_t cw_fnv, dec_fnv;
    int i;

    if (wl_ldpc_build(zc) != 0) {
        printf("/* zc=%d build failed */\n", zc);
        return;
    }

    wl_hrng_seed(&rng, INFO_SEED);
    for (i = 0; i < k; i++)
        g_info[i] = (uint8_t)(wl_hrng_u32(&rng) & 1u);

    wl_ldpc_encode(zc, g_info, g_cw);
    if (!wl_ldpc_syndrome_ok(zc, g_cw)) {
        printf("/* zc=%d syndrome FAIL after encode */\n", zc);
        return;
    }
    cw_fnv = wl_fnv_bits(g_cw, n);

    /* 确定性软 LLR 图案：幅值 2000..5999，每 211 位翻一次符号 */
    for (i = 0; i < n; i++) {
        int mag = 2000 + (i * 37) % 4000;
        int sgn = g_cw[i] ? -1 : 1;
        if (i % 211 == 0)
            sgn = -sgn;
        g_llr[i] = sgn * mag;
    }
    for (i = 0; i < punct; i++)
        g_llr[i] = 0;
    wl_ldpc_decode(zc, g_llr, DEC_ITERS, 0, g_cw);
    if (!wl_ldpc_syndrome_ok(zc, g_cw)) {
        printf("/* zc=%d syndrome FAIL after decode */\n", zc);
        return;
    }
    dec_fnv = wl_fnv_bits(g_cw, n);

    printf("#define WL_GOLDEN_CW_FNV_%-4s 0x%08Xu"
           "   /* %s: K=%d N=%d E=%d */\n",
           tag, cw_fnv, tag, k, n, wl_ldpc_e(zc));
    printf("#define WL_GOLDEN_DEC_FNV_%-4s 0x%08Xu\n", tag, dec_fnv);
}

int main(void)
{
    printf("/* 自动生成：make ldpc-golden。勿手改。 */\n");
    printf("#define WL_GOLDEN_INFO_SEED  %uu\n", INFO_SEED);
    printf("#define WL_GOLDEN_DEC_ITERS  %d\n\n", DEC_ITERS);
    run_point(WL_LDPC_Z_HOST, "Z80");
    run_point(WL_LDPC_Z_HEAVY, "Z208");
    return 0;
}
