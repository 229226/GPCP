/* GPCP SoC — wlbench_cgra 变体整链 smoke（B0@1）
 *
 * 口径（与 host `wlbench_cgra_host --smoke --seed 1` 完全同参）：
 *   - 变体主链 `wlbench_cgra/core/wl_phy.c` 整链 TX/RX（1 PRB / 1 UE / 1 slot /
 *     1 carrier / 1 cell / simplified 信道 / LDPC 1 迭代 / seed=1 / rbg_size=1）；
 *   - **只有 CRC24A/B 五个标量核下沉到 RTL CGRA**（cgracc 强桩接管变体
 *     `wl_crc.c` 的弱符号，emit 目录 `cgracc/build/wb_cgra_soc`）；
 *   - MMSE / demap / FFT / LDPC 全部保持 CPU double/int 实现——这是 B0 阶段
 *     与变体 golden 逐字一致的唯一保证（不引入 Q14 定点语义）。
 *
 * 结果区（RESULT_BASE = 0x81E00000，32-bit words，与主链 smoke 的布局一致）：
 *   [0 .. WL_RESULT_WORDS)     变体 v5 结果字（当前 309 字，schema 5）
 *   [WL_RESULT_WORDS + 0]      marker 0x574C4243 ("WLBC")
 *   [WL_RESULT_WORDS + 1]      slots
 *   [WL_RESULT_WORDS + 2]      seed
 *   [WL_RESULT_WORDS + 3]      0x600D 结尾字
 *   [WL_RESULT_WORDS + 4 .. +68]  65 个 CGRA 性能计数器（perf.h 索引 0..64，64=agu_busy）
 *   [WL_RESULT_WORDS + 74]        第 66 个计数器（perf.h 索引 65 = 总线事务占用拍数，读 0x0204）
 *   [WL_RESULT_WORDS + 69/+70]    rdinstret 低/高
 *   [WL_RESULT_WORDS + 71]        cgracc_stub_err（搬运/装载/启动失败次数）
 *   [WL_RESULT_WORDS + 72]        cgracc_stub_sat（量化饱和次数）
 *   [WL_RESULT_WORDS + 73]        wl_rt_cgra_off（运行时 CGRA 开关）
 * 共 309+75 = 384 个 32-bit 字；tb 侧 `--nwords 192`（64-bit）即可覆盖。
 *
 * 与 `run-wlbench-smoke`（主仓 wlbench）的区别：主链用主仓 core；本镜像用变体
 * core（C-BLK@1 叶核编排 + 变体 CRC）。与 `run-wlbench-cgra-smoke`（WLKB 194 字
 * 块核通道）的区别：那一个只跑 5 个 CRC 核、不跑整链、不产出 v5 结果字。
 */
#include <stdint.h>
#include <stddef.h>

#include "wlbench.h"
#ifndef WL_CPU_ONLY
#include "cgracc_target.h"
#include "gpcp_cgra.h"
#endif

/* freestanding：变体 core 的大结构体赋值可能让 GCC 发射 memcpy/memset；
 * SoC 裸机没有 libc，这里补最小实现（与 wlbench_bm.c 同款）。 */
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
#define EXIT_ADDR     0x40010000u
#define EXIT_MAGIC    0x600Du
#define RESULT_MAGIC  0x574C4243u

/* smoke 口径固定 1 slot / seed=1；保留宏以便将来做其它档位时不用改结构。 */
#ifndef WL_BM_SLOTS
#define WL_BM_SLOTS 1
#endif
#ifndef WL_BM_SEED
#define WL_BM_SEED 1
#endif

/* cgracc 桩导出的反向证据（host_stubs.c 里的全局）：搬运/装载/启动失败、
 * 量化饱和次数。判定器要求两者都为 0。 */
#ifndef WL_CPU_ONLY
extern uint32_t cgracc_stub_err;
extern uint32_t cgracc_stub_sat;
#endif

/* ~12.2 MiB：放 .bss（link_wlbench.ld 安排在结果区之前，构建期有 ASSERT）。 */
static wl_state g_state;

/* P1.0c：严格同二进制 A/B 运行期开关。TB 用 --load 在 0x81F00000 放一个
 * 32-bit 字（bit0=FFT8 走 CPU、bit1=LDPC 走 CPU）；未加载时为 0 = 全 CGRA。 */
#define RT_SWITCH_ADDR 0x81E00800u

extern uint32_t g_wl_rt_cgra_off;

int main(void)
{
    wl_config cfg;
    uint32_t *res = (uint32_t *)RESULT_BASE;
    int i;

    {
        uint32_t sw = *(volatile uint32_t *)(uintptr_t)RT_SWITCH_ADDR;
        g_wl_rt_cgra_off = (sw >> 16) == 0x0FF1u ? (sw & 0xFFFFu) : 0u;
    }

    /* 清 CGRA 性能计数器（PERF_CTRL @ 0x68），让统计只覆盖本次运行 */
#ifndef WL_CPU_ONLY
    gpcp_cgra_write(CGRA_TARGET_BASE, 0x0068u, 1u);
#endif

    /* 默认配置 + 与 programs/wl_cli.c 的 --smoke 完全同参覆盖
     * （见 wl_cli.c:334-347；顺序与字段一致，validate 只读不改）。 */
    wl_config_default(&cfg);
    cfg.nr_prb = 1;
    cfg.phy.fixed_prb = 1;
    cfg.phy.max_prb = 1;
    cfg.coreset_rb = 1;
    cfg.n_ue = 1;
    cfg.slots = WL_BM_SLOTS;
    cfg.carrier_count = 1;
    cfg.n_cells = 1;
    cfg.channel_model = WL_CH_SIMPLIFIED;
    cfg.phy.ldpc_iter = 1;
    cfg.seed = WL_BM_SEED;
    /* 默认 rbg_size=4 超出 smoke 的 1 PRB 带宽；CLI 在 --smoke 里收敛到 1，
     * wl_state_init 也会 clamp，这里显式写死保证与 host 完全同参。 */
    cfg.rbg_size = 1;
    /* wl_cli.c:371-376：邻区模型/调度 slot 从顶层配置同步到 PHY 副本。
     * 默认值本来就相等（phy.n_cells=1、isolation=40、load=100、slot=0），
     * 显式同步是为了让"完全同参"不依赖默认值巧合。 */
    cfg.phy.n_cells = cfg.n_cells;
    cfg.phy.cell_isolation_db = cfg.cell_isolation_db;
    cfg.phy.neighbor_load_pct = cfg.neighbor_load_pct;
    cfg.phy.neighbor_load_var = cfg.neighbor_load_var;
    cfg.phy.slot = 0;

    /* 变体主链整链：TX -> 信道 -> RX（CRC 五个核经弱符号替换走 CGRA 桩）。 */
#ifdef WL_PROFILE
    {
        uint64_t t0, t1, t2, t3;
        extern uint64_t g_wl_prof[12];
        extern uint64_t g_wl_prof_tx[8];
        extern uint64_t g_wl_prof_enc[4];
        extern uint64_t g_wl_prof_fx[8];
        extern uint64_t g_wl_prof_mac[9];
        extern uint64_t g_wl_prof_rx5[8];
        extern uint64_t g_wl_prof_rx6[8];
        extern uint64_t g_wl_prof_p1[4];
        extern uint64_t g_wl_prof_p2[4];
        int k;
        uint64_t *pr = (uint64_t *)(RESULT_BASE + 384u * 4u);
        uint32_t wi0[7];
        uint32_t win_init[7];
        static const uint32_t widx[7] = { 0u, 1u, 15u, 54u, 56u, 64u, 65u };
        __asm__ __volatile__("rdcycle %0" : "=r"(t0));
        for (k = 0; k < 7; k++)
            wi0[k] = gpcp_cgra_read(CGRA_TARGET_BASE, 0x0100u + 4u * widx[k]);
        wl_state_init(&g_state, &cfg);
        for (k = 0; k < 6; k++)
            win_init[k] = gpcp_cgra_read(CGRA_TARGET_BASE, 0x0100u + 4u * widx[k]) - wi0[k];
        __asm__ __volatile__("rdcycle %0" : "=r"(t1));
        for (k = 0; k < 12; k++) g_wl_prof[k] = 0;
        for (k = 0; k < 8; k++) g_wl_prof_tx[k] = 0;
        for (k = 0; k < 4; k++) g_wl_prof_enc[k] = 0;
        for (k = 0; k < 8; k++) g_wl_prof_fx[k] = 0;
        for (k = 0; k < 9; k++) g_wl_prof_mac[k] = 0;
        for (k = 0; k < 8; k++) g_wl_prof_rx5[k] = 0;
        for (k = 0; k < 8; k++) g_wl_prof_rx6[k] = 0;
        for (k = 0; k < 4; k++) g_wl_prof_p1[k] = 0;
        for (k = 0; k < 4; k++) g_wl_prof_p2[k] = 0;
        wl_run_to_end(&g_state);
        __asm__ __volatile__("rdcycle %0" : "=r"(t2));
        (void)wl_result_pack(&g_state, res, WL_RESULT_WORDS);
        __asm__ __volatile__("rdcycle %0" : "=r"(t3));
        pr[0] = t1 - t0;       /* wl_state_init（含 12MB .bss 清零） */
        pr[1] = t2 - t1;       /* wl_run_to_end（MAC 调度 + PHY 全链） */
        pr[2] = t3 - t2;       /* wl_result_pack */
        for (k = 0; k < 12; k++) pr[3 + k] = g_wl_prof[k];
        for (k = 0; k < 8; k++) pr[15 + k] = g_wl_prof_tx[k];
        for (k = 0; k < 4; k++) pr[23 + k] = g_wl_prof_enc[k];
        for (k = 0; k < 8; k++) pr[27 + k] = g_wl_prof_fx[k];
        for (k = 0; k < 9; k++) pr[35 + k] = g_wl_prof_mac[k];
        for (k = 0; k < 8; k++) pr[44 + k] = g_wl_prof_rx5[k];
        for (k = 0; k < 8; k++) pr[52 + k] = g_wl_prof_rx6[k];
        for (k = 0; k < 4; k++) pr[60 + k] = g_wl_prof_p1[k];
        for (k = 0; k < 4; k++) pr[64 + k] = g_wl_prof_p2[k];
        /* P4.33/P4.34/P4.37/P4.38/P4.39：smoke 点窗口 6-counter 差分 →
         *   RESULT_BASE[528..569] 与 [2] 子项 [570..573]
         *   [528..533]=init  [534..539]=lte_tick  [540..545]=[3] 噪声+写 grid
         *   [546..551]=[6] 解扰+RM+LDPC 译码+CRC  [552..557]=[2] TX IFFT+CP+信道卷积
         *   [558..563]=[5] 均衡+解调  [564..569]=[9] RX FFT
         *   [576..581]=TX FFT64（算子）  [582..587]=LDPC 译码（算子）
         *   （各段为 0 cycles/1 array_busy/3 issued/4 nop/15 dma_beats/64 agu_busy）
         *   [570..573]=[2] 子项 rdcycle：TX FFT / CP 拷贝 / ph_conv_channel
         *   [598..606]=各窗口第 7 项 idx65 bus_busy（init/lte/t3/t6/t2/t5/t9/txf/ldpc） */
        {
            extern uint64_t g_wl_win_lte[7];
            extern uint64_t g_wl_win_t3[7];
            extern uint64_t g_wl_win_t6[7];
            extern uint64_t g_wl_win_t2[7];
            extern uint64_t g_wl_win_t5[7];
            extern uint64_t g_wl_win_t9[7];
            extern uint64_t g_wl_win_txf[7];
            extern uint64_t g_wl_win_ldpc[7];
            extern uint64_t g_wl_prof_t2sub[4];
            extern uint64_t g_wl_prof_rxf[8];
            uint32_t *wp2 = (uint32_t *)(RESULT_BASE + 528u * 4u);
            for (k = 0; k < 6; k++) {
                wp2[0 + k] = win_init[k];
                wp2[6 + k] = (uint32_t)g_wl_win_lte[k];
                wp2[12 + k] = (uint32_t)g_wl_win_t3[k];
                wp2[18 + k] = (uint32_t)g_wl_win_t6[k];
                wp2[24 + k] = (uint32_t)g_wl_win_t2[k];
                wp2[30 + k] = (uint32_t)g_wl_win_t5[k];
                wp2[36 + k] = (uint32_t)g_wl_win_t9[k];
                wp2[48 + k] = (uint32_t)g_wl_win_txf[k];
                wp2[54 + k] = (uint32_t)g_wl_win_ldpc[k];
            }
            /* 各窗口第 7 项（idx65 bus_busy）单独追加：RESULT_BASE[598..606]
             * （指标顺序 init/lte/t3/t6/t2/t5/t9/txf/ldpc，原 6 项布局不变） */
            wp2[70] = win_init[6];
            wp2[71] = (uint32_t)g_wl_win_lte[6];
            wp2[72] = (uint32_t)g_wl_win_t3[6];
            wp2[73] = (uint32_t)g_wl_win_t6[6];
            wp2[74] = (uint32_t)g_wl_win_t2[6];
            wp2[75] = (uint32_t)g_wl_win_t5[6];
            wp2[76] = (uint32_t)g_wl_win_t9[6];
            wp2[77] = (uint32_t)g_wl_win_txf[6];
            wp2[78] = (uint32_t)g_wl_win_ldpc[6];
            for (k = 0; k < 4; k++)
                wp2[42 + k] = (uint32_t)g_wl_prof_t2sub[k];
            for (k = 0; k < 8; k++)
                wp2[60 + k] = (uint32_t)g_wl_prof_rxf[k];
            /* C10 第 6 指标：内部 scratch DMA 累计忙拍（0x5100_1020 只读）
             * → RESULT_BASE[620]（占用率 = 忙拍 / 整链拍数） */
            wp2[92] = *(volatile uint32_t *)(uintptr_t)
                      (CGRA_TARGET_BASE + 0x01000000u + 0x1020u);
        }
    }
#else
    wl_state_init(&g_state, &cfg);
    wl_run_to_end(&g_state);
    (void)wl_result_pack(&g_state, res, WL_RESULT_WORDS);
#endif

    /* 尾部协议（与 wlbench_bm.c:276-294 同布局，便于既有/新增 checker 复用） */
    res[WL_RESULT_WORDS + 0] = RESULT_MAGIC;
    res[WL_RESULT_WORDS + 1] = (uint32_t)WL_BM_SLOTS;
    res[WL_RESULT_WORDS + 2] = (uint32_t)WL_BM_SEED;
    res[WL_RESULT_WORDS + 3] = EXIT_MAGIC;

    /* 65 个性能计数器（perf.h 的索引 0..64；64=agu_busy @0x0200） */
#ifndef WL_CPU_ONLY
    for (i = 0; i < 65; i++)
        res[WL_RESULT_WORDS + 4 + i] =
            gpcp_cgra_read(CGRA_TARGET_BASE, 0x0100u + 4u * (uint32_t)i);
#else
    for (i = 0; i < 65; i++)
        res[WL_RESULT_WORDS + 4 + i] = 0;
#endif

    /* 第 66 个计数器（perf.h 索引 65）：AXI 总线事务占用拍数（地址相位+等待+响应） */
#ifndef WL_CPU_ONLY
    res[WL_RESULT_WORDS + 74] =
        gpcp_cgra_read(CGRA_TARGET_BASE, 0x0204u);
#else
    res[WL_RESULT_WORDS + 74] = 0;
#endif

    /* 退休指令数（minstret）：CPI 归因用 */
    {
        uint64_t instret;
        __asm__ __volatile__("rdinstret %0" : "=r"(instret));
        res[WL_RESULT_WORDS + 69] = (uint32_t)instret;
        res[WL_RESULT_WORDS + 70] = (uint32_t)(instret >> 32);
    }

    /* 桩反向证据：B0 的唯一下沉通道是 CRC，两个计数都必须为 0。 */
#ifndef WL_CPU_ONLY
    res[WL_RESULT_WORDS + 71] = cgracc_stub_err;
    res[WL_RESULT_WORDS + 72] = cgracc_stub_sat;
    res[WL_RESULT_WORDS + 73] = g_wl_rt_cgra_off;
#else
    res[WL_RESULT_WORDS + 71] = 0;
    res[WL_RESULT_WORDS + 72] = 0;
#endif

    /* 结果区要能被 testbench 从 RAM 直接读到 */
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
