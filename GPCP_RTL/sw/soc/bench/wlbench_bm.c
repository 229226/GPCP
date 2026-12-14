/* GPCP SoC - wlbench 混合构建闭环
 *
 * CVA6 跑 wlbench 的 12 个主机函数，CGRA 跑 3 个内核：
 * 链接时 wlbench.o 里 CRC24 相关符号（crc24_parity / crc24_step / crc24_tail /
 * crc24b_step / crc24b_tail）被 objcopy 降为弱符号，由 host_stubs.c 的同名强符号接管
 *
 * 结果区（RESULT_BASE，32-bit words）：
 *   [0 .. WL_RESULT_WORDS)   与 wlbench_host --result 完全相同的 v5 结果字
 *                            （WL_RESULT_WORDS 由契约给出，当前 309 字）
 *   [WL_RESULT_WORDS + 0]    marker 0x574C4243 ("WLBC")
 *   [WL_RESULT_WORDS + 1]    slots
 *   [WL_RESULT_WORDS + 2]    seed
 *   [WL_RESULT_WORDS + 3]    0x600D 结尾字
 *
 * 编译期可覆盖：WL_BM_SLOTS（默认 20，RTL 仿真用；上板可改 500）、
 * WL_BM_SEED、WL_BM_UES；WL_BM_LITE / WL_BM_SMOKE 选择小参数口径。
 * CPU 参考用同样的 --slots/--seed/--ues（及 --lite/--smoke）跑。
 */
#include <stdint.h>
#include <stddef.h>

#include "wlbench.h"
#include "cgracc_target.h"
#include "gpcp_cgra.h"
#if defined(WL_HEAVY) && WL_HEAVY
#include "wl_heavy.h"
#endif

/* freestanding：wlbench 里 `s->cfg = *c` 这类大结构体赋值，GCC 可能生成
 * memcpy/memset 调用；SoC 裸机没有 libc，这里补最小实现。 */
void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    size_t i;
    for (i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    size_t i;
    for (i = 0; i < n; i++) d[i] = (unsigned char)c;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    size_t i;
    if (d <= s || d >= s + n) {
        for (i = 0; i < n; i++) d[i] = s[i];
    } else {
        for (i = n; i > 0; i--) d[i - 1] = s[i - 1];
    }
    return dst;
}

#define RESULT_BASE   0x81E00000u
#define PROFILE_BASE  0x81E80000u
#define HEAVY_BASE    0x81EC0000u
#define EXIT_ADDR     0x40010000u
#define EXIT_MAGIC    0x600Du
#define RESULT_MAGIC  0x574C4243u

#ifndef WL_BM_SLOTS
#define WL_BM_SLOTS 20
#endif
#ifndef WL_BM_SEED
#define WL_BM_SEED 1
#endif
#ifndef WL_BM_UES
#define WL_BM_UES 8
#endif

/* ~300 KB：放 .bss（link_wlbench.ld 把它安排在结果区之前） */
static wl_state g_state;
#if WL_BENCH_SPLIT
static wl_state g_state_mac, g_state_rx;
#endif

#if WL_PROFILE || WL_BENCH_SPLIT || WL_HEAVY
static inline uint64_t bench_rdcycle(void)
{
    uint64_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}
#endif
#if WL_PROFILE
extern uint64_t g_wl_prof[12];
#endif

int main(void)
{
    wl_config cfg;
    uint32_t *res = (uint32_t *)RESULT_BASE;
    int i;
#if WL_PROFILE && !WL_BENCH_SPLIT
    uint64_t prof_t0 = 0, prof_t1 = 0;
#endif
#if WL_BENCH_SPLIT
    wl_bench_stats st_mac, st_rx;
    /* 新 core 的 wl_bench_stats 不再携带 cycles，分项计时改在 bench 本地
     * 用 bench_rdcycle() 包住 run_mac / run_rx 完成。 */
    uint64_t t0 = 0, t1 = 0;
    uint64_t mac_cycles = 0, rx_cycles = 0, tx_cycles = 0;
#endif

    /* 清 CGRA 性能计数器（PERF_CTRL @ 0x68），让统计只覆盖本次运行 */
    gpcp_cgra_write(CGRA_TARGET_BASE, 0x0068u, 1u);

    /* cfg 由 **CPU 上的** `wl_config_default()` 填（在 wlbench.o 里）。
     * 它**不是**下沉到 CGRA 的主机函数：现役 emit 产物只有 5 个 CRC 标量核，
     * partition.mk 的 CGRACC_WEAK 也只有 crc24*，`compile-c --auto` 报告
     * "主机函数 0 个"。所以这里不存在"桩把字段搬回 cfg"这回事——cfg 的内存
     * 布局与 host 参考完全一致，不会因为 wl_phy_cfg 加字段而错位。
     * （2026-12 排查 WLKB/309 字差异时，这里曾有一段"这个函数在 CGRA 上执行、
     *  主机桩把 38 个字段搬回 cfg"的过期注释，把人误导到了 struct 布局错位。） */
    wl_config_default(&cfg);

    cfg.slots = WL_BM_SLOTS;
    cfg.seed = WL_BM_SEED;
    cfg.n_ue = WL_BM_UES;
    cfg.scenario_mixed = 1;

#ifdef WL_BM_LITE
    /* lite 口径（契约 C-LITE@1 / C-SOCLITE@1）：与 wlbench_host --lite 同参数，
     * 把整链 RTL 仿真压到可接受时长。必须放在 WL_BM_SLOTS/WL_BM_UES 之后，
     * 否则 ue 会被覆盖回 8；run-wlbench-lite 同步传 WL_BM_SLOTS=2，使 dump
     * 里的 slots 字与 cfg.slots 一致。seed 仍取 WL_BM_SEED。 */
    cfg.nr_prb = 6;
    cfg.coreset_rb = 6;   /* 默认 24 > nr_prb=6 会被 wl_config_validate 拒掉 */
    cfg.phy.fixed_prb = 6;
    cfg.phy.max_prb = 6;
    cfg.n_ue = 1;
    cfg.slots = 2;
    cfg.carrier_count = 1;
    cfg.n_cells = 1;
    cfg.channel_model = WL_CH_SIMPLIFIED;
#endif

#ifdef WL_BM_SMOKE
    /* smoke 口径（契约 C-SMOKE@1 / C-SOCSMOKE@1）：与 wlbench_host --smoke 同参，
     * 1 PRB / 1 UE / 1 slot / 1 cell / 简化信道 / LDPC 1 迭代，整链 RTL 最短。
     * 放在 WL_BM_SLOTS/WL_BM_UES 与 lite 之后，smoke 优先。coreset_rb 必须随
     * nr_prb 一起降到 1，否则默认 24 会被 wl_config_validate 拒掉；
     * seed 取 WL_BM_SEED（默认 1），保证 dump 里的 seed 字与 cfg 一致。 */
    cfg.nr_prb = 1;
    cfg.phy.fixed_prb = 1;
    cfg.phy.max_prb = 1;
    cfg.coreset_rb = 1;
    cfg.n_ue = 1;
    cfg.slots = 1;
    cfg.carrier_count = 1;
    cfg.n_cells = 1;
    cfg.channel_model = WL_CH_SIMPLIFIED;
    cfg.phy.ldpc_iter = 1;
    cfg.phy.n_cells = cfg.n_cells;
    cfg.seed = WL_BM_SEED;
#endif

#if WL_BENCH_SPLIT
    /* 分项：record 是 v5 结果字参考；MAC/RX 各自回放并用本地 rdcycle 计时。 */
    wl_state_init(&g_state, &cfg);
    wl_bench_record(&g_state);
    wl_result_pack(&g_state, res, WL_RESULT_WORDS);

    wl_state_init(&g_state_mac, &cfg);
    t0 = bench_rdcycle();
    wl_bench_run_mac(&g_state_mac, &st_mac);
    t1 = bench_rdcycle();
    mac_cycles = t1 - t0;

#if WL_PROFILE
    for (i = 0; i < 12; i++) g_wl_prof[i] = 0;
#endif
    wl_state_init(&g_state_rx, &cfg);
    t0 = bench_rdcycle();
    wl_bench_run_rx(&g_state_rx, &st_rx);
    t1 = bench_rdcycle();
    rx_cycles = t1 - t0;
    /* tx_cycles 旧口径是 prepare(TX+STIM) 周期；新 API 无对应来源，置 0 不臆造。 */
    tx_cycles = 0;
#else
    wl_state_init(&g_state, &cfg);
#if WL_PROFILE
    prof_t0 = bench_rdcycle();
#endif
    wl_run_to_end(&g_state);
#if WL_PROFILE
    prof_t1 = bench_rdcycle();
#endif
    wl_result_pack(&g_state, res, WL_RESULT_WORDS);
#endif

#if defined(WL_HEAVY) && WL_HEAVY
    /* 重负载分项：与结果字契约独立，结果写到 0x81EC0000。
     * 输出（uint32）：
     *   [0..1] FFT 周期 (lo,hi)        [2..3] LDPC 周期
     *   [4..5] MIMO 周期               [6] fft checksum
     *   [7] ldpc checksum              [8] mimo checksum
     *   [9] ldpc 误比特                [10] ldpc 未收敛块
     *   [11] fft 蝶形数                [12..13] ldpc 边更新
     *   [14] mimo ops                  [15] "HEAV" 标记
     *   [16] mimo 误符号               [17] mimo 符号数
     *   [18..19] ldpc 比特             [20..21] ldpc 迭代数
     *   [22..85] 64 个性能计数器（perf.h 索引，仿真结束随侧信道一起 dump）
     */
    {
        wl_heavy_cfg hc;
        wl_heavy_stats fs, ls, ms;
        uint64_t t0, t1, c_fft, c_ldpc, c_mimo;
        int rc = 0;
        volatile uint32_t *hres = (volatile uint32_t *)HEAVY_BASE;

        wl_heavy_default_config(&hc);
        hc.fft_n = 1024;
        /* BG2 译码每块边数已达 15760，SoC 侧取 2 块×6 迭代，
         * 既比旧玩具码重，又能让 RTL 仿真在可接受时间内收尾。 */
        hc.ldpc_blocks = 2;
        hc.ldpc_iter = 6;
        hc.mimo_trials = 8;
        wl_heavy_init();               /* 建表不计入周期 */

        /* 三个 kernel 分开计时，才能算出各自的 cycles/op */
        hc.only_mask = WL_HEAVY_FFT;
        t0 = bench_rdcycle();
        rc |= wl_heavy_run(&hc, &fs);
        t1 = bench_rdcycle();
        c_fft = t1 - t0;

        hc.only_mask = WL_HEAVY_LDPC;
        t0 = bench_rdcycle();
        rc |= wl_heavy_run(&hc, &ls);
        t1 = bench_rdcycle();
        c_ldpc = t1 - t0;

        hc.only_mask = WL_HEAVY_MIMO;
        t0 = bench_rdcycle();
        rc |= wl_heavy_run(&hc, &ms);
        t1 = bench_rdcycle();
        c_mimo = t1 - t0;

        hres[0] = (uint32_t)c_fft;
        hres[1] = (uint32_t)(c_fft >> 32);
        hres[2] = (uint32_t)c_ldpc;
        hres[3] = (uint32_t)(c_ldpc >> 32);
        hres[4] = (uint32_t)c_mimo;
        hres[5] = (uint32_t)(c_mimo >> 32);
        hres[6] = fs.fft_checksum;
        hres[7] = ls.ldpc_checksum;
        hres[8] = ms.mimo_checksum;
        hres[9] = (uint32_t)ls.ldpc_errors;
        hres[10] = (uint32_t)ls.ldpc_uncorrected;
        hres[11] = (uint32_t)fs.fft_ops;
        hres[12] = (uint32_t)ls.ldpc_edges;
        hres[13] = (uint32_t)(ls.ldpc_edges >> 32);
        hres[14] = (uint32_t)ms.mimo_ops;
        hres[15] = rc ? 0u : 0x48454156u;   /* "HEAV" */
        hres[16] = (uint32_t)ms.mimo_errors;
        hres[17] = (uint32_t)ms.mimo_syms;
        hres[18] = (uint32_t)ls.ldpc_bits;
        hres[19] = (uint32_t)((uint64_t)ls.ldpc_bits >> 32);
        hres[20] = (uint32_t)ls.ldpc_iters;
        hres[21] = (uint32_t)(ls.ldpc_iters >> 32);
        /* 64 个性能计数器紧随其后：一次 dump 就能拿到利用率，不必再读
         * 0x81E00000 那块（heavy 门只 dump 侧信道，退出后内存即丢失）。 */
        for (i = 0; i < 64; i++)
            hres[22 + i] = gpcp_cgra_read(CGRA_TARGET_BASE, 0x0100u + 4u * (uint32_t)i);
    }
#endif

    res[WL_RESULT_WORDS + 0] = RESULT_MAGIC;
    res[WL_RESULT_WORDS + 1] = (uint32_t)WL_BM_SLOTS;
    res[WL_RESULT_WORDS + 2] = (uint32_t)WL_BM_SEED;
    res[WL_RESULT_WORDS + 3] = EXIT_MAGIC;

    /* 64 个性能计数器（perf.h 的索引）跟在结果区后面，供 sim dump 读取 */
    for (i = 0; i < 64; i++)
        res[WL_RESULT_WORDS + 4 + i] =
            gpcp_cgra_read(CGRA_TARGET_BASE, 0x0100u + 4u * (uint32_t)i);

    /* [WL_RESULT_WORDS+68/+69] 退休指令数（minstret）。
     * 用来看清“周期是花在多执行指令上，还是花在停等上”：cycles/minstret = CPI。
     * CPI≈1.4 → 指令受限（削指令有收益）；CPI≥3 → 停等受限（要削访存/CGRA 交互，
     * 或提升存储/互联效率）。dump 时 --nwords 379 即可读到。 */
    {
        uint64_t instret;
        __asm__ __volatile__("rdinstret %0" : "=r"(instret));
        res[WL_RESULT_WORDS + 68] = (uint32_t)instret;
        res[WL_RESULT_WORDS + 69] = (uint32_t)(instret >> 32);
    }

#if WL_PROFILE
    /* CPU 分段 profile（WL_PROFILE=1）：16 个 uint64 写到 0x81E80000，
     * 用 sim 的 --results 0x81E80000 --nwords 16 单独 dump。
     *   [0..11]  g_wl_prof 分段
     *   [12]     wl_run 总周期
     *   [13]     MAC/其他 = 总周期 - PHY 分段和
     *   [14]     slots
     *   [15]     reserved
     */
    {
        extern uint64_t g_wl_prof[12];
        volatile uint64_t *prof = (volatile uint64_t *)PROFILE_BASE;
        for (i = 0; i < 12; i++) prof[i] = g_wl_prof[i];
#if WL_BENCH_SPLIT
        /* [16] MAC, [17] prepare(TX+STIM), [18] RX, [19] jobs|mismatches
         * 新 API 不再分解 tx_cycles，[12] 口径改为 MAC+RX（旧为 MAC+TX+RX）。 */
        prof[12] = mac_cycles + rx_cycles;
        prof[13] = mac_cycles;
        prof[14] = (uint64_t)WL_BM_SLOTS;
        prof[15] = 0;
        prof[16] = mac_cycles;
        prof[17] = tx_cycles;
        prof[18] = rx_cycles;
        prof[19] = ((uint64_t)st_rx.jobs << 16) |
                   (uint64_t)(st_rx.mismatches & 0xFFFF);
#else
        {
            uint64_t phy = 0, total;
            for (i = 0; i < 11; i++) phy += g_wl_prof[i];
            total = prof_t1 - prof_t0;
            prof[12] = total;
            prof[13] = total > phy ? total - phy : 0;
            prof[14] = (uint64_t)WL_BM_SLOTS;
            prof[15] = 0;
        }
#endif
    }
#endif

    /* 结果区要能被 testbench 从 RAM 直接读到 */
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
