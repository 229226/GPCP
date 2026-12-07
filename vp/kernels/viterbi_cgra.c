/* ph_viterbi 的 CGRA 实现（强符号，接管 wl_phy.c 里被弱化的同名静态函数）。
 *
 * 语义与 CPU 版逐位一致：
 *   - pm 初值 (s==0 ? 0 : -1e9)、每步 64 状态 ACS、判决位 d 的 bit s 表示 m1>m0
 *   - 回溯仍在主机侧（串行位操作，下沉无收益）
 * 只把「ACS 内层循环」换成 GPCP 的 ACS 微码；调用次数、参数、输出与 CPU 版相同。
 *
 * spad 布局（与 op_bm/viterbi_dec_asg_bm.c 一致）：
 *   [0,64)   pa（当前 pm）
 *   [64,128) pb（下一步 pm）
 *   [128,130) acc（判决位低/高 32 位）
 *   [130,132) l0/l1
 *   [132,166) 常量区
 */
#include <stdint.h>
#ifdef VIT_TRACE
#include <stdio.h>
#endif
#include "wl_phy.h"
#include "cgracc_target.h"
#include "acs_dec_asg_kernels.h"
#include "acs_dec_asg_consts.h"
#include "pm_copy_kernels.h"

/* host_stubs.c 提供：只失效 spad 常驻区，保留 IMEM 静态分区 */
void cgracc_spad_invalidate_keep_imem(void);

#define PM_BASE   0u
#define ACC_BASE  128u
#define L0_ADDR   130u

/* ACS 微码独占 IMEM bank 1 的 [337, 512) 行（175 行）。
 * 生成器把 4 个 wlbench 内核放在 bank0[0,460) + bank1[0,193)，本区间不冲突；
 * 若将来生成的内核把 bank1 用到 337 行以上，必须同步调整这里。 */
#define VIT_BANK      1u
#define VIT_BASE_ROW  337u

static int v_loaded;

static uint32_t v_total_rows(void)
{
    uint32_t s, n = PM_COPY_C_S0_PROG_CYCLES;
    for (s = 0; s < ACS_AB_C_PROG_SEGMENTS; s++)
        n += acs_ab_c_seg_cycles[s];
    return n;
}

/* IMEM 只装一次：ACS 微码在 bank 1 有独占区，与其他内核互不覆盖。
 * 注意：模型/阵列复位后必须调用 cgracc_spad_invalidate() 清掉这里的标记。 */
static int v_load_imem(void)
{
    uint32_t s, row = 0;
    for (s = 0; s < ACS_AB_C_PROG_SEGMENTS; s++) {
        if (cgracc_target_load_segment_bank(CGRA_TARGET_BASE,
                &acs_ab_c_prog[acs_ab_c_seg_offset[s]],
                acs_ab_c_seg_cycles[s] * ACS_AB_C_PROG_PES,
                (VIT_BASE_ROW + row) * ACS_AB_C_PROG_PES, VIT_BANK))
            return -1;
        row += acs_ab_c_seg_cycles[s];
    }
    if (cgracc_target_load_segment_bank(CGRA_TARGET_BASE,
            pm_copy_c_s0_prog,
            PM_COPY_C_S0_PROG_CYCLES * PM_COPY_C_S0_PROG_PES,
            (VIT_BASE_ROW + row) * ACS_AB_C_PROG_PES, VIT_BANK))
        return -1;
    return 0;
}

/* 常量每次调用都要重传：ACS 的常量区在 spad[132,166)，而 wlbench 的其他
 * 内核会用到更高的 spad 地址（实测 wl_result_words 一趟就把 spad[132] 写成
 * 了别的值），不复传会让第二帧起解错。34 字 ≈ 140 拍，相对整帧可忽略。 */
static int v_upload_consts(void)
{
    if (cgracc_target_upload(CGRA_TARGET_BASE, ACS_DEC_ASG_CONST_BASE,
                             acs_dec_asg_consts, ACS_DEC_ASG_CONST_WORDS))
        return -1;
    return 0;
}

static void vit_run(const int16_t *llr, int n, uint8_t *out, uint64_t *dec)
{
    int32_t pm[64];
    int t, s, cur;
    uint32_t acc[2];
    uint32_t rows = v_total_rows();

    if (n <= 0) return;

#ifdef VIT_TRACE
    fprintf(stderr, "[vit] n=%d\n", n);
#endif

    cgracc_spad_invalidate_keep_imem();   /* 我们改写 spad，后续内核要重传常量 */
#ifndef VIT_ALWAYS_RELOAD
    if (!v_loaded)
#endif
    {
        if (v_load_imem()) return;
        v_loaded = 1;
    }
    if (v_upload_consts()) return;

    for (s = 0; s < 64; s++) pm[s] = (s == 0) ? 0 : -1000000000;
    if (cgracc_target_upload(CGRA_TARGET_BASE, PM_BASE,
                             (const uint32_t *)pm, 64u))
        return;
    acc[0] = 0;
    acc[1] = 0;

    for (t = 0; t < n; t++) {
        uint32_t ll[2];
        ll[0] = (uint32_t)(int32_t)llr[2 * t];
        ll[1] = (uint32_t)(int32_t)llr[2 * t + 1];
        if (cgracc_target_upload(CGRA_TARGET_BASE, L0_ADDR, ll, 2u))
            return;
        if (cgracc_target_run_row_bank(CGRA_TARGET_BASE,
                                       VIT_BASE_ROW, rows, VIT_BANK))
            return;
        if (cgracc_target_download(CGRA_TARGET_BASE, ACC_BASE, acc, 2u))
            return;
#ifdef VIT_NEGCTL
        /* 负对照：故意翻转 1 位，用来证明 wlbench 结果确实依赖 Viterbi 输出 */
        dec[t] = ((uint64_t)acc[1] << 32) | (acc[0] ^ 1u);
#else
        dec[t] = ((uint64_t)acc[1] << 32) | acc[0];
#endif
    }

    /* 零尾比特保证终止在状态 0 —— 与 CPU 版相同 */
    cur = 0;
    for (t = n - 1; t >= 0; t--) {
        int bit = (cur >> 5) & 1;
        int prev = ((cur & 31) << 1) | (int)((dec[t] >> cur) & 1u);
        out[t] = (uint8_t)bit;
        cur = prev;
    }
}

/* 浮点主链入口（wl_phy.c 的 static ph_viterbi 被 objcopy 弱化后由本符号接管）。 */
void ph_viterbi(const int16_t *llr, int n, uint8_t *out, wl_phy_ctx *p)
{
    vit_run(llr, n, out, p->dec);
}

/* 定点主链入口（wl_phy_fixed.c 的 static fx_viterbi 被 objcopy 弱化后由本符号接管）。
 * 无条件导出：与 WL_PHY_FIXED 解耦，避免切换开关时 Make 不重建本对象。 */
void fx_viterbi(const int16_t *llr, int n, uint8_t *out, uint64_t *dec)
{
    vit_run(llr, n, out, dec);
}
