/* wlbench —— 分项 benchmark API（单链路与 slot 级回放）
 *
 * prepare 在计时区外生成静态激励，run 只跑 DUT。周期计数属于运行方职责，
 * 本文件只维护 ops/jobs/mismatches。纯 C11，无 libc/libm。
 */
#include "wl_internal.h"

int wl_bench_prepare(wl_state *s, const wl_config *c,
                     wl_bench_link_stim *stim)
{
    if (s == 0 || c == 0 || stim == 0) return -1;
    return wl_phy_prepare(&s->phy_ctx, &c->phy, stim->snr_db, stim->qm,
                          stim->rate, stim->seed, &stim->phy);
}

int wl_bench_run(wl_state *s, const wl_config *c,
                 const wl_bench_link_stim *stim)
{
    if (s == 0 || c == 0 || stim == 0) return -1;
    return wl_phy_rx(&s->phy_ctx, &c->phy, &stim->phy);
}

/* 记录一次完整主运行的 PHY 调用序列；结果的引用布局始终是自描述结果字。 */
void wl_bench_record(wl_state *s)
{
    if (s == 0) return;
    g_bench_mode = 1;
    g_bench_njobs = 0;
    g_bench_job_idx = 0;
    wl_run_to_end(s);
    g_bench_mode = 0;
}

/* MAC 回放：调度器照常跑，PHY 用记录的 ok 做 oracle。 */
int wl_bench_run_mac(wl_state *s, wl_bench_stats *stats)
{
    int used;

    if (s == 0) return -1;
    if (stats != 0) {
        stats->ops = 0;
        stats->jobs = g_bench_njobs;
        stats->mismatches = 0;
    }
    g_bench_mode = 2;
    g_bench_job_idx = 0;
    wl_run_to_end(s);
    g_bench_mode = 0;
    used = g_bench_job_idx;
    if (stats != 0) stats->ops = (uint64_t)used;
    return used == g_bench_njobs ? 0 : -1;
}

/* RX 回放：每条记录用 prepare + rx 重跑；返回 0 = 全部 ok 与记录一致。 */
int wl_bench_run_rx(wl_state *s, wl_bench_stats *stats)
{
    int i, mism = 0;

    if (s == 0) return -1;
    for (i = 0; i < g_bench_njobs; i++) {
        const wl_bench_job *j = &g_bench_jobs[i];
        int rc, ok;
        rc = wl_phy_prepare(&s->phy_ctx, &s->cfg.phy, j->snr_db, j->qm,
                            j->rate, j->seed, &g_bench_stim);
        if (rc != 0) { mism++; continue; }
        ok = wl_phy_rx(&s->phy_ctx, &s->cfg.phy, &g_bench_stim);
        if (ok != j->ok) mism++;
    }
    if (stats != 0) {
        stats->ops = (uint64_t)g_bench_njobs;
        stats->jobs = g_bench_njobs;
        stats->mismatches = mism;
    }
    return mism ? -1 : 0;
}
