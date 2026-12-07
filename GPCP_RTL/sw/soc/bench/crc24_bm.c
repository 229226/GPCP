/* crc24_bm: CRC24A 拆步内核的真实运行时自校验（分钟级仿真）。
 *
 * 用 cgracc 生成的 host_stubs 同款序列（MMIO 上传 + 逐段 load_segment +
 * run_row + MMIO 下载）在真实 SoC 上跑 crc24_step / crc24_tail 各 3 个
 * 向量，与纯 C 参考逐位对拍。结果字 0 = 失败计数，0 = 全对。
 */
#include <stdint.h>
#include "host_stubs.c"      /* 桩 + 内核微码 + 常量表（static 可见） */
#include "cgracc_target.h"

#define CGRA_BASE 0x50000000u

/* gpcp_cgra.h 的最小 MMIO 访问（避免拉入整套裸机 ABI） */
static inline void cgra_wr(uint32_t addr, uint32_t v)
{
    *(volatile uint32_t *)addr = v;
}
static inline uint32_t cgra_rd(uint32_t addr)
{
    return *(volatile uint32_t *)addr;
}
#define SPAD_ADDR(w) (0xA000u + (w) * 4u)

static uint32_t ref_parity(uint32_t x)
{
    x ^= x >> 16; x ^= x >> 8; x ^= x >> 4; x ^= x >> 2; x ^= x >> 1;
    return x & 1u;
}
static const uint32_t rA[24] = {
    0x0048ff44u, 0x00d901ccu, 0x00b20398u, 0x002cf875u,
    0x00110faeu, 0x006ae018u, 0x009d3f75u, 0x007281aeu,
    0x00e5035du, 0x00ca06bbu, 0x00dcf233u, 0x00f11b23u,
    0x00e23646u, 0x00c46c8cu, 0x00c0265cu, 0x00804cb9u,
    0x00009972u, 0x0049cda1u, 0x00db6407u, 0x00b6c80eu,
    0x006d901cu, 0x00db2039u, 0x00b64073u, 0x00247fa2u,
};
static const uint32_t rB[24] = {
    0xfc22ff12u, 0x8233809bu, 0x4119c04du, 0xdcae1f34u,
    0x9275f088u, 0xb5180756u, 0xa6aefcb9u, 0xaf75814eu,
    0x57bac0a7u, 0x2bdd6053u, 0xe9cc4f3bu, 0x88c4d88fu,
    0x44626c47u, 0x22313623u, 0xed3a6403u, 0x769d3201u,
    0x3b4e9900u, 0xe185b392u, 0x8ce026dbu, 0x4670136du,
    0x233809b6u, 0x119c04dbu, 0x08ce026du, 0xf845fe24u,
};
static const uint32_t rT[24] = {
    0x00ff443fu, 0x0001cc41u, 0x00039882u, 0x00f8753bu,
    0x000fae49u, 0x00e018adu, 0x003f7565u, 0x0081aef5u,
    0x00035deau, 0x0006bbd4u, 0x00f23397u, 0x001b2311u,
    0x00364622u, 0x006c8c44u, 0x00265cb7u, 0x004cb96eu,
    0x009972dcu, 0x00cda187u, 0x00640731u, 0x00c80e62u,
    0x00901cc4u, 0x00203988u, 0x00407310u, 0x007fa21fu,
};

/* 按值定位常量在 spad 里的地址（表内下标 + 2） */
static uint32_t addr_of(const uint32_t *tab, int n, uint32_t v)
{
    int i;
    for (i = 0; i < n; i++)
        if (tab[i] == v) return 2u + (uint32_t)i;
    return 0xFFFFFFFFu;
}

static void upload_spad(const uint32_t *tab, int n, uint32_t base_word)
{
    int i;
    for (i = 0; i < n; i++)
        cgra_wr(SPAD_ADDR(base_word + (uint32_t)i), tab[i]);
}

#ifndef CRC24_BM_SKIP_CRC
static uint32_t run_step(uint32_t crc, uint32_t word)
{
    uint32_t in[2];
    int s;
    in[0] = crc;
    in[1] = word;
    for (s = 0; s < 2; s++)
        cgra_wr(SPAD_ADDR(s), in[s]);
    for (s = 0; s < CRC24_STEP_SEGMENTS; s++)
        cgracc_target_load_segment(CGRA_BASE,
            crc24_step_prog + crc24_step_seg_offset[s],
            crc24_step_seg_cycles[s] * CRC24_STEP_PES,
            crc24_step_seg_offset[s]);
    for (s = 0; s < CRC24_STEP_SEGMENTS; s++)
        cgracc_target_run_row(CGRA_BASE,
            crc24_step_seg_offset[s] / CRC24_STEP_PES,
            crc24_step_seg_cycles[s]);
    return cgra_rd(SPAD_ADDR(2));
}

static uint32_t run_tail(uint32_t crc)
{
    int s;
    cgra_wr(SPAD_ADDR(0), crc);
    for (s = 0; s < CRC24_TAIL_SEGMENTS; s++)
        cgracc_target_load_segment(CGRA_BASE,
            crc24_tail_prog + crc24_tail_seg_offset[s],
            crc24_tail_seg_cycles[s] * CRC24_TAIL_PES,
            crc24_tail_seg_offset[s]);
    for (s = 0; s < CRC24_TAIL_SEGMENTS; s++)
        cgracc_target_run_row(CGRA_BASE,
            crc24_tail_seg_offset[s] / CRC24_TAIL_PES,
            crc24_tail_seg_cycles[s]);
    return cgra_rd(SPAD_ADDR(1));
}
#endif /* CRC24_BM_SKIP_CRC */

static uint32_t ref_step(uint32_t crc, uint32_t word)
{
    uint32_t nxt = 0;
    int j;
    for (j = 0; j < 24; j++) {
        uint32_t pa = ref_parity(rA[j] & crc);
        uint32_t pb = ref_parity(rB[j] & word);
        nxt |= (pa ^ pb) << j;
    }
    return nxt;
}

static uint32_t ref_tail(uint32_t crc)
{
    uint32_t nxt = 0;
    int j;
    for (j = 0; j < 24; j++)
        nxt |= ref_parity(rT[j] & crc) << j;
    return nxt;
}

/* 结果区（0x80070000 与其它基准一致）：[0]=失败数 [1]=step正确数 [2]=tail正确数 */
#define RESULT_BASE 0x80070000u

/* 场景 B：wl_exp CGRA 桩 vs C 参考逐点扫描。
 * wl_math.h 的 static inline 会与本 TU 的桩同名——先改名再引入。 */
#define wl_exp wl_exp_cref
#include "wl_math.h"
#undef wl_exp

void main(void);

void main(void)
{
    uint32_t fails = 0, ok_s = 0, ok_t = 0, first_fail = 0xFFFFFFFFu;
    int it;
#ifndef CRC24_BM_SKIP_CRC
    /* 场景 A：直接走桩（含 prime 跳过 + IMEM 属主重装），并插入 wl_exp
     * 换内核——复现 wlbench 的真实调用序列；50 次迭代找间歇性失败 */
    for (it = 0; it < 50; it++) {
        uint32_t crc = (it == 0) ? 0x0c4216u : (it * 2654435761u) & 0xFFFFFFu;
        uint32_t word = (it == 0) ? 0xa289127du : (it * 340573321u + 12345u);
        uint32_t got_s, ref_s, got_t, ref_t;
        got_s = (uint32_t)crc24_step((int)crc, (int)word);
        ref_s = ref_step(crc, word);
        if ((got_s & 0xFFFFFFu) != (ref_s & 0xFFFFFFu)) {
            if (first_fail == 0xFFFFFFFFu) first_fail = (uint32_t)it * 2u;
            fails++;
        } else ok_s++;
        /* 换到 wl_exp 再换回来（覆盖 IMEM + 常量区） */
        wl_exp(1.5 + 0.001 * it);
        got_t = (uint32_t)crc24_tail((int)crc);
        ref_t = ref_tail(crc);
        if ((got_t & 0xFFFFFFu) != (ref_t & 0xFFFFFFu)) {
            if (first_fail == 0xFFFFFFFFu) first_fail = (uint32_t)it * 2u + 1u;
            fails++;
        } else ok_t++;
    }
#endif
    *(volatile uint32_t *)RESULT_BASE = fails;
    *(volatile uint32_t *)(RESULT_BASE + 4) = ok_s;
    *(volatile uint32_t *)(RESULT_BASE + 8) = ok_t;
    *(volatile uint32_t *)(RESULT_BASE + 24) = first_fail;
    *(volatile uint32_t *)(RESULT_BASE + 28) = cgracc_stub_err;
    /* 场景 B：wl_exp 逐点扫描（典型域 + 极端域） */
    {
        uint32_t wfail = 0, n = 0;
        double x;
        for (x = -50.0; x <= 50.0; x += 0.5) {
            double g = wl_exp(x);
            double r = wl_exp_cref(x);
            if (g != r) wfail++;
            n++;
        }
        {
            double xs[] = { -700.0, -690.0, -500.0, -100.0, -20.0, -1.0,
                            0.0, 10.0, 30.0, 100.0, 700.0 };
            int i;
            for (i = 0; i < 11; i++) {
                double g = wl_exp(xs[i]);
                double r = wl_exp_cref(xs[i]);
                if (g != r) wfail++;
                n++;
            }
        }
        *(volatile uint32_t *)(RESULT_BASE + 16) = wfail;
        *(volatile uint32_t *)(RESULT_BASE + 20) = n;
    }
    *(volatile uint32_t *)(RESULT_BASE + 12) = 0x600D;
    while (1) ;
}
