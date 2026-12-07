/* wl_run.c —— 主程序（程序层入口，跨平台一字不改）
 *
 * 结构（顺序即语义，改动前请先读 docs/architecture-am.md §3.2）：
 *   ① 解析参数（平台已摘过落点参数）
 *   ② 主跑 + --repeat 逐值校验
 *   ③ 结果字块（文档流，恒定最先）
 *   ④ 人类摘要（!quiet）
 *   ⑤ cb_clamp 告警（wlbench: 前缀）
 *   ⑥ BENCH-RX 计时（!quiet 无关，与改造前一致）
 *   ⑦ heavy 块（文档流）+ heavy 摘要（!quiet）
 *   ⑧ JSON 文档块（平台无 --json 落点时整块丢弃）
 *
 * 内存约束（A8）：g_state（≈3.78 MiB）与 g_bench_link_stim（≈1.54 MiB）
 * 必须是**文件级 static** 落 .bss，绝不落栈。
 */
#include <stdlib.h>
#include <string.h>

#include "wl_am.h"
#include "wl_program.h"

#include "wl_emit.h"
#include "wl_prog_internal.h"

static wl_state g_state;
static wl_bench_link_stim g_bench_link_stim;

/* ---------------------------------------------------------------- ⑤ 告警 */
static void cb_clamp_warn(const wl_state *s)
{
    if (s->phy_ctx.st.cb_clamp_cnt <= 0) return;
    /* TB 超出 LDPC 码块容量时 phy_run 会显式拒绝（返回 NACK + 计数），
     * 这里明确告警：该计数**不进结果字**（契约不动），
     * 库调用方读 wl_phy_stats.cb_clamp_cnt，见 docs/correctness.md。 */
    wl_emit_str("wlbench: TB exceeds LDPC CB cap, run rejected (cb_clamp=");
    wl_emit_i64(s->phy_ctx.st.cb_clamp_cnt);
    wl_emit_str(" of ");
    wl_emit_i64(s->phy_ctx.st.tb_ok + s->phy_ctx.st.tb_fail);
    wl_emit_str(" links; reduce --phy-prb/--phy-bits or set --phy-rate-cap)\n");
}

/* ---------------------------------------------------------------- ⑥ BENCH-RX
 * 单链路 RX 计时：prepare 在计时区外，run 只跑 RX（等价于 DUT 视角）。
 * 计时源是 wl_am_uptime_us（平台提供），因此本函数在平台不建模时间时
 * 只会输出 0.0000 ms/次 —— 语义已在 docs/am.md 声明。
 */
static int bench_rx_run(const wl_cli *cli)
{
    uint64_t t0, t1;
    double secs;
    int idx, n_ok = 0;

    g_bench_link_stim.qm = 2;
    g_bench_link_stim.snr_db = 10.0;
    g_bench_link_stim.rate = 0.19;
    g_bench_link_stim.seed = 1;
    wl_state_init(&g_state, &cli->cfg);
    if (wl_bench_prepare(&g_state, &cli->cfg, &g_bench_link_stim) != 0) {
        wl_emit_str("单链路 prepare 失败（配置超出 LDPC 码块容量？）\n");
        return 1;
    }
    t0 = wl_am_uptime_us();
    for (idx = 0; idx < cli->bench_rx; idx++)
        n_ok += wl_bench_run(&g_state, &cli->cfg, &g_bench_link_stim);
    t1 = wl_am_uptime_us();
    secs = (double)(t1 - t0) * 1e-6;

    wl_emit_str("BENCH-RX ");
    wl_emit_i32((int32_t)cli->bench_rx);
    wl_emit_str(" 次 · ");
    wl_emit_fixed(secs * 1000.0 / (double)cli->bench_rx, 4);
    wl_emit_str(" ms/次 · ACK ");
    wl_emit_i32((int32_t)n_ok);
    wl_emit_str("/");
    wl_emit_i32((int32_t)cli->bench_rx);
    wl_emit_str(" · PRB ");
    wl_emit_i32((int32_t)g_bench_link_stim.phy.prb);
    wl_emit_str(" · FFT ");
    wl_emit_i32((int32_t)g_bench_link_stim.phy.n_fft);
    wl_emit_str(" · info ");
    wl_emit_i32((int32_t)g_bench_link_stim.phy.info_len);
    wl_emit_str(" bits · CB ");
    wl_emit_i32((int32_t)g_bench_link_stim.phy.n_cb);
    wl_emit_nl();
    return 0;
}

/* ---------------------------------------------------------------- 主流程 */
int wl_program_main(int argc, char **argv)
{
    wl_cli cli;
    uint32_t words[WL_RESULT_WORDS];
    uint32_t first[WL_RESULT_WORDS];
    uint32_t heavy_words[WL_HEAVY_RESULT_WORDS];
    int run, idx, rc;

    rc = wl_cli_parse(argc, argv, &cli);            /* ① */
    if (rc == WL_CLI_HELP) { wl_cli_usage(); return 0; }
    if (rc != WL_CLI_OK) return 1;

    for (run = 0; run < cli.repeat; run++) {        /* ② */
        wl_state_init(&g_state, &cli.cfg);
        g_state.heavy_enabled = cli.heavy;
        wl_run_to_end(&g_state);
        rc = wl_result_pack(&g_state, words, WL_RESULT_WORDS);
        if (rc != (int)WL_RESULT_WORDS) {
            wl_emit_str("结果打包失败: ");
            wl_emit_i32((int32_t)rc);
            wl_emit_nl();
            return 1;
        }
        if (run == 0) {
            for (idx = 0; idx < (int)WL_RESULT_WORDS; idx++) first[idx] = words[idx];
        } else {
            for (idx = 0; idx < (int)WL_RESULT_WORDS; idx++) {
                if (first[idx] != words[idx]) {
                    wl_emit_str("--repeat 逐值不一致: index ");
                    wl_emit_i32((int32_t)idx);
                    wl_emit_str(" (");
                    wl_emit_u32(first[idx]);
                    wl_emit_str(" != ");
                    wl_emit_u32(words[idx]);
                    wl_emit_str(")\n");
                    return 1;
                }
            }
        }
    }

    wl_report_result_block(words);                  /* ③ 文档流：恒定最先 */
    if (!cli.quiet) wl_report_summary(&cli.cfg, words);   /* ④ */
    cb_clamp_warn(&g_state);                             /* ⑤ */
    if (cli.bench_rx > 0 && bench_rx_run(&cli) != 0) return 1;  /* ⑥ */

    if (cli.heavy) {                                     /* ⑦ */
        wl_heavy_stats hs;
        rc = wl_heavy_run(&cli.hc, &hs);
        if (rc != 0) {
            wl_emit_str("重负载算子运行失败: ");
            wl_emit_i32((int32_t)rc);
            wl_emit_nl();
            return 1;
        }
        rc = wl_heavy_result_pack(&cli.hc, &hs, heavy_words,
                                  (int)WL_HEAVY_RESULT_WORDS);
        if (rc != (int)WL_HEAVY_RESULT_WORDS) {
            wl_emit_str("重负载结果打包失败: ");
            wl_emit_i32((int32_t)rc);
            wl_emit_nl();
            return 1;
        }
        wl_report_heavy_block(&cli.hc, &hs, heavy_words);
        if (!cli.quiet) wl_report_heavy_summary(&cli.hc, &hs);
    }

    /* ⑧ JSON 文档：程序永远产出，平台按"是否有 --json 落点"决定落盘或丢弃。
     * 这样程序无需知道 --json 是否存在（落点归属在平台侧）。 */
    wl_report_json(&cli.cfg, words);
    return 0;
}
