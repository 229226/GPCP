/* wl_run.c —— default 主链路主程序（程序层入口，跨平台一字不改）
 *
 * 与源仓同结构，只删掉变体不构建的部分（重负载算子块、--bench-rx 计时块）：
 *   ① 解析参数（平台已摘过落点参数）
 *   ② 主跑 + 结果字打包
 *   ③ 结果字块（文档流，恒定最先）
 *   ④ 人类摘要
 *   ⑤ cb_clamp 告警（wlbench: 前缀）
 *   ⑥ JSON 文档块（平台无 --json 落点时整块丢弃）
 *
 * 内存约束（A8）：g_state（≈3.78 MiB）必须是文件级 static 落 .bss，绝不落栈。
 */
#include <stdlib.h>
#include <string.h>

#include "wl_am.h"
#include "wl_program.h"

#include "wl_emit.h"
#include "wl_prog_internal.h"

static wl_state g_state;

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

/* ---------------------------------------------------------------- 主流程 */
int wl_program_main(int argc, char **argv)
{
    wl_cli cli;
    uint32_t words[WL_RESULT_WORDS];
    int rc;

    rc = wl_cli_parse(argc, argv, &cli);            /* ① */
    if (rc == WL_CLI_HELP) { wl_cli_usage(); return 0; }
    if (rc != WL_CLI_OK) return 1;

    wl_state_init(&g_state, &cli.cfg);              /* ② */
    wl_run_to_end(&g_state);
    rc = wl_result_pack(&g_state, words, WL_RESULT_WORDS);
    if (rc != (int)WL_RESULT_WORDS) {
        wl_emit_str("结果打包失败: ");
        wl_emit_i32((int32_t)rc);
        wl_emit_nl();
        return 1;
    }

    wl_report_result_block(words);                  /* ③ 文档流：恒定最先 */
    if (!cli.quiet) wl_report_summary(&cli.cfg, words);   /* ④ */
    cb_clamp_warn(&g_state);                             /* ⑤ */

    /* ⑥ JSON 文档：程序永远产出，平台按"是否有 --json 落点"决定落盘或丢弃。 */
    wl_report_json(&cli.cfg, words);
    return 0;
}