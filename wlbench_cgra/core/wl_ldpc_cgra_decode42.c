/* wl_ldpc_cgra_decode42 —— 混合 decode 集成（契约 C-DECODE-PIPE@1）
 *
 * 按 rb=0..41 顺序调度 42 层；use_cgra[L]=1 且该层紧凑数据区可单页放下时，
 * 走层异步桩（launch/join，DMA↔阵列双页重叠）；否则回退 host 宏版
 * wl_ldpc_layer_{L}_cgra(post, msg, 49152)。两者数值语义一致，因此整链输出
 * 码字与全 host 的 wl_ldpc_decode_cgra 逐位相同（R4）。
 */
#include <stddef.h>
#include <stdlib.h>
#include "wl_ldpc_cgra_decode42.h"

#include "wl_ldpc.h"
#include "wl_ldpc_bg2.h"
#include "wl_ldpc_cgra.h"
#include "wl_ldpc_cgra_compact42_host.h"

/* 路径B：每层 run 前设置该 CB 的 spad 视图（A=0/page0-1, B=1/page2-3）。
 * host REF 自检不含 HAL，故仅在非 REF（VP/mixed）构建下调用。 */
#ifndef WL_LDPC_COMPACT_HOST_REF
extern int cgracc_target_set_view(unsigned long base, unsigned int view);
#endif

#define D42_ZC WL_LDPC_CGRA_ZC
#define D42_SCALE ((wl_q16)WL_LDPC_CGRA_SCALE_Q16)
/* C-LAYER42-KERNEL@2 + T26 hw-loop 双页窗口：单段可用满 2048 字，
 * DEG6/8/10（data_words 1152..1920）也能单段下沉；40 位 ISA 下跨页
 * 地址平移正确（layer0 RTL EVM 0/1536）。 */
#define D42_SPAD_WORDS 2048

typedef void (*d42_compact_fn)(int32_t *post, int32_t *msg);
typedef void (*d42_host_fn)(int32_t *post, int32_t *msg, wl_q16 scale);

static const d42_compact_fn D42_COMPACT[WL_LDPC_CGRA_MB] = {
    wl_ldpc_layer_0_compact_host,  wl_ldpc_layer_1_compact_host,
    wl_ldpc_layer_2_compact_host,  wl_ldpc_layer_3_compact_host,
    wl_ldpc_layer_4_compact_host,  wl_ldpc_layer_5_compact_host,
    wl_ldpc_layer_6_compact_host,  wl_ldpc_layer_7_compact_host,
    wl_ldpc_layer_8_compact_host,  wl_ldpc_layer_9_compact_host,
    wl_ldpc_layer_10_compact_host, wl_ldpc_layer_11_compact_host,
    wl_ldpc_layer_12_compact_host, wl_ldpc_layer_13_compact_host,
    wl_ldpc_layer_14_compact_host, wl_ldpc_layer_15_compact_host,
    wl_ldpc_layer_16_compact_host, wl_ldpc_layer_17_compact_host,
    wl_ldpc_layer_18_compact_host, wl_ldpc_layer_19_compact_host,
    wl_ldpc_layer_20_compact_host, wl_ldpc_layer_21_compact_host,
    wl_ldpc_layer_22_compact_host, wl_ldpc_layer_23_compact_host,
    wl_ldpc_layer_24_compact_host, wl_ldpc_layer_25_compact_host,
    wl_ldpc_layer_26_compact_host, wl_ldpc_layer_27_compact_host,
    wl_ldpc_layer_28_compact_host, wl_ldpc_layer_29_compact_host,
    wl_ldpc_layer_30_compact_host, wl_ldpc_layer_31_compact_host,
    wl_ldpc_layer_32_compact_host, wl_ldpc_layer_33_compact_host,
    wl_ldpc_layer_34_compact_host, wl_ldpc_layer_35_compact_host,
    wl_ldpc_layer_36_compact_host, wl_ldpc_layer_37_compact_host,
    wl_ldpc_layer_38_compact_host, wl_ldpc_layer_39_compact_host,
    wl_ldpc_layer_40_compact_host, wl_ldpc_layer_41_compact_host,
};

static const d42_host_fn D42_HOST[WL_LDPC_CGRA_MB] = {
    wl_ldpc_layer_0_cgra,  wl_ldpc_layer_1_cgra,  wl_ldpc_layer_2_cgra,
    wl_ldpc_layer_3_cgra,  wl_ldpc_layer_4_cgra,  wl_ldpc_layer_5_cgra,
    wl_ldpc_layer_6_cgra,  wl_ldpc_layer_7_cgra,  wl_ldpc_layer_8_cgra,
    wl_ldpc_layer_9_cgra,  wl_ldpc_layer_10_cgra, wl_ldpc_layer_11_cgra,
    wl_ldpc_layer_12_cgra, wl_ldpc_layer_13_cgra, wl_ldpc_layer_14_cgra,
    wl_ldpc_layer_15_cgra, wl_ldpc_layer_16_cgra, wl_ldpc_layer_17_cgra,
    wl_ldpc_layer_18_cgra, wl_ldpc_layer_19_cgra, wl_ldpc_layer_20_cgra,
    wl_ldpc_layer_21_cgra, wl_ldpc_layer_22_cgra, wl_ldpc_layer_23_cgra,
    wl_ldpc_layer_24_cgra, wl_ldpc_layer_25_cgra, wl_ldpc_layer_26_cgra,
    wl_ldpc_layer_27_cgra, wl_ldpc_layer_28_cgra, wl_ldpc_layer_29_cgra,
    wl_ldpc_layer_30_cgra, wl_ldpc_layer_31_cgra, wl_ldpc_layer_32_cgra,
    wl_ldpc_layer_33_cgra, wl_ldpc_layer_34_cgra, wl_ldpc_layer_35_cgra,
    wl_ldpc_layer_36_cgra, wl_ldpc_layer_37_cgra, wl_ldpc_layer_38_cgra,
    wl_ldpc_layer_39_cgra, wl_ldpc_layer_40_cgra, wl_ldpc_layer_41_cgra,
};

static int32_t g_post_mixed[WL_LDPC_CGRA_N];
static int32_t g_msg_mixed[WL_LDPC_CGRA_E];

/* 双 CB 交错解码状态：A/B 各一套独立 post/msg。
 * 层函数无全局状态，因此交替顺序执行与分别单解逐位一致。 */
static int32_t g_post_pair[2][WL_LDPC_CGRA_N];
static int32_t g_msg_pair[2][WL_LDPC_CGRA_E];

/* 默认（无开关）逐层回退原始 host 宏路径（wl_ldpc_layer_L_cgra），与 T37 基线
 * wl_ldpc_decode_cgra 逐位一致；仅显式 WL_LDPC_CGRA_COMPACT=1 才把层下沉到阵列。 */
static int d42_compact_enabled(void)
{
    const char *e = getenv("WL_LDPC_CGRA_COMPACT");
    return e != NULL && e[0] != '\0' && e[0] != '0';
}

/* 单页/双页窗口可用性：DEG 为该层 BG2 基矩阵行的非零块数，
 * data_words = DEG*96*2；超过 2048 才回退（BG2 最大 1920 可下沉）。 */
static int d42_compact_available(int layer)
{
    int col, deg = 0;

    if (layer < 0 || layer >= WL_LDPC_CGRA_MB)
        return 0;
    for (col = 0; col < WL_BG2_COLS; col++) {
        if (wl_bg2_shift[layer][col] >= 0)
            deg++;
    }
    return WL_LDPC_COMPACT42_HOST_DATA_WORDS(deg) <= D42_SPAD_WORDS;
}

/* 单层执行：对指定 CB 槽（0/1）按 use 选紧凑核或 host 回退。
 * post/msg 显式传入，便于同步回退时作用于任意 CB 的缓冲。 */
static void d42_run_one(int cb, int L, const int *use, int32_t *post, int32_t *msg)
{
#ifndef WL_LDPC_COMPACT_HOST_REF
    cgracc_target_set_view(0ul, (unsigned)cb);   /* run 落该 CB 视图页 */
#endif

    if (d42_compact_enabled() && use != NULL && use[L] && d42_compact_available(L))
        D42_COMPACT[L](post, msg);
    else
        D42_HOST[L](post, msg, D42_SCALE);
}

static void d42_run_layer(int cb, int L, const int *use)
{
    d42_run_one(cb, L, use, g_post_pair[cb], g_msg_pair[cb]);
}

int wl_ldpc_decode_cgra_mixed(const int32_t *llr, int max_iter, uint8_t *cw,
                              const int *use_cgra)
{
    int iter, v, L, ok = 0;

    if (llr == NULL || cw == NULL)
        return 0;
    if (max_iter < 1)
        max_iter = 1;

for (v = 0; v < WL_LDPC_CGRA_N; v++)
        g_post_mixed[v] = llr[v];
    for (v = 0; v < WL_LDPC_CGRA_E; v++)
        g_msg_mixed[v] = 0;

    for (iter = 0; iter < max_iter; iter++) {
        for (L = 0; L < WL_LDPC_CGRA_MB; L++) {
            if (d42_compact_enabled() && use_cgra != NULL && use_cgra[L] &&
                d42_compact_available(L))
                D42_COMPACT[L](g_post_mixed, g_msg_mixed);
            else
                D42_HOST[L](g_post_mixed, g_msg_mixed, D42_SCALE);
        }
        for (v = 0; v < WL_LDPC_CGRA_N; v++)
            cw[v] = (uint8_t)(g_post_mixed[v] < 0);
        if (wl_ldpc_syndrome_ok(D42_ZC, cw)) {
            ok = 1;
            iter++;
            break;
        }
    }
    return ok ? iter : max_iter;
}

/* ---- 双 CB 交错同步/异步调度 ------------------------------------------ */

static void d42_pair_init(const int32_t *llrA, const int32_t *llrB)
{
    int v;

    for (v = 0; v < WL_LDPC_CGRA_N; v++) {
        g_post_pair[0][v] = llrA[v];
        g_post_pair[1][v] = llrB[v];
    }
    for (v = 0; v < WL_LDPC_CGRA_E; v++) {
        g_msg_pair[0][v] = 0;
        g_msg_pair[1][v] = 0;
    }
}

/* 同步双 CB 解码（基线/golden 与 HAL 失败回退用）：A/B 逐层顺序执行。 */
static void d42_pair_sync(const int32_t *llrA, const int32_t *llrB, int max_iter,
                          uint8_t *cwA, uint8_t *cwB, const int *useA,
                          const int *useB, int *iterA, int *iterB)
{
    int iter, v, L, okA = 0, okB = 0, itA = max_iter, itB = max_iter;

    d42_pair_init(llrA, llrB);
    for (iter = 0; iter < max_iter; iter++) {
        for (L = 0; L < WL_LDPC_CGRA_MB; L++) {
            if (!okA) d42_run_layer(0, L, useA);
            if (!okB) d42_run_layer(1, L, useB);
        }
        if (!okA) {
            for (v = 0; v < WL_LDPC_CGRA_N; v++)
                cwA[v] = (uint8_t)(g_post_pair[0][v] < 0);
            if (wl_ldpc_syndrome_ok(D42_ZC, cwA)) { okA = 1; itA = iter + 1; }
        }
        if (!okB) {
            for (v = 0; v < WL_LDPC_CGRA_N; v++)
                cwB[v] = (uint8_t)(g_post_pair[1][v] < 0);
            if (wl_ldpc_syndrome_ok(D42_ZC, cwB)) { okB = 1; itB = iter + 1; }
        }
        if (okA && okB)
            break;
    }
    if (iterA) *iterA = itA;
    if (iterB) *iterB = itB;
}

#ifndef WL_LDPC_COMPACT_HOST_REF
/* 流水开关（design.md §2.3 开放决策）：WL_LDPC_PIPE/WL_PHY_CGRA_PIPE=1 时才走
 * A/B 异步交错；默认关闭，mixed_pair 走同步逐层交错，与基线逐字一致。 */
static int d42_pipe_enabled(void)
{
    const char *e = getenv("WL_LDPC_PIPE");
    if (e == NULL)
        e = getenv("WL_PHY_CGRA_PIPE");
    return e != NULL && e[0] != '\0' && e[0] != '0';
}

/* 异步双 CB 交错调度（R2）：同一层 L 先对 A(page0)、B(page1) 依次 launch，
 * 再依次 join，使 B 的上传与 A 的阵列计算重叠；各 CB 独立收敛停止。
 * 返回 0 表示成功；任一 HAL 返回非 0 返回 -1，由调用方回退同步路径。 */
static int d42_pair_async(const int32_t *llrA, const int32_t *llrB, int max_iter,
                          uint8_t *cwA, uint8_t *cwB, const int *useA,
                          const int *useB, int *iterA, int *iterB)
{
    int iter, v, L, okA = 0, okB = 0, itA = max_iter, itB = max_iter;

    d42_pair_init(llrA, llrB);
    for (iter = 0; iter < max_iter; iter++) {
        for (L = 0; L < WL_LDPC_CGRA_MB; L++) {
            int aC = !okA && useA != NULL && useA[L] && d42_compact_available(L);
            int bC = !okB && useB != NULL && useB[L] && d42_compact_available(L);

            if (aC && wl_ldpc_layer_launch(L, g_post_pair[0], g_msg_pair[0], 0) != 0)
                return -1;
            if (bC && wl_ldpc_layer_launch(L, g_post_pair[1], g_msg_pair[1], 1) != 0)
                return -1;
            if (aC && wl_ldpc_layer_join(L, g_post_pair[0], g_msg_pair[0]) != 0)
                return -1;
            if (bC && wl_ldpc_layer_join(L, g_post_pair[1], g_msg_pair[1]) != 0)
                return -1;

            /* 非紧凑层（use=0 或超窗）走同步 host 回退，落在两 CB join 之后，
             * 不会打乱已 launch 但未 join 的另一 CB 视图。 */
            if (!okA && !aC) d42_run_layer(0, L, useA);
            if (!okB && !bC) d42_run_layer(1, L, useB);
        }
        if (!okA) {
            for (v = 0; v < WL_LDPC_CGRA_N; v++)
                cwA[v] = (uint8_t)(g_post_pair[0][v] < 0);
            if (wl_ldpc_syndrome_ok(D42_ZC, cwA)) { okA = 1; itA = iter + 1; }
        }
        if (!okB) {
            for (v = 0; v < WL_LDPC_CGRA_N; v++)
                cwB[v] = (uint8_t)(g_post_pair[1][v] < 0);
            if (wl_ldpc_syndrome_ok(D42_ZC, cwB)) { okB = 1; itB = iter + 1; }
        }
        if (okA && okB)
            break;
    }
    if (iterA) *iterA = itA;
    if (iterB) *iterB = itB;
    return 0;
}
#endif /* !WL_LDPC_COMPACT_HOST_REF */

int wl_ldpc_decode_cgra_mixed_pair(const int32_t *llrA, const int32_t *llrB,
                                   int max_iter, uint8_t *cwA, uint8_t *cwB,
                                   const int *useA, const int *useB,
                                   int *iterA, int *iterB)
{
    if (llrA == NULL || llrB == NULL || cwA == NULL || cwB == NULL)
        return -1;
    if (max_iter < 1)
        max_iter = 1;

#ifndef WL_LDPC_COMPACT_HOST_REF
    /* 默认关闭流水：走同步逐层交错（与原始 mixed_pair 逐字等价，保基线）。
     * 仅在显式启用开关时尝试异步交错；HAL 失败回退同步重算。 */
    if (d42_pipe_enabled() &&
        d42_pair_async(llrA, llrB, max_iter, cwA, cwB, useA, useB,
                       iterA, iterB) == 0)
        return 0;
#endif
    d42_pair_sync(llrA, llrB, max_iter, cwA, cwB, useA, useB, iterA, iterB);
    return 0;
}

/* ---- 解码后台化（R3）：submit 发起后立即返回，finish 收敛 --------------- */

static int d42_pending = 0;

/* REF（无 HAL）构建下的纯同步后台桩：submit 仅登记，finish 同步跑。 */
static const int32_t *d42_p_llr = 0;
static int d42_p_iter = 0;
static uint8_t *d42_p_cw = 0;
static const int *d42_p_use = 0;

#ifndef WL_LDPC_COMPACT_HOST_REF
/* 单 CB 后台解码上下文：submit 预发起首层（layered launch，阵列开始后台计算），
 * finish 从当前层继续 join 并推进剩余层/迭代。 */
static int32_t g_post_async[WL_LDPC_CGRA_N];
static int32_t g_msg_async[WL_LDPC_CGRA_E];

typedef struct {
    const int32_t *llr;
    int max_iter;
    uint8_t *cw;
    const int *use;
    int iter;      /* 已完成/正在进行的迭代序号 */
    int layer;     /* 下一待处理层（submit 预发起后指向该层） */
    int launched;  /* 该层已 launch、待 join */
    int ok;        /* 已收敛 */
    int iters;     /* 收敛/结束时的实际迭代数 */
} d42_async_ctx;

static d42_async_ctx g_async;
#endif /* !WL_LDPC_COMPACT_HOST_REF */

int wl_ldpc_decode_async_submit(const int32_t *llr, int max_iter, uint8_t *cw,
                                const int *use_cgra)
{
    if (d42_pending)
        return -1;

#ifndef WL_LDPC_COMPACT_HOST_REF
    {
        int v;
        if (llr == NULL || cw == NULL)
            return -1;
        for (v = 0; v < WL_LDPC_CGRA_N; v++)
            g_post_async[v] = llr[v];
        for (v = 0; v < WL_LDPC_CGRA_E; v++)
            g_msg_async[v] = 0;

        g_async.llr = llr;
        g_async.max_iter = (max_iter < 1) ? 1 : max_iter;
        g_async.cw = cw;
        g_async.use = use_cgra;
        g_async.iter = 0;
        g_async.layer = 0;
        g_async.launched = 0;
        g_async.ok = 0;
        g_async.iters = g_async.max_iter;

        /* 后台推进：预发起 layer0 的 upload+阵列计算后立即返回，不等待完成。 */
        if (use_cgra != NULL && use_cgra[0] && d42_compact_available(0) &&
            wl_ldpc_layer_launch(0, g_post_async, g_msg_async, 0) == 0)
            g_async.launched = 1;

        d42_pending = 1;
        return 0;
    }
#else
    d42_p_llr = llr;
    d42_p_iter = max_iter;
    d42_p_cw = cw;
    d42_p_use = use_cgra;
    d42_pending = 1;
    return 0;
#endif
}

int wl_ldpc_decode_async_finish(void)
{
    if (!d42_pending)
        return -1;
    d42_pending = 0;

#ifndef WL_LDPC_COMPACT_HOST_REF
    {
        int v, L;

        while (g_async.iter < g_async.max_iter && !g_async.ok) {
            for (L = g_async.layer; L < WL_LDPC_CGRA_MB; L++) {
                int elig = g_async.use != NULL && g_async.use[L] &&
                           d42_compact_available(L);
                int rc = 0;

                if (g_async.launched) {
                    rc = wl_ldpc_layer_join(L, g_post_async, g_msg_async);
                    g_async.launched = 0;
                } else if (elig) {
                    rc = wl_ldpc_layer_launch(L, g_post_async, g_msg_async, 0);
                    if (rc == 0)
                        rc = wl_ldpc_layer_join(L, g_post_async, g_msg_async);
                } else {
                    d42_run_one(0, L, g_async.use, g_post_async, g_msg_async);
                }

                if (rc != 0) {
                    /* HAL 失败：回退同步整解，返回其迭代数。 */
                    g_async.launched = 0;
                    g_async.iters = wl_ldpc_decode_cgra_mixed(
                        g_async.llr, g_async.max_iter, g_async.cw, g_async.use);
                    return g_async.iters;
                }
            }
            g_async.layer = 0;

            for (v = 0; v < WL_LDPC_CGRA_N; v++)
                g_async.cw[v] = (uint8_t)(g_post_async[v] < 0);
            if (wl_ldpc_syndrome_ok(D42_ZC, g_async.cw)) {
                g_async.iters = g_async.iter + 1;
                g_async.ok = 1;
                break;
            }
            g_async.iter++;
        }
        if (!g_async.ok)
            g_async.iters = g_async.max_iter;
        return g_async.iters;
    }
#else
    return wl_ldpc_decode_cgra_mixed(d42_p_llr, d42_p_iter, d42_p_cw, d42_p_use);
#endif
}