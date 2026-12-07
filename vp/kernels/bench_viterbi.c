/* Viterbi ACS 的 A/B：C 参考 vs CGRA 常驻微码。
 * 复用 GPCP_RTL/build/op_bm/viterbi_dec_asg_bm.c 的调度（pm 常驻 + 单 bank 整步 run）。
 * 在 QEMU-RV64 上跑：C 侧用 rdcycle，CGRA 侧用 gpcp_vp_cycles()。
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "cgracc_target.h"
#include "acs_dec_asg_kernels.h"
#include "acs_dec_asg_consts.h"
#include "pm_copy_kernels.h"

/* C 参考：把 acs_ab 改名为 ref_acs_ab 后包含进来（与微码同语义） */
#define acs_ab ref_acs_ab
#define acs_ba ref_acs_ba
#include "../../cgracc/build/probe/acs_dec_asg.c"
#undef acs_ab
#undef acs_ba

extern void gpcp_vp_reset(void);
extern uint64_t gpcp_vp_cycles(void);
extern unsigned gpcp_vp_errors(void);
extern uint32_t gpcp_vp_perf(uint32_t);

#define STEPS 512u

#define PM_BASE   0u
#define PB_BASE   64u
#define ACC_BASE  128u
#define L0_ADDR   130u
#define L1_ADDR   131u
#define SINGLE_BANK_ROWS 512u

static inline uint64_t rd(void)
{
    uint64_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

static uint32_t pm_out[64], acc_out[2], pm_ref[64];
static uint64_t dec_hw[STEPS], dec_ref[STEPS];

static uint32_t total_rows(void)
{
    uint32_t s, n = PM_COPY_C_S0_PROG_CYCLES;
    for (s = 0; s < ACS_AB_C_PROG_SEGMENTS; s++) n += acs_ab_c_seg_cycles[s];
    return n;
}

static int load_all(void)
{
    uint32_t s, row = 0;
    for (s = 0; s < ACS_AB_C_PROG_SEGMENTS; s++) {
        if (cgracc_target_load_segment_bank(CGRA_TARGET_BASE,
                &acs_ab_c_prog[acs_ab_c_seg_offset[s]],
                acs_ab_c_seg_cycles[s] * ACS_AB_C_PROG_PES,
                row * ACS_AB_C_PROG_PES, 0u)) return -1;
        row += acs_ab_c_seg_cycles[s];
    }
    if (cgracc_target_load_segment_bank(CGRA_TARGET_BASE,
            pm_copy_c_s0_prog,
            PM_COPY_C_S0_PROG_CYCLES * PM_COPY_C_S0_PROG_PES,
            row * ACS_AB_C_PROG_PES, 0u)) return -3;
    return 0;
}

static void run_step(uint32_t l0, uint32_t l1)
{
    cgracc_target_upload(CGRA_TARGET_BASE, L0_ADDR, &l0, 1u);
    cgracc_target_upload(CGRA_TARGET_BASE, L1_ADDR, &l1, 1u);
    cgracc_target_run_row_bank(CGRA_TARGET_BASE, 0u, total_rows(), 0u);
}

int main(void)
{
    uint32_t i, errs = 0;
    uint32_t pm[64], tmp_pm[64], expacc[2];
    uint64_t t0, t1;
    long acc_c = 0, acc_h = 0;

    /* ---- C 参考（纯 CPU，先跑，避免与 VP 状态混在一起） ---- */
    memset(pm, 0, sizeof pm);
    uint64_t tc0 = rd();
    for (i = 0; i < STEPS; ++i) {
        uint32_t l0 = (uint32_t)(int32_t)((int)((i * 37u) % 400u) - 200);
        uint32_t l1 = (uint32_t)(int32_t)((int)((i * 61u) % 400u) - 200);
        expacc[0] = 0; expacc[1] = 0;
        ref_acs_ab((int *)pm, (int *)tmp_pm, (int *)expacc, (int)l0, (int)l1);
        dec_ref[i] = ((uint64_t)expacc[1] << 32) | expacc[0];
        acc_c += (long)dec_ref[i];
        memcpy(pm, tmp_pm, sizeof pm);
    }
    memcpy(pm_ref, pm, sizeof pm);   /* 保存 C 参考结果，后面会 memset(pm) */
    uint64_t cc = rd() - tc0;

    /* ---- CGRA 路径：reset 后一次性装好，不要再 reset ---- */
    gpcp_vp_reset();
    if (load_all()) { printf("load failed\n"); return 1; }
    if (cgracc_target_upload(CGRA_TARGET_BASE, ACS_DEC_ASG_CONST_BASE,
                             acs_dec_asg_consts, ACS_DEC_ASG_CONST_WORDS))
        { printf("const load failed\n"); return 1; }
    memset(pm, 0, sizeof pm);
    cgracc_target_upload(CGRA_TARGET_BASE, PM_BASE, pm, 64u);
    cgracc_target_upload(CGRA_TARGET_BASE, ACC_BASE, pm, 2u);

    t0 = gpcp_vp_cycles();
    for (i = 0; i < STEPS; ++i) {
        uint32_t l0 = (uint32_t)(int32_t)((int)((i * 37u) % 400u) - 200);
        uint32_t l1 = (uint32_t)(int32_t)((int)((i * 61u) % 400u) - 200);
        run_step(l0, l1);
        cgracc_target_download(CGRA_TARGET_BASE, ACC_BASE, acc_out, 2u);
        dec_hw[i] = ((uint64_t)acc_out[1] << 32) | acc_out[0];
        acc_h += (long)dec_hw[i];
    }
    t1 = gpcp_vp_cycles();
    uint64_t cg = t1 - t0;
    cgracc_target_download(CGRA_TARGET_BASE, PM_BASE, pm_out, 64u);

    /* C 参考的 pm 已在前面算好（pm[] 就是最后一拍的 pm） */
    for (i = 0; i < 64; ++i) if (pm_out[i] != pm_ref[i]) {
        if (errs < 4)
            printf("  pm[%u] hw=%d ref=%d\n", i, (int)pm_out[i], (int)pm[i]);
        errs++;
    }
    for (i = 0; i < STEPS; ++i) if (dec_hw[i] != dec_ref[i]) errs++;

    printf("步数 %u，每步 64 状态 ACS\n", STEPS);
    printf("C 参考 : %llu 周期  (%.1f 拍/步)\n",
           (unsigned long long)cc, (double)cc / STEPS);
    printf("CGRA   : %llu 周期  (%.1f 拍/步)  阵列忙 %u 拍\n",
           (unsigned long long)cg, (double)cg / STEPS, gpcp_vp_perf(1));
    printf("加速比 : %.2fx\n", (double)cc / (double)cg);
    printf("对账   : pm/判决字差异 %u 处  %s\n", errs, errs ? "**FAIL**" : "一致");
    printf("errors : %u\n", gpcp_vp_errors());
    return errs ? 1 : 0;
}
