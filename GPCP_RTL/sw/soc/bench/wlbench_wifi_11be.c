/* GPCP SoC — IEEE 802.11be EHT SU 20 MHz（MCS 0）整链 + tiled LDPC 解码
 *
 * 第二制式端到端用例：整链复用 proto 场景的算子库 stages/wifi_stages.inc
 *（7 个 256 点 OFDM 符号：HE-STF + HE-LTF×2 + EHT-SIG + DATA×3，CP=16，
 *  234 数据子载波），阶段：
 *    dmrs → ofdm_demodulate（radix-2 CPU FFT）→ estimate → equalise →
 *    demap → decode（K=7 Viterbi + 802.11 N648_R12 LDPC）
 *
 * 解码阶段同 LLR 双跑对比（CPU 标量 vs tiled CGRA 引擎）：
 *   A) CPU 参考：wifi_decode()（wifi_stages.inc 自带：Viterbi + 标量
 *      flooding min-sum LDPC，10 迭代早停）；
 *   B) tiled：同一 Viterbi + DATA LDPC 走 tiled 引擎
 *      （wl_wifi_decode_cgra_tiled：N648_R12 描述表实例，通用行组调度器
 *       + LTE 大层 DEG8 五核链 353 拍）。
 *
 * 全 CPU 阶段用 PROTO_CPU_ONLY 编（不依赖共享架构的描述符环）；激励为
 * proto 场景生成的 stimulus.bin（--load ...@0x80400000）。
 *
 * 结果区（RESULT_BASE = 0x80070000，32-bit words）：
 *   [0]  sig_ok          Viterbi 输出 SIG 的尾 6 位为 0（应为 1）
 *   [1]  data_ok_cpu     CPU 解码伴随式通过（wifi_syn == 0）
 *   [2]  data_ok_hw      tiled 解码伴随式通过（应为 1）
 *   [3]  data_diffs      tiled cw[0..323] vs CPU wifi_hard[0..323]
 *   [4]  cw_diffs        tiled cw[0..647] vs CPU wifi_hard[0..647]
 *   [5]  it_ref          CPU LDPC 迭代数（wifi_iters）
 *   [6]  it_hw           tiled LDPC 返回迭代数
 *   [7]  syn_ref         CPU wifi_syn
 *   [8]  syn_hw          wl_wifi_syndrome_ok(cw_hw)（1 = 通过）
 *   [9]  t_chain         dmrs..demap 的 rdcycle
 *   [10] t_vit           Viterbi（K=7 BCC，42 步 × 64 状态）的 rdcycle
 *   [11] t_cpu_ldpc      CPU 标量 flooding LDPC（10 迭代早停）的 rdcycle
 *   [12] t_hw_ldpc       tiled LDPC（N648 描述表实例）的 rdcycle
 *   [13] t_pre           wl_wifi_preheat() 的 rdcycle（一次性）
 *   [14] stub_err
 *   [15] 0x600D
 *   [16] h_nz  [17] llr_max  [18] sig_cpu_diff
 *   [19..25] AGU 阶段快照（P4.29，agu_snap 累计 agu_busy，窗口 A）：entry / dmrs /
 *            fft256 / estimate / equalise / demap / viterbi 之后各一次
 *   [26]    AGU LDPC（窗口 B，perf_clear 后 tiled LDPC 的 agu_busy）
 *           注：仅默认构建有效；prof 构建（WL_WIFI_STAGE_PROF）下 res[20..24]=
 *           阶段拍数、res[25..50]=g_fft256_prof[0..25]（P4.30 含 AGU 内部剖分；S1.3 加 stage3 墙钟；
 *           S1.4 加 stage1 核/AGU/配置墙钟）；WL_FFT256_HALSTAT 时 res[51..63]=HAL 统计
 *           （0=up_words 1=dn_words 2=up_calls 3=dn_calls 4=imem_words 5=imem_calls
 *            6=run_calls 7=sync_calls 8=cyc_up 9=cyc_dn 10=cyc_imem 11=cyc_run 12=cyc_sync），
 *           仅 FFT256 窗口（reset→wifi_ofdm_demodulate_fft→读）
 *   [64..129] 66 个 CGRA 性能计数器（perf.h 索引 0..65，64=agu_busy，65=bus_busy；窗口 A
 *             链+Viterbi + 窗口 B tiled LDPC；tb --nwords 65）
 *             注：prof 构建（WL_WIFI_STAGE_PROF）下 [64..129] 改为 FFT256 窗口
 *             65-counter 差分（P4.31，被下沉程序窗口利用率）
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_compat.h"
#include "gpcp_cgra.h"
#include "soc_io.h"
#include "perf.h"
#include "gpcp_cgra_rt.h"
#include "cgracc_target.h"

#if defined(WL_FFT256_PROF) && defined(WL_FFT256_HALSTAT)
/* HAL 运行统计（仅 -DCGRACC_TILED_STATS 的实现提供符号；见 S1.4 prof 构建） */
extern uint32_t cgracc_tiled_stats_get(unsigned idx);
extern void cgracc_tiled_stats_reset(void);
#endif

/* 纯 CPU 路径：跳过 ssb_fft.inc 的共享架构描述符环依赖，FFT 走 radix-2 CPU。 */
#define PROTO_CPU_ONLY 1
/* P4.31/P4.32：prof 构建下窗口 65-counter 采集选择：
 *   0=FFT256（默认）1=Viterbi 2=tiled LDPC 3=estimate+equalise+demap（未下沉 CPU 段） */
#ifndef WL_WIFI_WIN_PROF
#define WL_WIFI_WIN_PROF 0
#endif
/* P4.6：FFT256 + Viterbi 走 tiled CGRA（可 -DWL_WIFI_NO_TILED_* 回退 A/B） */
#ifndef WL_WIFI_NO_TILED_FFT
#define WIFI_FFT_CGRA 1
#endif
#ifndef WL_WIFI_NO_TILED_VIT
#define WIFI_VIT_CGRA 1
#endif
#include "wifi_stages.inc"

#include "wl_wifi_ldpc.h"

extern uint32_t cgracc_stub_err;

#define EXIT_MAGIC   0x600Du

static uint32_t rdcycle_(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

static uint32_t count_diff_u8(const uint8_t *a, const uint8_t *b, int n)
{
    uint32_t d = 0;
    for (int i = 0; i < n; i++)
        if (a[i] != b[i])
            d++;
    return d;
}

/* AGU 阶段级剖分：agu_busy 快照（idx64 @0x0200）→ delta 存 res[19..26] */
static uint32_t agu_snap[8];
static int agu_n = 0;
static void wifi_agu_snap(void)
{
    if (agu_n < 8)
        agu_snap[agu_n++] = (uint32_t)perf_read(PERF_AGU_BUSY);
}

int main(void)
{
    volatile uint32_t *res = RESULT_BASE;
    uint32_t perf_a[CGRA_PERF_N_TILED];   /* perf 窗口 A 快照（链 + Viterbi，栈上） */
    static int32_t sig_llr[2 * WIFI_SIG_TRELLIS];
    static int32_t data_llr[WIFI_DATA_CODED];
    static int32_t data_llr_cpu[WIFI_DATA_CODED];
    static int32_t data_llr_hw[WIFI_DATA_CODED];
    static uint8_t sig_ref[WIFI_SIG_TRELLIS];
    static uint8_t sig_cpu[WIFI_SIG_TRELLIS];
    static uint8_t cw_hw[WL_WIFI_N];
    uint32_t t0, t_chain, t_vit, t_cpu_ldpc, t_hw_ldpc, t_pre;
    uint32_t sig_ok, data_ok_cpu, data_ok_hw, it_ref, it_hw, syn_ref, syn_hw;
    int i, m;

    wifi_setup((const uint32_t *)0);

    /* perf 窗口 A 从链开始计：dmrs..demap + Viterbi（不含 CPU 参考/预热） */
    perf_clear();
    wifi_agu_snap();  /* entry */

    /* ---- 整链阶段（除 decode）---- */
#ifdef WL_WIFI_STAGE_PROF
    {
        uint32_t st[8], a;
#if WL_WIFI_WIN_PROF == 0
        uint32_t pre[CGRA_PERF_N_TILED];
#endif
#if WL_WIFI_WIN_PROF == 3
        uint32_t pre_c[CGRA_PERF_N_TILED];
#endif
#define WST(i, call) do { a = rdcycle_(); call; st[i] = rdcycle_() - a; } while (0)
        WST(0, wifi_dmrs());
        wifi_agu_snap();
        /* P4.31：FFT256 窗口（被下沉程序）66-counter 差分 → res[64..129] */
#if defined(WL_FFT256_PROF) && defined(WL_FFT256_HALSTAT)
        cgracc_tiled_stats_reset();
#endif
#if WL_WIFI_WIN_PROF == 0
        for (i = 0; i < CGRA_PERF_N_TILED; i++) pre[i] = perf_read((uint32_t)i);
        WST(1, wifi_ofdm_demodulate_fft());
        for (i = 0; i < CGRA_PERF_N_TILED; i++)
            res[64 + i] = perf_read((uint32_t)i) - pre[i];
#else
        WST(1, wifi_ofdm_demodulate_fft());
#endif
#if defined(WL_FFT256_PROF) && defined(WL_FFT256_HALSTAT)
        for (i = 0; i < 13; i++) res[51 + i] = cgracc_tiled_stats_get((uint32_t)i);
#endif
        wifi_agu_snap();
#if WL_WIFI_WIN_PROF == 3
        /* P4.32：未下沉 CPU 段（estimate+equalise+demap）窗口 65-counter 差分 */
        for (i = 0; i < CGRA_PERF_N_TILED; i++) pre_c[i] = perf_read((uint32_t)i);
#endif
        WST(2, wifi_estimate());
        wifi_agu_snap();
        WST(3, wifi_equalise());
        wifi_agu_snap();
        WST(4, wifi_demap());
        wifi_agu_snap();
#if WL_WIFI_WIN_PROF == 3
        for (i = 0; i < CGRA_PERF_N_TILED; i++)
            res[64 + i] = perf_read((uint32_t)i) - pre_c[i];
#endif
        t_chain = st[0] + st[1] + st[2] + st[3] + st[4];
        for (i = 0; i < 5; i++) res[20 + i] = st[i];
#ifdef WL_FFT256_PROF
        {
            extern uint32_t g_fft256_prof[26];
            for (i = 0; i < 26; i++) res[25 + i] = g_fft256_prof[i];
        }
#endif
    }
#else
    t0 = rdcycle_();
    wifi_dmrs();
    wifi_agu_snap();
    wifi_ofdm_demodulate_fft();     /* 256 点 radix-2 CPU FFT */
    wifi_agu_snap();
    wifi_estimate();
    wifi_agu_snap();
    wifi_equalise();
    wifi_agu_snap();
    wifi_demap();
    wifi_agu_snap();
    t_chain = rdcycle_() - t0;
#endif

    /* 解调输出的 LLR 打包（与 wifi_stages.inc 的 wifi_decode 完全同序） */
    for (i = 0; i < WIFI_SIG_TRELLIS; i++) {
        sig_llr[2 * i] = wifi_llr[WIFI_SIG_SYM][2 * i];
        sig_llr[2 * i + 1] = wifi_llr[WIFI_SIG_SYM][2 * i + 1];
    }
    m = 0;
    for (int s = WIFI_DATA0; s < WIFI_NSYM; s++)
        for (int k = 0; k < WIFI_NDATA && m < WIFI_DATA_CODED; k++)
            data_llr[m++] = wifi_llr[s][k];
    while (m < WIFI_DATA_CODED)
        data_llr[m++] = 0;
    for (i = 0; i < WIFI_DATA_CODED; i++) {
        data_llr_cpu[i] = data_llr[i];
        data_llr_hw[i] = data_llr[i];
    }

    /* ---- SIG：K=7 Viterbi（CPU）；尾 6 位必须为 0 ---- */
#if WL_WIFI_WIN_PROF == 1
    /* P4.31：Viterbi 窗口 66-counter 差分 → res[64..129] */
    {
        uint32_t pre_v[CGRA_PERF_N_TILED];
        for (i = 0; i < CGRA_PERF_N_TILED; i++) pre_v[i] = perf_read((uint32_t)i);
        t0 = rdcycle_();
        wifi_viterbi(sig_llr, WIFI_SIG_TRELLIS, sig_ref);
        t_vit = rdcycle_() - t0;
        for (i = 0; i < CGRA_PERF_N_TILED; i++)
            res[64 + i] = perf_read((uint32_t)i) - pre_v[i];
    }
#else
    t0 = rdcycle_();
    wifi_viterbi(sig_llr, WIFI_SIG_TRELLIS, sig_ref);
    t_vit = rdcycle_() - t0;
#endif
    sig_ok = 1;
    for (i = WIFI_SIG_INFO; i < WIFI_SIG_TRELLIS; i++)
        if (sig_ref[i] != 0)
            sig_ok = 0;
    /* perf 窗口 A 快照（在 CPU 参考 Viterbi 与 CPU LDPC 参考之前） */
    wifi_agu_snap();  /* after Viterbi */
    for (i = 0; i < CGRA_PERF_N_TILED; i++) perf_a[i] = perf_read((uint32_t)i);
    perf_a[0] = perf_read(PERF_CYCLES);
#ifdef WIFI_VIT_CGRA
    /* P4.10b：对同一 LLR 跑 CPU 参考，逐位比较 42 bit SIG 输出
     * （旧检查只看尾 6 位为 0，无法抓 tiled Viterbi 数据错）。 */
    {
        uint32_t sig_diff = 0;
        wifi_viterbi_cpu(sig_llr, WIFI_SIG_TRELLIS, sig_cpu);
        for (i = 0; i < WIFI_SIG_TRELLIS; i++)
            if (sig_ref[i] != sig_cpu[i])
                sig_diff++;
        res[18] = sig_diff;
    }
#else
    res[18] = 0;
#endif

    /* ---- A) CPU 参考 LDPC：wifi_stages.inc 的标量 min-sum（10 迭代早停）---- */
    t0 = rdcycle_();
    wifi_ldpc_init();
    (void)wifi_ldpc_decode(data_llr_cpu);
    t_cpu_ldpc = rdcycle_() - t0;
    it_ref = wifi_iters;
    syn_ref = wifi_syn;
    data_ok_cpu = (wifi_syn == 0) ? 1u : 0u;

    /* ---- B) tiled LDPC：同一 LLR 上 tiled 引擎（N648 描述表实例）---- */
    t0 = rdcycle_();
    wl_wifi_preheat();              /* 一次性预热，不计入解码拍数 */
    t_pre = rdcycle_() - t0;

    /* perf 窗口 B 只计 tiled LDPC（预热/CPU 参考已排除） */
    perf_clear();
    t0 = rdcycle_();
    it_hw = (uint32_t)wl_wifi_decode_cgra_tiled(data_llr_hw, 10, cw_hw);
    t_hw_ldpc = rdcycle_() - t0;
#ifndef WL_WIFI_STAGE_PROF
    /* 65 个性能计数器：窗口 A（链+Viterbi）+ 窗口 B（tiled LDPC，紧跟 t_hw_ldpc
     * 快照，不含后续校验/结果打包的 CPU 开销）→ [64..128] */
    for (i = 0; i < CGRA_PERF_N_TILED; i++)
        res[64 + i] = perf_a[i] + perf_read((uint32_t)i);
    res[64 + 0] = perf_a[0] + perf_read(PERF_CYCLES);  /* 分母最后采样 */
#else
#if WL_WIFI_WIN_PROF == 2
    /* P4.31：tiled LDPC 窗口（perf_clear 后窗口 B）66-counter → res[64..129] */
    for (i = 0; i < CGRA_PERF_N_TILED; i++)
        res[64 + i] = perf_read((uint32_t)i);
    res[64 + 0] = perf_read(PERF_CYCLES);
#else
    /* prof 构建：res[64..129] = FFT256/Viterbi 窗口 66-counter 差分（见上） */
#endif
#endif

#ifndef WL_WIFI_STAGE_PROF
    /* window B：LDPC 的 AGU（perf_clear 后唯一快照，即 LDPC AGU 本身） */
    wifi_agu_snap();  /* after tiled LDPC （窗口 B） */
    res[26] = agu_snap[7];

    /* AGU 阶段级剖分：window A raw agu_snap[0..6]（entry..vit），
     * window B 在 perf_clear 之后，LDPC 后单次快照即 LDPC AGU。 */
    {
        for (i = 0; i < 7; i++)
            res[19 + i] = agu_snap[i];
    }
#else
    /* prof 构建：res[20..24]=阶段拍数、res[25..44]=g_fft256_prof[0..19]，
     * AGU 阶段剖分（res[19..26]）不再写出（默认构建专用）。 */
#endif
    syn_hw = (uint32_t)wl_wifi_syndrome_ok(cw_hw);
    data_ok_hw = syn_hw;

    /* ---- 对比（CPU 的 wifi_hard[0..647] / wifi_data[0..323]）---- */
    res[0] = sig_ok;
    res[1] = data_ok_cpu;
    res[2] = data_ok_hw;
    res[3] = count_diff_u8(cw_hw, wifi_hard, WIFI_DATA_INFO);
    res[4] = count_diff_u8(cw_hw, wifi_hard, WIFI_DATA_CODED);
    res[5] = it_ref;
    res[6] = it_hw;
    res[7] = syn_ref;
    res[8] = syn_hw;
    res[9] = t_chain;
    res[10] = t_vit;
    res[11] = t_cpu_ldpc;
    res[12] = t_hw_ldpc;
    res[13] = t_pre;
    res[14] = cgracc_stub_err;
    res[15] = EXIT_MAGIC;
    {
        /* P4.6 防退化：确认 LLR 链路非零（旧缩放 bug 会让 h=0 → LLR 全 0
         * 仍能通过 syndrome 检查）。 */
        uint32_t h_nz = 0, llr_max = 0;
        for (i = 0; i < WIFI_NDATA; i++)
            if (wifi_h[i][0] || wifi_h[i][1]) h_nz++;
        for (int s = 0; s < WIFI_NSYM; s++)
            for (i = 0; i < WIFI_NDATA; i++) {
                int32_t a = wifi_llr[s][i];
                if (a < 0) a = -a;
                if ((uint32_t)a > llr_max) llr_max = (uint32_t)a;
            }
        res[16] = h_nz;
        res[17] = llr_max;
    }

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    mmio_w(EXIT_ADDR, EXIT_MAGIC);
    return 0;
}
