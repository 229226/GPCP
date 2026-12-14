/* wl_blkops_bm.c —— 比特域/软值域下沉内核的 **RTL 验收 + 真实周期** 台架
 *
 * 测两个已下沉内核（compact 单缓冲 ABI）：
 *   llr_clip_512_blk   ：512 点 LLR 限幅（lim=32000 编译期常量）
 *   scr_xor_p1024_blk  ：1024 位加扰（掩码位打包，32 字 + 1024 字数据）
 *
 * 流程：清 spad → 写激励到 spad(flat 0 起) → 装 IMEM → 跑一遍阵列 → 读回 spad
 *       → 与 C 侧独立算出的黄金逐值比对 → 从 STATUS[31:16] 读**真实 RTL 周期**。
 *
 * 结果区 0x80010000：
 *   [0] marker 'GKBK'  [1] errors  [2] runs  [3] 0x600D
 *   [8] clip_cycles  [9] clip_errors
 *   [10] scr_cycles  [11] scr_errors
 *   [12] clip_checks [13] scr_checks
 */
#include "../../include/gpcp_cgra.h"
#include "../../include/soc_io.h"
#include "../../include/gpcp_cgra_rt.h"

#include "wl_blkops_prog.h"

#define CGRA_BASE   0x50000000ul
#define EXIT_ADDR   0x40010000ul
#define RESULT_BASE ((volatile uint32_t *)0x80010000ul)
#define NPES        16u

#define CLIP_N     512
#define SCR_N      1024
#define SCR_MASKW  (SCR_N / 32)          /* 32 个 32 位字 */

static uint32_t errors, runs;

static inline void spad_w(uint32_t flat, int32_t v)
{
    mmio_w(CGRA_BASE + GPCP_CGRA_SPAD_BASE + flat * 4u, (uint32_t)v);
}
static inline int32_t spad_r(uint32_t flat)
{
    return (int32_t)mmio_r(CGRA_BASE + GPCP_CGRA_SPAD_BASE + flat * 4u);
}

static void clear_spad(uint32_t words)
{
    uint32_t i;
    for (i = 0; i < words; i++)
        spad_w(i, 0);
}

/* 跑一遍阵列，返回 STATUS[31:16] 的真实周期数 */
static uint32_t array_run(const uint64_t *prog, uint32_t cycles)
{
    uint32_t g;

    if (gpcp_cgra_imem_load(CGRA_BASE, prog, cycles * NPES) != 0) {
        errors++;
        return 0xFFFFFFFFu;
    }
    /* 短镜像必须清 DONE 并回读确认 */
    g = 0;
    gpcp_cgra_write(CGRA_BASE, GPCP_CGRA_CTRL, GPCP_CGRA_CTRL_CLRDONE);
    while (mmio_r(CGRA_BASE + GPCP_CGRA_STATUS) & GPCP_CGRA_STATUS_DONE)
        if (++g > 100000u) { errors++; break; }

    gpcp_cgra_array_start(CGRA_BASE, 0, cycles);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");

    g = 0;
    while (!(mmio_r(CGRA_BASE + GPCP_CGRA_STATUS) & GPCP_CGRA_STATUS_DONE))
        if (++g > 500000u) { errors++; break; }

    runs++;
    return (mmio_r(CGRA_BASE + GPCP_CGRA_STATUS) >> 16) & 0xFFFFu;
}

static int32_t lcg_state;
static int32_t lcg_next(void)
{
    lcg_state = (int32_t)((uint32_t)lcg_state * 1664525u + 1013904223u);
    return (int32_t)(((uint32_t)lcg_state >> 8) & 0x1FFFFu) - 65536;
}

static int32_t clip_want(int32_t v)
{
    if (v > 32000) return 32000;
    if (v < -32000) return -32000;
    return v;
}

/* ------------------------------------------------------------ 512 点限幅 */
static int32_t s_clip[CLIP_N];

static void test_clip(uint32_t *cyc_out, uint32_t *err_out)
{
    uint32_t i, k, e = 0;

    clear_spad(1024);
    lcg_state = 0x12345;
    for (i = 0; i < CLIP_N; i++) {
        int32_t v;
        switch (i % 5) {
        case 0: v = 70000; break;
        case 1: v = -70000; break;
        case 2: v = 32000; break;
        case 3: v = -32000; break;
        default: v = lcg_next(); break;
        }
        s_clip[i] = v;
        spad_w(i, v);
    }
    for (k = 0; k < LLR_CLIP_512_BLK_CONST_LEN; k++)
        spad_w(LLR_CLIP_512_BLK_CONST_BASE + k, (int32_t)llr_clip_512_blk_const[k]);

    *cyc_out = array_run(llr_clip_512_blk_prog, LLR_CLIP_512_BLK_CYCLES);

    for (i = 0; i < CLIP_N; i++) {
        int32_t want = clip_want(s_clip[i]);
        int32_t got = spad_r(i);
        if (got != want) e++;
    }
    RESULT_BASE[14] = (uint32_t)spad_r(0);
    RESULT_BASE[15] = (uint32_t)clip_want(s_clip[0]);
    RESULT_BASE[16] = (uint32_t)spad_r(256);
    RESULT_BASE[17] = (uint32_t)clip_want(s_clip[256]);
    *err_out = e;
    errors += e;
    RESULT_BASE[12] = CLIP_N;
}

/* ------------------------------------------------------------ 1024 位加扰 */
static int32_t s_scr[SCR_N];
static int32_t s_mask[SCR_MASKW];

static void test_scr(uint32_t *cyc_out, uint32_t *err_out)
{
    uint32_t i, w, e = 0;

    clear_spad(1100);
    lcg_state = 0x9E37;
    for (w = 0; w < SCR_MASKW; w++) s_mask[w] = 0;
    for (i = 0; i < SCR_N; i++) {
        int bit = (int)(lcg_next() & 1);
        if (bit) s_mask[i >> 5] |= (int32_t)(1u << (i & 31));
        s_scr[i] = (int32_t)(int8_t)(lcg_next() & 0xFF);   /* 数据随机 */
    }
    for (w = 0; w < SCR_MASKW; w++) spad_w(w, s_mask[w]);
    for (i = 0; i < SCR_N; i++) spad_w(SCR_MASKW + i, s_scr[i]);
    for (w = 0; w < SCR_XOR_P1024_BLK_CONST_LEN; w++)
        spad_w(SCR_XOR_P1024_BLK_CONST_BASE + w, (int32_t)scr_xor_p1024_blk_const[w]);

    *cyc_out = array_run(scr_xor_p1024_blk_prog, SCR_XOR_P1024_BLK_CYCLES);

    for (i = 0; i < SCR_N; i++) {
        int32_t bit = (s_mask[i >> 5] >> (i & 31)) & 1;
        int32_t want = s_scr[i] ^ bit;
        int32_t got = spad_r(SCR_MASKW + i);
        if (got != want) e++;
    }
    *err_out = e;
    errors += e;
    RESULT_BASE[13] = SCR_N;
}

int main(void)
{
    uint32_t c0 = 0, c1 = 0, e0 = 0, e1 = 0, z;
    for (z = 0; z < 32; z++) RESULT_BASE[z] = 0;

    test_clip(&c0, &e0);
    test_scr(&c1, &e1);

    RESULT_BASE[0] = 0x4B424B47u;   /* 'GKBK' */
    RESULT_BASE[1] = errors;
    RESULT_BASE[2] = runs;
    RESULT_BASE[3] = 0x600Du;
    RESULT_BASE[8] = c0;
    RESULT_BASE[9] = e0;
    RESULT_BASE[10] = c1;
    RESULT_BASE[11] = e1;

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    rt_dcache_flush();
    mmio_w(EXIT_ADDR, 0x600Du);
    for (;;) { }
    return 0;
}
