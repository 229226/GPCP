/* P3.1 接链微基准 v2：_spad 版 demap64 三核 + AGU burst gather/scatter。
 *
 * 三种流程（每槽 120 SC = 8 批 × 16 tile，最后一批 8 tile 为无效填充）：
 *   A 核主序：for k in g0,g1,g2: for b in 0..7: gather(4) → run → scatter(2)
 *   C 核主序+每次强制重装（cgracc_spad_invalidate 每调用一次）——诊断用
 *   B 批主序：for b in 0..7: gather(4) → g0 → g1 → g2 → scatter(6)
 * 每个 flow 结果区布局（32-bit words，每 flow 16 字）：
 *   [0]=total [1]=gather [2]=kern [3]=scatter [4]=sync
 *   [5]=fails [6]=first_idx(flow*1000+b*96+w*16+t) [7]=got [8]=want
 *   [9]=batches(8)
 * 结果区 @0x81E00000：
 *   [0]=MAGIC("DMS2") [1]=EPI [2]=stub_err [3]=stub_sat [4]=passes
 *   [5..20]=flowA [21..36]=flowC [37..52]=flowB
 */
#include <stdint.h>
#include "host_stubs.c"
#include "cgracc_target.h"

extern int cgracc_target_dcache_sync(uintptr_t base);

#define DMSP_BASE 0x81E00000u
#define DMSP_EXIT 0x40010000u
#define DMSP_MAGIC 0x444d5332u   /* "DMS2" */
#define DMSP_EPI   0x444d5332u

#define DM_NB 8
#define DM_NSC 120

static int32_t s_in[DM_NB][64] __attribute__((aligned(8)));
static int32_t s_out[3][DM_NB][96] __attribute__((aligned(8)));
static int32_t s_ref[DM_NB][96];

static uint64_t s_lane_in[4];
static uint64_t s_lane_out[6];

struct dstats {
    uint32_t total, gather, kern, scatter, sync;
    uint32_t fails, first, got, want, passes;
};
static struct dstats stA, stC, stB;

static uint32_t g_pass;

static uint32_t cyc(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

static uint32_t s_rng = 0x2468ace1u;
static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static int32_t ref_d2(int32_t y, int32_t a) { int32_t d = y - a; return d * d; }
static int32_t ref_min2(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t ref_min4(int32_t a, int32_t b, int32_t c, int32_t d)
{ return ref_min2(ref_min2(a, b), ref_min2(c, d)); }
static int32_t ref_llr(int32_t b0, int32_t b1, uint32_t invs)
{
    int64_t diff = (int64_t)b1 - (int64_t)b0;
    int64_t v = (diff * (int64_t)invs +
                 (diff >= 0 ? (1LL << 25) : -(1LL << 25))) >> 26;
    if (v > 4096) v = 4096;
    if (v < -4096) v = -4096;
    return (int32_t)v;
}
static int32_t ref_grp(int32_t y, uint32_t invs, int grp)
{
    int32_t d0 = ref_d2(y, -4424), d1 = ref_d2(y, -3160);
    int32_t d2 = ref_d2(y, -1896), d3 = ref_d2(y, -632);
    int32_t d4 = ref_d2(y, 632), d5 = ref_d2(y, 1896);
    int32_t d6 = ref_d2(y, 3160), d7 = ref_d2(y, 4424);
    if (grp == 0)
        return ref_llr(ref_min4(d0, d1, d2, d3), ref_min4(d4, d5, d6, d7), invs);
    if (grp == 1)
        return ref_llr(ref_min4(d0, d1, d6, d7), ref_min4(d2, d3, d4, d5), invs);
    return ref_llr(ref_min4(d0, d3, d5, d6), ref_min4(d1, d2, d4, d7), invs);
}

static void pack_all(void)
{
    int b, t;
    for (b = 0; b < DM_NB; b++) {
        uint32_t invs = 1u + (rnd() & 0x0FFFFFFFu);
        int32_t i1 = (int32_t)(invs >> 14), i0 = (int32_t)(invs & 16383u);
        for (t = 0; t < 16; t++) {
            int idx = b * 16 + t;
            int32_t yr = 0, yi = 0;
            if (idx < DM_NSC) {
                yr = (int32_t)(rnd() % 32769u) - 16384;
                yi = (int32_t)(rnd() % 32769u) - 16384;
                if (idx == 0) { yr = 16384; yi = -16384; }
                if (idx == 1) { yr = 0; yi = 0; }
            }
            s_in[b][0 * 16 + t] = yr;
            s_in[b][1 * 16 + t] = yi;
            s_in[b][2 * 16 + t] = i1;
            s_in[b][3 * 16 + t] = i0;
            s_ref[b][0 * 16 + t] = ref_grp(yr, invs, 0);
            s_ref[b][1 * 16 + t] = ref_grp(yi, invs, 0);
            s_ref[b][2 * 16 + t] = ref_grp(yr, invs, 1);
            s_ref[b][3 * 16 + t] = ref_grp(yi, invs, 1);
            s_ref[b][4 * 16 + t] = ref_grp(yr, invs, 2);
            s_ref[b][5 * 16 + t] = ref_grp(yi, invs, 2);
        }
    }
}

static void dm_setup(void)
{
    int l;
    for (l = 0; l < 4; l++)
        s_lane_in[l] = ((uint64_t)(uint32_t)l << 48) |
                       (uint64_t)(uint32_t)(l * 16);
    for (l = 0; l < 6; l++)
        s_lane_out[l] = ((uint64_t)(uint32_t)(4 + l) << 48) |
                        (uint64_t)(uint32_t)(l * 16);
    cgracc_target_gather_load(CGRA_TARGET_BASE, 0u, s_lane_in, 4u);
    cgracc_target_gather_load(CGRA_TARGET_BASE, 8u, s_lane_out, 6u);
    cgracc_target_gather_tstep(CGRA_TARGET_BASE, 1u, 0u);
    cgracc_target_gather_dst(CGRA_TARGET_BASE, 128u, 0u);
}

static void agu_go(uint32_t dir, const void *buf, uint32_t lanes,
                   uint32_t lane_base)
{
    volatile uint64_t *ctrl = (volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + 0x0400u);
    uint32_t i;
    cgracc_target_gather_tiles(CGRA_TARGET_BASE, 16u, lanes);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *ctrl = ((uint64_t)(uint32_t)(uintptr_t)buf << 32) | 1u |
            ((dir & 1u) << 1) | (1u << 4) | ((lane_base & 0x3Fu) << 6) |
            (1u << 13);
    for (i = 0; i < 400000u; i++) {
        uint32_t st = *(volatile uint32_t *)(uintptr_t)(CGRA_TARGET_BASE + 0x0400u);
        if ((st & 2u) && !(st & 1u)) return;
    }
    cgracc_stub_err++;
}

static void run_g(int k)
{
    if (k == 0) wl_tslice_demap64_g0_spad();
    else if (k == 1) wl_tslice_demap64_g1_spad();
    else wl_tslice_demap64_g2_spad();
}

/* mode 0: 正常（按核聚集，const/IMEM 只切一次）；mode 1: 每次调用前 invalidate */
static void flow_kern_major(struct dstats *st, int32_t (*out)[96], int inval_each)
{
    int k, b;
    uint32_t tg = 0, tk = 0, ts = 0, sy = 0;
    cgracc_spad_invalidate();
    dm_setup();
    for (k = 0; k < 3; k++) {
        for (b = 0; b < DM_NB; b++) {
            uint32_t t0 = cyc(), t1, t2, t3;
            agu_go(0, s_in[b], 4u, 0u);
            t1 = cyc(); tg += t1 - t0;
            if (inval_each) cgracc_spad_invalidate();
            run_g(k);
            t2 = cyc(); tk += t2 - t1;
            agu_go(1, out[b], 2u, (uint32_t)(8 + 2 * k));
            t3 = cyc(); ts += t3 - t2;
        }
    }
    {
        uint32_t t0 = cyc();
        (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
        sy += cyc() - t0;
    }
    st->gather = tg; st->kern = tk; st->scatter = ts; st->sync = sy;
}

static void flow_batch_major(struct dstats *st, int32_t (*out)[96], int inval_each)
{
    int k, b;
    uint32_t tg = 0, tk = 0, ts = 0, sy = 0;
    cgracc_spad_invalidate();
    dm_setup();
    for (b = 0; b < DM_NB; b++) {
        uint32_t t0 = cyc(), t1;
        agu_go(0, s_in[b], 4u, 0u);
        t1 = cyc(); tg += t1 - t0;
        for (k = 0; k < 3; k++) {
            uint32_t ta = cyc();
            if (inval_each) cgracc_spad_invalidate();
            run_g(k);
            tk += cyc() - ta;
        }
        {
            uint32_t ta = cyc();
            agu_go(1, out[b], 6u, 8u);
            ts += cyc() - ta;
        }
    }
    {
        uint32_t t0 = cyc();
        (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
        sy += cyc() - t0;
    }
    st->gather = tg; st->kern = tk; st->scatter = ts; st->sync = sy;
}

static void verify(struct dstats *st, const int32_t (*o)[96])
{
    int b, t, w;
    for (b = 0; b < DM_NB; b++) {
        for (w = 0; w < 6; w++) {
            for (t = 0; t < 16; t++) {
                int idx = b * 16 + t;
                uint32_t got = (uint32_t)o[b][w * 16 + t];
                uint32_t want = (uint32_t)s_ref[b][w * 16 + t];
                if (idx >= DM_NSC) continue;
                if (got != want) {
                    if (st->fails == 0) {
                        st->first = (uint32_t)(b * 96 + w * 16 + t);
                        st->got = got;
                        st->want = want;
                    }
                    st->fails++;
                } else {
                    st->passes++;
                    g_pass++;
                }
            }
        }
    }
}

static void put_flow(uint32_t *o, const struct dstats *st)
{
    o[0] = st->total;
    o[1] = st->gather;
    o[2] = st->kern;
    o[3] = st->scatter;
    o[4] = st->sync;
    o[5] = st->fails;
    o[6] = st->first;
    o[7] = st->got;
    o[8] = st->want;
    o[9] = st->passes;
}

int main(void)
{
    uint32_t *out = (uint32_t *)DMSP_BASE;
    uint32_t t0;

    pack_all();

    t0 = cyc();
    flow_kern_major(&stA, s_out[0], 0);
    stA.total = cyc() - t0;
    verify(&stA, s_out[0]);

    t0 = cyc();
    flow_kern_major(&stC, s_out[1], 1);
    stC.total = cyc() - t0;
    verify(&stC, s_out[1]);

    t0 = cyc();
    flow_batch_major(&stB, s_out[2], 0);
    stB.total = cyc() - t0;
    verify(&stB, s_out[2]);

    out[0] = DMSP_MAGIC;
    out[1] = DMSP_EPI;
    out[2] = (uint32_t)cgracc_stub_err;
    out[3] = (uint32_t)cgracc_stub_sat;
    out[4] = g_pass;
    put_flow(out + 5, &stA);
    put_flow(out + 15, &stC);
    put_flow(out + 25, &stB);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)DMSP_EXIT = DMSP_EPI;
    return 0;
}
