/* GPCP SoC — WiFi LDPC 描述符运行时（S4）：单镜像多 shape（N648/N1296/N1944）
 *
 * 生成物 rtdesc_wifi_ldpc.h（cgracc.rtdesc）提供：
 *   - 动态 shape 注册表 rd_shapes[]：按码长 n / Zc 查描述符（rd_find_n / rd_find_z）；
 *   - 运行期任务图调度器 rd_sched_*：job 只给 shape_n，init 时运行期解析描述符；
 *     deps 事件位图 + worker 估时代价做负载均衡规划，exec 按规划顺序经 worker->run 执行。
 * 本 bench 不含按码长分支的专用驱动：3 shape × max_iter 1/2/3 = 9 个 job 全走
 * 同一 worker（rt_worker_run → rd_decode → wl_tiled_rg_decode），golden 为通用
 * wl_wifi_gen_decode（基图 + Z 驱动）。同一二进制、运行期换描述符，无重编译。
 *
 * 结果区（RESULT_BASE = 0x81E00000，32-bit words，共 67 字 → --nwords 34）：
 *   [0] RD_N_SHAPES       [1] cgracc_stub_err    [2] 查表拍数合计 [3] 查表次数
 *   [4] sched.n_jobs      [5] sched.makespan_est [6] rt_err（自检/调度失败数）
 *   [7] 0x600D
 *   per-shape s (stride 20)：
 *     [8+s*20+0..3] = n, z, groups, msg_words
 *     [8+s*20+4+k*5 + 0..4] = post_diffs, cw_diffs, it_hw, it_ref, cycles
 *       （k=0..2 → max_iter=1..3）
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_compat.h"
#include "wl_wifi_ldpc_gen.h"
#include "wl_ldpc_tiled_rg.h"
#include "rtdesc_wifi_ldpc.h"

extern uint32_t cgracc_stub_err;

#define RESULT_BASE 0x81E00000u
#define EXIT_ADDR   0x40010000u
#define EXIT_MAGIC  0x600Du
#define RT_CASES    3u                 /* max_iter = 1..3 */

typedef struct {
    uint32_t post_diffs;
    uint32_t cw_diffs;
    int it_hw;
    int it_ref;
    uint32_t cycles;
} rt_case_t;

static int32_t g_llr_hw[RD_MAX_N] __attribute__((aligned(8)));
static int32_t g_llr_ref[RD_MAX_N] __attribute__((aligned(8)));
static int32_t g_msg_hw[RD_MAX_MSG_WORDS] __attribute__((aligned(8)));
static int32_t g_msg_ref[RD_MAX_E];
static uint8_t g_cw_hw[RD_MAX_N];
static uint8_t g_cw_ref[RD_MAX_N];
static rt_case_t g_cases[RD_N_SHAPES * RT_CASES];
static rd_job_t g_jobs[RD_N_SHAPES * RT_CASES];

static uint32_t rt_cycles(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

static const wl_wifi_code_t *g_cur_code;

static int rt_syndrome_ok(const uint8_t *cw)
{
    return wl_wifi_gen_syndrome_ok(g_cur_code, cw);
}

static void rt_fill_llr(uint32_t seed, uint32_t n)
{
    uint32_t st = seed ? seed : 1u, v;
    for (v = 0; v < n; v++) {
        st ^= st << 13;
        st ^= st >> 17;
        st ^= st << 5;
        g_llr_hw[v] = (int32_t)(st % 2001u) - 1000;
        g_llr_ref[v] = g_llr_hw[v];
    }
}

/* 唯一 worker（CGRA）：运行期用 job->shape（按 shape_n 查表所得）→ 通用 runner
 * → golden 对拍。job 之间顺序执行，故共享同一组静态缓冲。 */
static int rt_worker_run(void *ctx, const rd_shape_t *sh, rd_job_t *job)
{
    rt_case_t *c = (rt_case_t *)job->arg;
    wl_wifi_code_t code;
    uint32_t t0, t1, v, pd = 0u, cd = 0u;
    int it;
    (void)ctx;
    if (!c || !sh)
        return -1;
    code.zc = (int)sh->z;
    code.mb = (int)sh->mb;
    code.nb = (int)sh->nb;
    code.n = (int)sh->n;
    code.e = (int)sh->e;
    code.base = sh->base;
    g_cur_code = &code;
    rt_fill_llr(1234u, sh->n);
    t0 = rt_cycles();
    it = rd_decode(sh, g_llr_hw, g_msg_hw, job->max_iter, g_cw_hw,
                   rt_syndrome_ok);
    t1 = rt_cycles();
    job->n_iter = it;
    job->cycles = t1 - t0;
    c->cycles = t1 - t0;
    c->it_hw = it;
    c->it_ref = wl_wifi_gen_decode(&code, g_llr_ref, g_msg_ref,
                                   job->max_iter, g_cw_ref);
    for (v = 0; v < sh->n; v++) {
        if (g_llr_hw[v] != g_llr_ref[v])
            pd++;
        if (g_cw_hw[v] != g_cw_ref[v])
            cd++;
    }
    c->post_diffs = pd;
    c->cw_diffs = cd;
    return 0;
}

static const rd_worker_t g_worker = {
    "cgra", 0, rt_worker_run, 0, 0
};

int main(void)
{
    volatile uint32_t *res = (volatile uint32_t *)RESULT_BASE;
    volatile const rd_shape_t *sink = 0;
    static rd_sched_t sched;
    uint32_t s, k, i, rt_err = 0u;
    uint32_t t0, t1;

    /* 1) 描述符查表（shape 切换）开销：按码长 n 选表 */
    t0 = rt_cycles();
    for (i = 0; i < 256u; i++)
        for (k = 0; k < RD_N_SHAPES; k++)
            sink = rd_find_n(rd_shapes[k].n);
    t1 = rt_cycles();
    res[2] = t1 - t0;
    res[3] = 256u * RD_N_SHAPES;
    if (sink == 0)
        rt_err++;

    /* 2) 动态 shape 校验：未知 shape 必须拒绝；按 z 查表与按 n 一致 */
    if (rd_find_n(1234u) != 0 || rd_find_n(0u) != 0)
        rt_err++;
    for (s = 0; s < RD_N_SHAPES; s++)
        if (rd_find_z(rd_shapes[s].z) != &rd_shapes[s])
            rt_err++;

    /* 内核/常量常驻一次，3 个 shape 共用（切换只换描述符/表） */
    wl_tiled_rg_preheat();

    /* 3) 任务图：shape × max_iter(1..3)；job 只给 shape_n（运行期解析） */
    for (s = 0; s < RD_N_SHAPES; s++) {
        for (k = 0; k < RT_CASES; k++) {
            uint32_t idx = s * RT_CASES + k;
            rd_job_t *j = &g_jobs[idx];
            j->name = rd_shapes[s].id;
            j->shape_n = rd_shapes[s].n;
            j->shape = 0;
            j->llr = g_llr_hw;
            j->msg = g_msg_hw;
            j->msg_cap_words = RD_MAX_MSG_WORDS;
            j->cw = g_cw_hw;
            j->max_iter = (int)(k + 1u);
            j->deps = 0u;
            j->arg = &g_cases[idx];
        }
    }
    if (rd_sched_init(&sched, g_jobs, RD_N_SHAPES * RT_CASES, &g_worker, 1u) != 0)
        rt_err++;
    else if (rd_sched_plan(&sched) != 0)
        rt_err++;
    else if (rd_sched_exec(&sched) != 0)
        rt_err++;

    /* 4) 结果字 */
    res[0] = RD_N_SHAPES;
    res[1] = cgracc_stub_err;
    res[4] = sched.n_jobs;
    res[5] = sched.makespan_est;
    res[6] = rt_err;
    for (s = 0; s < RD_N_SHAPES; s++) {
        uint32_t base = 8u + s * 20u;
        res[base + 0u] = rd_shapes[s].n;
        res[base + 1u] = rd_shapes[s].z;
        res[base + 2u] = rd_shapes[s].groups;
        res[base + 3u] = rd_shapes[s].msg_words;
        for (k = 0; k < RT_CASES; k++) {
            const rt_case_t *c = &g_cases[s * RT_CASES + k];
            uint32_t off = base + 4u + k * 5u;
            res[off + 0u] = c->post_diffs;
            res[off + 1u] = c->cw_diffs;
            res[off + 2u] = (uint32_t)c->it_hw;
            res[off + 3u] = (uint32_t)c->it_ref;
            res[off + 4u] = c->cycles;
        }
    }
    res[7] = EXIT_MAGIC;

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
