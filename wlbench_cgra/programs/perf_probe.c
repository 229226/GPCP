/* perf_probe —— NR 满带宽单链路原型测速（P0-3 / A7）
 *
 * 只做一件事：用平台提供的单调微秒计时（wl_am_uptime_us）包住
 * wl_phy_link / wl_phy_prepare / wl_phy_rx，测「单链路每 slot 墙钟耗时」，
 * 并给出默认 slots 的反推值。
 *
 * 用法：
 *   make perf                                     # -O2，默认 nr-full 工作点
 *   build/perf_probe --preset nr-full --runs 300 --warm 50
 *   build/perf_probe --preset nr-full --qm 8 --rate 0.19
 *
 * 计时口径（与 docs/perf-baseline.md 一致）：
 *   link  = TX + 信道 + AWGN + RX（= wl_phy_link，未拆分）
 *   tx    = wl_phy_prepare（TX + 信道 + AWGN，计时区外生成静态激励）
 *   rx    = wl_phy_rx（只跑 DUT，等价于后端在计时区内的工作量）
 * 一次 link 对应 1 个 slot 里的 1 条链路；每 slot 的链路数由 MAC 调度决定，
 * 故 slots 反推统一按「单链路耗时」折算，并在文档里给出链路数。
 *
 * 约束：与主程序同样不使用动态内存——样本缓冲是文件级 static 定容数组；
 * 计时只用 AM 原语 wl_am_uptime_us（平台不建模时间时恒为 0，数值无意义，
 * 该语义在 docs/am.md 显式声明）。
 */
#include <stdlib.h>
#include <string.h>

#include "wl_am.h"
#include "wl_emitf.h"
#include "wl_phy.h"

#define PROBE_MAX_RUNS 8192

/* 本地牛顿迭代开方：wl_math.h 的 wl_sqrt 是 inline，单独一个 TU 链接本工具时
 * 编译器可能不内联而留下外部引用，故这里自带一份，保持本工具零外部依赖。 */
static double probe_sqrt(double x)
{
    double g;
    int i;
    if (x <= 0.0) return 0.0;
    g = x > 1.0 ? x : 1.0;
    for (i = 0; i < 48; i++) g = 0.5 * (g + x / g);
    return g;
}

/* 1.53 MiB 级静态激励与 4.3 MiB 上下文：必须落 .bss，不能放栈 */
static wl_phy_ctx g_ctx;
static wl_stim    g_stim;
static double     g_t_link[PROBE_MAX_RUNS];
static double     g_t_tx[PROBE_MAX_RUNS];
static double     g_t_rx[PROBE_MAX_RUNS];

static double now_ms(void)
{
    return (double)wl_am_uptime_us() * 1e-3;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static void summarize(const char *tag, double *v, int n)
{
    double sum = 0.0, sq = 0.0, mean, sd;
    int i;
    qsort(v, (size_t)n, sizeof(double), cmp_double);
    for (i = 0; i < n; i++) sum += v[i];
    mean = sum / (double)n;
    for (i = 0; i < n; i++) sq += (v[i] - mean) * (v[i] - mean);
    sd = n > 1 ? probe_sqrt(sq / (double)(n - 1)) : 0.0;
    wl_emitf("  %-5s n=%-4d mean %8.3f  p50 %8.3f  p95 %8.3f  p99 %8.3f"
           "  min %8.3f  max %8.3f  sd %7.3f  (ms)\n",
           tag, n, mean, v[n / 2], v[(int)(0.95 * (double)(n - 1))],
           v[(int)(0.99 * (double)(n - 1))], v[0], v[n - 1], sd);
}

/* 按 §6.4 公式反推默认 slots 与 gate slots。 */
static void slots_decision(double t_slot_s)
{
    double d = 48.0 / t_slot_s;
    double g = 10.0 / t_slot_s;
    int slots_default = (int)(d < 1.0 ? 1.0 : d);
    int gate = (int)(g < 2.0 ? 2.0 : g);
    if (slots_default > 500) slots_default = 500;
    if (slots_default < 1) slots_default = 1;
    if (gate > 50) gate = 50;
    if (gate < 2) gate = 2;
    wl_emitf("  slots_default = clamp(floor(48/%.5f),1,500) = %d\n",
           t_slot_s, slots_default);
    wl_emitf("  gate_slots    = clamp(floor(10/%.5f),2,50)  = %d\n",
           t_slot_s, gate);
}

int main(int argc, char **argv)
{
    wl_phy_cfg c;
    const char *preset = "nr-full";
    int runs = 200, warm = 20, qm = 2, i, ok = 0;
    double rate = 0.19, snr_db = 10.0;
    double p95_link;

    for (i = 1; i < argc; i++) {
        const char *k = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : 0;
        if (v == 0) {
            wl_emitf("缺少参数值: %s\n", k);
            return 1;
        }
        if (strcmp(k, "--runs") == 0) runs = atoi(v);
        else if (strcmp(k, "--warm") == 0) warm = atoi(v);
        else if (strcmp(k, "--qm") == 0) qm = atoi(v);
        else if (strcmp(k, "--rate") == 0) rate = atof(v);
        else if (strcmp(k, "--snr") == 0) snr_db = atof(v);
        else if (strcmp(k, "--preset") == 0) preset = v;
        else {
            wl_emitf("未知参数: %s\n", k);
            return 1;
        }
        i++;
    }
    if (runs < 1) runs = 1;
    if (runs > PROBE_MAX_RUNS) runs = PROBE_MAX_RUNS;
    if (warm < 0) warm = 0;
    if (warm > PROBE_MAX_RUNS) warm = PROBE_MAX_RUNS;

    memset(&c, 0, sizeof(c));
    c.enable = 1;
    c.n_sym = 14;
    c.ce_mode = 1;
    c.ds_ns = 500.0;
    c.speed_kmh = 3.0;
    c.fc_ghz = 3.5;
    c.scs_khz = 15.0;
    if (strcmp(preset, "nr-full") == 0) {
        c.max_prb = WL_PHY_MAX_PRB;
        c.fixed_prb = WL_PHY_MAX_PRB;
        c.target_coded = 0;
        c.rate_cap = 0.19;
    } else if (strcmp(preset, "default") == 0) {
        c.max_prb = 6;
        c.target_coded = 1024;
    } else {
        wl_emitf("未知 preset: %s（支持 nr-full / default）\n", preset);
        return 1;
    }

    wl_phy_init(&g_ctx, &c);

    wl_emitf("wlbench perf_probe · preset=%s · qm=%d · rate=%.3f · snr=%.1f dB"
           " · warm=%d · runs=%d\n", preset, qm, rate, snr_db, warm, runs);

    for (i = 0; i < warm; i++)
        (void)wl_phy_link(&g_ctx, &c, snr_db, qm, rate, 1u);

    for (i = 0; i < runs; i++) {
        double t0 = now_ms();
        ok += wl_phy_link(&g_ctx, &c, snr_db, qm, rate, (uint64_t)i + 1u);
        g_t_link[i] = now_ms() - t0;
    }
    /* TX+信道：计时区外的静态激励生成 */
    for (i = 0; i < runs; i++) {
        double t0 = now_ms();
        (void)wl_phy_prepare(&g_ctx, &c, snr_db, qm, rate, 7u, &g_stim);
        g_t_tx[i] = now_ms() - t0;
    }
    /* RX：只用同一份激励，等价于后端在计时区内的工作量 */
    for (i = 0; i < runs; i++) {
        double t0 = now_ms();
        (void)wl_phy_rx(&g_ctx, &c, &g_stim);
        g_t_rx[i] = now_ms() - t0;
    }

    wl_emitf("  PRB %d · FFT %d · info %d bits · CB %d · coded %d bits · "
           "ACK %d/%d\n",
           g_stim.prb, g_stim.n_fft, g_stim.info_len, g_stim.n_cb,
           g_stim.coded_cap, ok, runs);

    summarize("link", g_t_link, runs);
    summarize("tx", g_t_tx, runs);
    summarize("rx", g_t_rx, runs);

    {
        double sum = 0.0;
        for (i = 0; i < runs; i++) sum += g_t_tx[i];
        (void)sum;
    }
    /* 用排序后的 p95 作为保守的每链路耗时（summarize 已就地排序） */
    p95_link = g_t_link[(int)(0.95 * (double)(runs - 1))];
    wl_emitf("  LDPC 迭代累计 %ld · 译码 ops %ld · FFT 蝶形 %ld\n",
           (long)g_ctx.st.ldpc_iters, (long)g_ctx.st.ldpc_ops,
           (long)g_ctx.st.fft_ops);
    wl_emitf("  slots 反推（T_slot = p95 单链路耗时 %.4f ms）：\n", p95_link);
    slots_decision(p95_link * 1e-3);
    return 0;
}
