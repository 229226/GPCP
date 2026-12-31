/* wlbench —— 状态生命周期、时隙调度、PRACH/LTE/WiFi 与 PHY 执行桥
 * 由原 wlbench.c 按职责拆分；纯 C11，无 libc/libm。
 */
#include "wl_internal.h"

/* 跨 slot 软件流水打点（T13）：仅 VP 混合构建中由 gpcp_vp.cpp 提供；纯 C host
 * 参考构建无此符号（弱引用为空），调用被跳过，结果与周期账逐字不变。 */
#if defined(__GNUC__)
extern void gpcp_vp_slot_mark(void) __attribute__((weak));
#endif

#if WL_PHY_Q16
wl_phy_ctx_fx g_fx;
void fx_cfg_from(wl_phy_cfg_fx *o, const wl_phy_cfg *i)
{
    o->enable = i->enable;             o->max_prb = i->max_prb;
    o->target_coded = i->target_coded; o->n_sym = i->n_sym;
    o->ce_mode = i->ce_mode;           o->noise_fig_db = i->noise_fig_db;
    o->ds_ns = i->ds_ns;               o->speed_kmh = i->speed_kmh;
    o->fc_ghz = i->fc_ghz;             o->scs_khz = i->scs_khz;
}
#endif

/* ---------------------------------------------------------------- 多载波（CA）
 * 0 号载波沿用 wl_ue 里的旧字段（ch/cqi_*），1..N-1 用 cc[] 扩展槽，
 * 因此 carrier_count==1 的取值/代码路径与改造前完全相同。
 * 载波频点按 100 MHz 连续聚合间隔上移（38.104 FR1 常见带宽级），只用于
 * 各载波信道/多普勒去相关，不改变单载波工作点。 */
static double wl_ca_fc_ghz(const wl_config *c, int cc)
{
    return c->carrier_ghz + 0.1 * (double)cc;
}

static double wl_ca_doppler_hz(const wl_config *c, int cc)
{
    return c->speed_kmh / 3.6 * (wl_ca_fc_ghz(c, cc) * 1e9) / 3e8;
}

static const wl_channel *wl_ue_ch(const wl_ue *u, int cc)
{
    return cc == 0 ? &u->ch : &u->cc[cc - 1].ch;
}

static const double *wl_ue_cqi(const wl_ue *u, int cc)
{
    return cc == 0 ? u->cqi_gain : u->cc[cc - 1].cqi_gain;
}

/* B3：ULA(λ/2) + DFT 码本正交列。完美 CSI/波束对准 → 阵列增益
 * 10log10(n_tx_ant)；DFT 层间正交 → 不叠加 wl_layer_sinr 的 10log10(rank)
 * 功率分摊。不建模信道估计误差、码本选择与波束管理开销。
 * 默认 rank==1 且单天线不进入，逐字零回归。 */
static void wl_mimo_rank_sinr(const wl_state *s, const double in[4], int rank,
                              double out[4])
{
    int k;
    wl_layer_sinr(s, in, rank, out);
    if (s->cfg.rank == 1 && s->cfg.n_tx_ant == 1) return;
    {
        double adj = 10.0 * wl_log10((double)s->cfg.n_tx_ant);
        if (s->cfg.rank > 1) adj += 10.0 * wl_log10((double)rank);
        if (adj != 0.0)
            for (k = 0; k < 4; k++) out[k] += adj;
    }
}

/* ---------------------------------------------------------------- 初始化 */
void wl_state_init(wl_state *s, const wl_config *c)
{
    int i, k;

    /* 不依赖调用方把状态放在清零段：显式清零，保证栈上/复用状态也可复现。
     * 只清语义可达区：ues[0..n_ue) 之外的槽在 pack/调度中都不读（结果槽按 n_ue
     * 写 0），phy_ctx 落在尾部区间一次清完（不再调只做 ph_zero 的 wl_phy_init）。 */
#ifndef WL_NO_BSS_CLEAR
    /* 仿真镜像用 -DWL_NO_BSS_CLEAR 跳过 start.S 的 .bss 清零（Verilator RAM
     * 初值为 0）；此时 wl_state_init 也不必再把同一段 12MB 清一遍。真机/上板
     * 不定义该宏，显式清零语义保持。 */
    {
        int nu = c->n_ue;
        unsigned char *b = (unsigned char *)s;
        unsigned char *p_ues = (unsigned char *)&s->ues[0];
        unsigned char *p_after = (unsigned char *)&s->n_ue;
        if (nu < 1) nu = 1;
        if (nu > WL_MAX_UE) nu = WL_MAX_UE;
        wl_memzero(b, (uint64_t)(p_ues - b));                 /* cfg/rng/slot */
        wl_memzero(p_ues, (uint64_t)nu * sizeof(s->ues[0]));  /* 仅活跃 UE */
        wl_memzero(p_after, (uint64_t)(sizeof(*s) -
                                       (size_t)(p_after - b))); /* 尾部含 phy_ctx */
    }
#endif
    s->cfg = *c;

    if (s->cfg.slots < 0) s->cfg.slots = 0;
    if (s->cfg.n_ue < 1) s->cfg.n_ue = 1;
    if (s->cfg.n_ue > WL_MAX_UE) s->cfg.n_ue = WL_MAX_UE;
    if (s->cfg.carrier_count < 1) s->cfg.carrier_count = 1;
    if (s->cfg.carrier_count > WL_MAX_CARRIER) s->cfg.carrier_count = WL_MAX_CARRIER;
    if (s->cfg.nr_prb < 1) s->cfg.nr_prb = 1;
    if (s->cfg.nr_prb > WL_MAX_RB) s->cfg.nr_prb = WL_MAX_RB;
    if (s->cfg.nr_re_per_prb < 1) s->cfg.nr_re_per_prb = 1;
    if (s->cfg.coreset_rb < 1) s->cfg.coreset_rb = 1;
    if (s->cfg.coreset_sym < 1) s->cfg.coreset_sym = 1;
    if (s->cfg.rbg_size < 1) s->cfg.rbg_size = 1;
    if (s->cfg.rbg_size > s->cfg.nr_prb) s->cfg.rbg_size = s->cfg.nr_prb;
    if (s->cfg.max_layers < 1) s->cfg.max_layers = 1;
    if (s->cfg.max_layers > 2) s->cfg.max_layers = 2;
    if (s->cfg.n_tx_ant < 1) s->cfg.n_tx_ant = 1;
    if (s->cfg.n_tx_ant > WL_MAX_ANT) s->cfg.n_tx_ant = WL_MAX_ANT;
    if (s->cfg.n_rx_ant < 1) s->cfg.n_rx_ant = 1;
    if (s->cfg.n_rx_ant > WL_MAX_ANT) s->cfg.n_rx_ant = WL_MAX_ANT;
    {
        int max_rank = s->cfg.n_tx_ant < s->cfg.n_rx_ant ?
                       s->cfg.n_tx_ant : s->cfg.n_rx_ant;
        if (s->cfg.rank < 1) s->cfg.rank = 1;
        if (s->cfg.rank > max_rank) s->cfg.rank = max_rank;
    }
    if (s->cfg.lte_prb < 1) s->cfg.lte_prb = 1;
    if (s->cfg.lte_prb > WL_MAX_RB) s->cfg.lte_prb = WL_MAX_RB;
    if (s->cfg.lte_re_per_prb < 1) s->cfg.lte_re_per_prb = 1;
    if (s->cfg.wifi_sta < 0) s->cfg.wifi_sta = 0;
    if (s->cfg.wifi_sta > WL_MAX_WIFI) s->cfg.wifi_sta = WL_MAX_WIFI;
    if (s->cfg.cqi_delay_slots < 1) s->cfg.cqi_delay_slots = 1;
    if (s->cfg.cqi_delay_slots > WL_CQI_DEPTH) s->cfg.cqi_delay_slots = WL_CQI_DEPTH;
    if (s->cfg.coherence_slots < 1) s->cfg.coherence_slots = 1;
    if (s->cfg.slot_ms <= 0.0) s->cfg.slot_ms = 1.0;
    if (s->cfg.delay_spread_ns <= 0.0) s->cfg.delay_spread_ns = 1.0;
    if (s->cfg.ul_harq_rt_slots < 0) s->cfg.ul_harq_rt_slots = 0;

    wl_link_init();
    wl_rng_seed(&s->rng, (uint64_t)s->cfg.seed);

    s->n_ue = s->cfg.n_ue;
    s->cce_cap = s->cfg.coreset_rb * s->cfg.coreset_sym / 6;
    if (s->cce_cap < 1) s->cce_cap = 1;

    for (i = 0; i < s->n_ue; i++) {
        wl_ue *u = &s->ues[i];
        double frac = (double)i / (double)(s->n_ue > 1 ? s->n_ue - 1 : 1);

        /* u 已随整个 s 在 wl_state_init 开头清零 */
        u->uid = i;
        u->rnti = 0x4601 + i;
        u->snr_db = 22.0 - 28.0 * frac + wl_rng_uniform(&s->rng, -1.5, 1.5);
        u->avg_rate = 1.0;
        u->connected = 1;
        u->ra_try_slot = -1;
        u->dl_head_slot = -1;
        for (k = 0; k < WL_DL_HARQ; k++) u->harq[k].pending_at = -1;
        for (k = 0; k < WL_UL_HARQ; k++) {
            u->ul_harq[k].pending_at = -1;
            u->ul_harq[k].first_slot = -1;
        }
        wl_ch_init(&u->ch, &s->rng, s->cfg.nr_prb, u->snr_db, 15e3 * 12.0,
                   s->cfg.delay_spread_ns, wl_doppler_hz(s), s->cfg.slot_ms * 1e-3,
                   s->cfg.channel_model);

        /* 仅在非默认 profile 下消耗 RNG，保证 FULL_BUFFER 的随机序列不变。 */
        if (s->cfg.traffic_profile == WL_TRAFFIC_MIX) {
            double pick = wl_rng_uniform(&s->rng, 0.0, 100.0);
            if (pick < (double)s->cfg.mix_embb_pct) {
                u->traffic_class = 0;       /* eMBB */
            } else if (pick < (double)(s->cfg.mix_embb_pct + s->cfg.mix_urllc_pct)) {
                u->traffic_class = 1;       /* URLLC */
            } else {
                u->traffic_class = 2;       /* mMTC */
            }
        } else if (s->cfg.traffic_profile == WL_TRAFFIC_ON_OFF) {
            u->onoff_state = wl_rng_random(&s->rng) < 0.5 ? 1 : 0;
            u->onoff_remaining = u->onoff_state ? s->cfg.onoff_on_slots
                                                : s->cfg.onoff_off_slots;
            if (u->onoff_remaining < 1) u->onoff_remaining = 1;
        }
    }

    /* 额外载波：独立信道（独立 RNG 派生），不消耗主 RNG，
     * 保证 carrier_count==1 时主随机序列与旧版逐值一致。 */
    if (s->cfg.carrier_count > 1) {
        int cc;
        for (i = 0; i < s->n_ue; i++) {
            wl_ue *u = &s->ues[i];
            for (cc = 1; cc < s->cfg.carrier_count; cc++) {
                wl_rng cr;
                wl_rng_seed(&cr, (uint64_t)(uint32_t)s->cfg.seed * 0x9E3779B1u +
                                (uint64_t)(uint32_t)cc * 0x85EBCA6Bu +
                                (uint64_t)(uint32_t)i * 0xC2B2AE35u);
                wl_ch_init(&u->cc[cc - 1].ch, &cr, s->cfg.nr_prb, u->snr_db,
                           15e3 * 12.0, s->cfg.delay_spread_ns,
                           wl_ca_doppler_hz(&s->cfg, cc),
                           s->cfg.slot_ms * 1e-3, s->cfg.channel_model);
            }
        }
    }

    s->n_wifi = s->cfg.wifi_sta;
    for (i = 0; i < s->n_wifi; i++) {
        s->wifi[i].sid = i;
        s->wifi[i].snr_db = wl_rng_uniform(&s->rng, 2.0, 20.0);
        s->wifi[i].backoff = 0;
        s->wifi[i].tx_bits = 0;
        s->wifi[i].attempts = 0;
        s->wifi[i].collisions = 0;
    }

    /* 物理层：信道参数跟随全局配置 */
    s->cfg.phy.ds_ns = s->cfg.delay_spread_ns;
    s->cfg.phy.speed_kmh = s->cfg.speed_kmh;
    s->cfg.phy.fc_ghz = s->cfg.carrier_ghz;
    if (s->cfg.phy.max_prb < 1) s->cfg.phy.max_prb = 1;
    if (s->cfg.phy.max_prb > WL_PHY_MAX_PRB) s->cfg.phy.max_prb = WL_PHY_MAX_PRB;
    if (s->cfg.phy.target_coded < 128) s->cfg.phy.target_coded = 128;
    if (s->cfg.phy.scs_khz <= 0.0) s->cfg.phy.scs_khz = 15.0;
    #if WL_PHY_Q16
    {
        wl_phy_cfg_fx fx;
        fx_cfg_from(&fx, &s->cfg.phy);
        wl_phy_init_fx(&g_fx, &fx);
    }
#else
    /* phy_ctx 已在 wl_state_init 的清零区间内（wl_phy_init 仅做 ph_zero），
     * 不再重复清零。 */
#endif
    s->phy_enabled = s->cfg.phy.enable ? 1 : 0;
    s->q16_enabled = WL_PHY_Q16 ? 1 : 0;
    s->heavy_enabled = 0;
}

/* ---------------------------------------------------------------- 广播 */
void wl_broadcast(wl_state *s)
{
    if ((s->slot % 20) == 0) {
        s->kpi.nr_ssb++;
    }
    if ((s->slot % 20) == 2) {
        s->kpi.nr_sib1++;
        (void)wl_take_cce(s, 4);
    }
}

/* ---------------------------------------------------------------- 分项 trace
 * 记录 wl_schedule_dl 的 PHY 调用，供 MAC oracle 回放和 RX 回放。
 * 单线程 benchmark，用文件级静态 trace；不依赖外部文件。
 */
wl_bench_job g_bench_jobs[WL_BENCH_MAX_JOBS];
int g_bench_njobs;
int g_bench_job_idx;
int g_bench_mode;              /* 0 = 正常，1 = 记录，2 = oracle */
wl_stim g_bench_stim;

int wl_phy_exec(wl_state *s, const wl_phy_cfg *c, double snr_db,
                       int qm, double rate, uint64_t seed,
                       int uid, int is_retx)
{
#if WL_PHY_Q16
    /* 定点版没有 record/replay 分离；只支持完整链路（g_bench_mode == 0）。 */
    (void)s; (void)uid; (void)is_retx;
    if (g_bench_mode != 0) return 0;
    {
        wl_phy_cfg_fx fx;
        fx_cfg_from(&fx, c);
        return wl_q16_link(&g_fx, &fx, snr_db, qm, rate, seed);
    }
#else
    if (g_bench_mode == 1) {
        int ok = wl_phy_link(&s->phy_ctx, c, snr_db, qm, rate, seed);
        if (g_bench_njobs < WL_BENCH_MAX_JOBS) {
            wl_bench_job *j = &g_bench_jobs[g_bench_njobs++];
            j->slot = s->slot;
            j->uid = uid;
            j->is_retx = is_retx;
            j->qm = qm;
            j->snr_db = snr_db;
            j->rate = rate;
            j->seed = seed;
            j->ok = ok;
        }
        return ok;
    }
    if (g_bench_mode == 2) {
        if (g_bench_job_idx >= g_bench_njobs) return 0;
        return g_bench_jobs[g_bench_job_idx++].ok;
    }
    return wl_phy_link(&s->phy_ctx, c, snr_db, qm, rate, seed);
#endif
}

/* QoS 调度权重：qos_profile<=0 时恒为 1（保持旧调度）。
 * 按 MIX 的 traffic_class 加权 URLLC > eMBB > mMTC；非 MIX 时 class 全 0，
 * 全部按 eMBB，权重相等 → 调度退化为旧行为。 */
static int wl_qos_weight(const wl_config *cfg, const wl_ue *u)
{
    if (cfg->qos_profile <= 0) return 1;
    if (u->traffic_class == 1) return cfg->qos_w_urllc;
    if (u->traffic_class == 2) return cfg->qos_w_mmtc;
    return cfg->qos_w_embb;
}

/* ---------------------------------------------------------------- NR DL */
void wl_schedule_dl(wl_state *s, double penalty, int cc)
{
    const wl_config *cfg = &s->cfg;
    /* 前传 eCPRI 开销（split 7-2x 频域 IQ 统计近似）：每 slot 每载波估算
     * PRB*12*2(IQ)*quant_bits*layers 比特，按 32bit≈1 op 折算计入 phy_fft_ops
     * （复用现有 KPI、不改结果布局；不做真实报文/分段建模）。 */
    if (cfg->fronthaul > 0) {
        int layers = cfg->rank > 1 ? cfg->rank : 1;
        int64_t fh_bits = (int64_t)cfg->nr_prb * 12 * 2 *
                           (int64_t)cfg->fh_quant_bits * layers;
        s->phy_ctx.st.fft_ops += fh_bits / 32;
    }
    /* v5 per-cell：按 A3(固定比)+B2(邻区) 合计的相对噪声干扰功率累加，
     * 每 slot 每载波一次；pack 输出均值 milli 与注入次数。 */
    {
        double nbr = cfg->phy.interference_ratio_lin;
        if (cfg->n_cells > 1)
            nbr += (double)cfg->n_cells * cfg->neighbor_load_pct * 0.01 *
                   wl_pow10(-cfg->cell_isolation_db / 10.0);
        s->nbr_power_acc += nbr;
        s->nbr_count++;
    }
    wl_ue *active[WL_MAX_UE];
    wl_ue *order[WL_MAX_UE];
    int n_active = 0, on = 0;
    int alloc_n[WL_MAX_UE];
    uint8_t alloc_rbg[WL_MAX_UE][WL_MAX_RBG];
    int n_rb = cfg->nr_prb;
    int n_rbg = (n_rb + cfg->rbg_size - 1) / cfg->rbg_size;
    int cap, i, g, k, a, b;

    for (i = 0; i < WL_MAX_UE; i++) alloc_n[i] = 0;
    if (n_rbg > WL_MAX_RBG) n_rbg = WL_MAX_RBG;

    for (i = 0; i < s->n_ue; i++) {
        wl_ue *u = &s->ues[i];
        if (u->connected && (u->dl_queue > 0.0 || wl_ue_dl_due(u, s->slot)))
            active[n_active++] = u;
    }
    if (n_active == 0) return;

    cap = n_rbg / (n_active < 6 ? n_active : 6);
    if (cap < 2) cap = 2;

    for (g = 0; g < n_rbg; g++) {
        int lo = g * cfg->rbg_size;
        int hi = lo + cfg->rbg_size < n_rb ? lo + cfg->rbg_size : n_rb;
        int rbs[WL_MAX_RB];
        int n = 0;
        double best = -1.0;
        wl_ue *bu = 0;

        for (k = lo; k < hi; k++) rbs[n++] = k;
        for (i = 0; i < n_active; i++) {
            wl_ue *u = active[i];
            double eff[4], inst, m;
            const wl_mcs *mcs;
            if (alloc_n[u->uid] >= cap) continue;
            wl_eff_sinr(s, wl_ue_ch(u, cc), rbs, n, penalty, 0.0,
                        wl_ue_cqi(u, cc), eff);
            mcs = wl_pick_mcs_eff(g_nr_table, WL_NR_MCS, eff);
            inst = (double)n * (double)cfg->nr_re_per_prb *
                   (double)mcs->qm * (double)mcs->rate / 1024.0;
            m = inst / (u->avg_rate > 1.0 ? u->avg_rate : 1.0);
            /* QoS：业务类加权（URLLC > eMBB > mMTC）；qos=0 不执行 → 逐位零回归。 */
            if (cfg->qos_profile > 0)
                m *= (double)wl_qos_weight(cfg, u);
            if (m > best) {
                best = m;
                bu = u;
            }
        }
        if (!bu) break;
        alloc_rbg[bu->uid][alloc_n[bu->uid]++] = (uint8_t)g;
    }

    for (i = 0; i < n_active; i++)
        if (alloc_n[active[i]->uid] > 0) order[on++] = active[i];

    for (a = 1; a < on; a++) {
        wl_ue *key = order[a];
        int ka = wl_ue_dl_due(key, s->slot) ? 0 : 1;
        int kn = -alloc_n[key->uid];
        b = a - 1;
        while (b >= 0) {
            int kb = wl_ue_dl_due(order[b], s->slot) ? 0 : 1;
            int knb = -alloc_n[order[b]->uid];
            if (kb < ka || (kb == ka && knb <= kn)) break;
            order[b + 1] = order[b];
            b--;
        }
        order[b + 1] = key;
    }

    for (a = 0; a < on; a++) {
        wl_ue *u = order[a];
        wl_harq *proc = 0;
        wl_harq *p;
        int is_retx;
        int rbs[WL_MAX_RB];
        int n_rbs = 0;
        int rank, tbs, flat_tbs;
        double eff[4], eff_true[4], est[4];
        double flat_eff[4], flat_est[4];
        const wl_mcs *mcs;
        const wl_mcs *flat_mcs;
        double tbs_f, flat_f, q, bler_layer, bler;
        int flat_rank, ok;

        for (k = 0; k < WL_DL_HARQ; k++) {
            if (u->harq[k].pending_at >= 0 && u->harq[k].pending_at <= s->slot) {
                proc = &u->harq[k];
                break;
            }
        }
        is_retx = proc != 0;
        if (!is_retx && u->dl_queue <= 0.0) continue;

        for (k = 0; k < alloc_n[u->uid]; k++) {
            int gg = alloc_rbg[u->uid][k];
            int lo = gg * cfg->rbg_size;
            int hi = lo + cfg->rbg_size < n_rb ? lo + cfg->rbg_size : n_rb;
            int x;
            for (x = lo; x < hi; x++) rbs[n_rbs++] = x;
        }
        if (n_rbs <= 0) continue;

        wl_eff_sinr(s, wl_ue_ch(u, cc), rbs, n_rbs, penalty,
                    is_retx ? proc->combining_db : 0.0, wl_ue_cqi(u, cc), eff);
        wl_eff_sinr(s, wl_ue_ch(u, cc), rbs, n_rbs, penalty,
                    is_retx ? proc->combining_db : 0.0, 0, eff_true);

        if (!wl_take_cce(s, wl_cce_level(eff[0]))) continue;
        s->rbg_alloc_sum += alloc_n[u->uid];

        wl_amc_eff(s, u, eff, est);
        /* rank>1 = B3 固定层数；rank==1 保持旧秩自适应（逐字不变）。 */
        rank = is_retx ? proc->rank :
               (cfg->rank > 1 ? cfg->rank : wl_pick_rank(s, est));
        wl_mimo_rank_sinr(s, est, rank, est);
        mcs = wl_pick_mcs_eff(g_nr_table, WL_NR_MCS, est);
        tbs_f = (double)rank * (double)n_rbs * (double)cfg->nr_re_per_prb *
                (double)mcs->qm * (double)mcs->rate / 1024.0;
        tbs = ((int)tbs_f) & ~7;

        {
            int all[WL_MAX_RB];
            int aa;
            for (aa = 0; aa < n_rb; aa++) all[aa] = aa;
            wl_eff_sinr(s, wl_ue_ch(u, cc), all, n_rb, penalty,
                        is_retx ? proc->combining_db : 0.0, wl_ue_cqi(u, cc), flat_eff);
            wl_amc_eff(s, u, flat_eff, flat_est);
            flat_rank = is_retx ? rank :
                        (cfg->rank > 1 ? cfg->rank : wl_pick_rank(s, flat_est));
            wl_mimo_rank_sinr(s, flat_est, flat_rank, flat_est);
            flat_mcs = wl_pick_mcs_eff(g_nr_table, WL_NR_MCS, flat_est);
            flat_f = (double)flat_rank * (double)n_rbs * (double)cfg->nr_re_per_prb *
                     (double)flat_mcs->qm * (double)flat_mcs->rate / 1024.0;
            flat_tbs = ((int)flat_f) & ~7;
        }

        q = u->dl_queue > 0.0 ? u->dl_queue : 0.0;
        if (is_retx) {
            tbs = proc->tbs;
            flat_tbs = proc->tbs;
        } else {
            double tbs_full = (double)tbs;
            double flat_full = (double)flat_tbs;
            tbs = ((int)((double)tbs < q ? (double)tbs : q)) & ~7;
            flat_tbs = ((int)((double)flat_tbs < q ? (double)flat_tbs : q)) & ~7;
            if (tbs <= 0) {
                int m = (int)q;
                if (m > 8) m = 8;
                tbs = m;
                flat_tbs = m;
            }
            if (u->dl_head_slot < 0) u->dl_head_slot = s->slot;
            {
                double lat = (double)(s->slot - u->dl_head_slot);
                /* PDCP/RLC 排队时延近似：队列积压 / 有效速率，计入端到端时延。 */
                if (cfg->rlc_arq > 0 && cfg->pdcp_queue > 0.0) {
                    double rate = u->avg_rate > 1.0 ? u->avg_rate : 1.0;
                    double tq = u->dl_queue / rate;
                    if (tq < 0.0) tq = 0.0;
                    if (tq > 500.0) tq = 500.0;
                    lat += cfg->pdcp_queue * tq;
                }
                /* 前传时延：按 slot_ms 折算为 slot 数叠加到端到端时延。 */
                if (cfg->fronthaul > 0 && cfg->fh_rtt_ms > 0.0) {
                    double sl = cfg->slot_ms > 0.0 ? cfg->slot_ms : 1.0;
                    lat += cfg->fh_rtt_ms / sl;
                }
                wl_lat_add(&u->dl_lat_n, &u->dl_lat_sum, &u->dl_lat_max, lat);
            }
            s->fs_bits += tbs_full;
            s->flat_bits += flat_full;
        }

        s->kpi.nr_pdcch++;
        s->kpi.nr_dl_tb++;
        if (is_retx) {
            s->kpi.nr_dl_retx++;
            u->dl_retx++;
        } else {
            s->kpi.nr_dl_tb_first++;
            s->kpi.nr_layers_sum += rank;
            if (rank == 2) s->kpi.nr_rank2++;
        }
        s->nr_tb_cnt++;

        {
            double lyr[4];
            wl_mimo_rank_sinr(s, eff_true, rank, lyr);
            bler_layer = wl_bler_req(lyr[wl_qm_index(mcs->qm)] - cfg->mismatch_db,
                                     mcs->req);
            bler = 1.0 - wl_pow_int(1.0 - bler_layer, rank);
            s->nr_bler_sum += bler;
            if (cfg->phy.enable) {
                /* 真实链路：同一 SNR 下跑一遍 OFDM + FEC，ACK/NACK 由 CRC 决定 */
                uint64_t pseed = (uint64_t)(uint32_t)cfg->seed * 1000003ULL +
                                 (uint64_t)(uint32_t)s->slot * 131ULL +
                                 (uint64_t)(uint32_t)u->uid * 17ULL +
                                 (uint64_t)(uint32_t)cc * 1013ULL +
                                 (is_retx ? 7ULL : 0ULL);
                wl_phy_cfg pcfg = cfg->phy;
                pcfg.fc_ghz = wl_ca_fc_ghz(cfg, cc);
                /* 逐 slot 邻区负载起伏需要当前时隙号（PHY 不再从外部偷取）。 */
                pcfg.slot = s->slot;
                if (cfg->rank > 1) {
                    /* B3 最小可行 MIMO：层映射 = 每层独立跑一条真实链路。
                     * 预编码简化为单位/正交（不做 38.214 码本搜索），层间仅靠
                     * 独立种子去相关；层 SINR 已按简化正交口径补偿。
                     * TB 的 ACK 要求所有层 CRC 通过（KPI 仍聚合到现有字段）。
                     * 变体块核路径（WL_CGRA_LEAF）同样经 wl_phy_exec 复用。 */
                    int l;
                    ok = 1;
                    for (l = 0; l < rank; l++) {
                        int lok = wl_phy_exec(s, &pcfg,
                                              lyr[wl_qm_index(mcs->qm)],
                                              mcs->qm, (double)mcs->rate / 1024.0,
                                              pseed + (uint64_t)(uint32_t)l * 1009ULL,
                                              u->uid, is_retx);
                        if (!lok) ok = 0;
                    }
                } else {
                    ok = wl_phy_exec(s, &pcfg,
                                     lyr[wl_qm_index(mcs->qm)],
                                     mcs->qm, (double)mcs->rate / 1024.0, pseed,
                                     u->uid, is_retx);
                }
            } else {
                ok = wl_rng_random(&s->rng) > bler;
            }
            if (!is_retx) wl_olla_update(s, u, ok);
        }

        if (ok) {
            uint64_t eff_bits = (uint64_t)tbs;
            /* RLC AM 分段/头开销近似：有效吞吐按约 1/8 折扣，不影响队列消耗。 */
            if (cfg->rlc_arq > 0) eff_bits -= eff_bits / 8u;
            u->dl_bits += eff_bits;
            u->dl_tbs++;
            s->kpi.nr_dl_bits += eff_bits;
            /* v5 per-carrier / per-layer 细分：按载波与层均摊，总和精确等于 DL bits。 */
            if (cc >= 0 && cc < WL_MAX_CARRIER) s->cc_bits[cc] += eff_bits;
            {
                int lr = cfg->rank > 1 ? cfg->rank : 1;
                int l;
                if (lr > WL_MAX_LAYER) lr = WL_MAX_LAYER;
                uint64_t base = eff_bits / (uint64_t)lr;
                for (l = 0; l + 1 < lr; l++) s->layer_bits[l] += base;
                s->layer_bits[lr - 1] += eff_bits - base * (uint64_t)(lr - 1);
            }
            u->avg_rate = 0.9 * u->avg_rate + 0.1 * (double)tbs;
            if (!is_retx) {
                u->dl_queue -= (double)tbs;
                if (u->dl_queue < 0.0) u->dl_queue = 0.0;
                if (u->dl_queue <= 0.0) u->dl_head_slot = -1;
            }
            if (proc) {
                proc->pending_at = -1;
                proc->rv = 0;
                proc->combining_db = 0.0;
                proc->attempts = 0;
            }
        } else {
            s->kpi.nr_dl_nack++;
            u->dl_nack++;
            if (!is_retx) s->kpi.nr_dl_nack_first++;
            p = proc;
            if (!p) {
                p = &u->harq[0];
                for (k = 0; k < WL_DL_HARQ; k++) {
                    if (u->harq[k].pending_at < 0) {
                        p = &u->harq[k];
                        break;
                    }
                }
            }
            p->tbs = tbs;
            if (!is_retx) p->rank = rank;
            p->attempts++;
            p->rv = (p->rv + 2) % 4;
            p->combining_db = 3.0 * (double)p->attempts < 9.0 ?
                              3.0 * (double)p->attempts : 9.0;
            p->pending_at = s->slot + 3;
            /* RLC AM 重传近似：按确定性哈希决定该 NACK 是否触发一次 AM 重传。
             * 触发时多计一次重传并延长一个 AM RTT（时延上升、有效吞吐略降）。 */
            if (cfg->rlc_arq > 0) {
                uint32_t hh = (uint32_t)cfg->seed * 2654435761u +
                              (uint32_t)s->slot * 40503u +
                              (uint32_t)u->uid * 2246822519u + 0x9E3779B9u;
                if (hh & 1u) {
                    /* AM 重传占用一次额外传输机会：tb/retx 成对 +1，保持
                     * `nr_dl_tb = first + retx` 的契约计数关系（不扩布局）。 */
                    s->kpi.nr_dl_tb++;
                    s->kpi.nr_dl_retx++;
                    u->dl_retx++;
                    p->pending_at = s->slot + 7;
                }
            }
        }
    }
}

/* ---------------------------------------------------------------- NR UL */
void wl_schedule_ul(wl_state *s, double penalty, int cc)
{
    const wl_config *cfg = &s->cfg;
    wl_ue *due[WL_MAX_UE];
    wl_ue *nw[WL_MAX_UE];
    wl_ue *order[WL_MAX_UE];
    int nd = 0, nn = 0, no = 0;
    int i, j, k;
    int start, n, prb;

    for (i = 0; i < s->n_ue; i++) {
        wl_ue *u = &s->ues[i];
        int has_due = 0, has_free = 0;
        if (!u->connected) continue;
        for (k = 0; k < WL_UL_HARQ; k++) {
            if (u->ul_harq[k].pending_at >= 0 && u->ul_harq[k].pending_at <= s->slot)
                has_due = 1;
            if (u->ul_harq[k].pending_at < 0) has_free = 1;
        }
        if (has_due) due[nd++] = u;
        else if (u->ul_queue > 0.0 && has_free) nw[nn++] = u;
    }
    for (i = 0; i < nd; i++) order[no++] = due[i];
    for (i = 0; i < nn; i++) order[no++] = nw[i];
    if (no == 0) return;

    start = s->ul_rr % s->n_ue;
    for (i = 1; i < no; i++) {
        wl_ue *key = order[i];
        int kk = (key->uid - start + s->n_ue) % s->n_ue;
        int kq = wl_qos_weight(cfg, key);
        j = i - 1;
        while (j >= 0) {
            int jk = (order[j]->uid - start + s->n_ue) % s->n_ue;
            int jq = wl_qos_weight(cfg, order[j]);
            /* 高 QoS 权重优先；同权重保持原 RR 顺序（qos=0 时退化为纯 RR）。 */
            if (jq < kq || (jq == kq && jk <= kk)) break;
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = key;
    }
    s->ul_rr++;

    n = no < cfg->nr_prb / 16 ? no : cfg->nr_prb / 16;
    if (n < 1) n = 1;
    prb = cfg->nr_prb / (n > 0 ? n : 1);
    if (prb < 1) prb = 1;

    for (i = 0; i < n && i < no; i++) {
        wl_ue *u = order[i];
        int rbs[WL_MAX_RB];
        wl_harq *proc = 0;
        int is_retx;
        int tbs, a;
        double extra, eff[4], meas, bler;
        int ok;

        for (a = 0; a < prb; a++) rbs[a] = (i * prb + a) % cfg->nr_prb;
        for (k = 0; k < WL_UL_HARQ; k++) {
            if (u->ul_harq[k].pending_at >= 0 && u->ul_harq[k].pending_at <= s->slot) {
                proc = &u->ul_harq[k];
                break;
            }
        }
        is_retx = proc != 0;
        if (!is_retx) {
            for (k = 0; k < WL_UL_HARQ; k++) {
                if (u->ul_harq[k].pending_at < 0) {
                    proc = &u->ul_harq[k];
                    break;
                }
            }
        }
        if (!proc) continue;

        extra = u->ul_power_db - cfg->ul_loss_db +
                (is_retx ? proc->combining_db : 0.0);
        wl_eff_sinr(s, wl_ue_ch(u, cc), rbs, prb, penalty, extra, 0, eff);
        {
            double vals[WL_MAX_RB];
            for (a = 0; a < prb; a++)
                vals[a] = wl_ch_sinr_rb(wl_ue_ch(u, cc), rbs[a], penalty) + extra;
            meas = wl_lin_db(vals, prb);
        }
        if (is_retx) {
            tbs = proc->tbs;
        } else {
            const wl_mcs *mcs = wl_pick_mcs_eff(g_nr_table, WL_NR_MCS, eff);
            double tf = (double)prb * (double)cfg->nr_re_per_prb *
                        (double)mcs->qm * (double)mcs->rate / 1024.0;
            double q = u->ul_queue < tf ? u->ul_queue : tf;
            tbs = ((int)q) & ~7;
            if (tbs <= 0) continue;
            proc->req_db = mcs->req;
            proc->qm = mcs->qm;
        }
        if (!wl_take_cce(s, wl_cce_level(eff[0]))) continue;
        s->kpi.nr_pdcch++;

        if (cfg->ul_pc) {
            double err = cfg->ul_target_sinr_db - meas;
            double step = err > 0.0 ? cfg->ul_pc_step_db : -cfg->ul_pc_step_db;
            u->ul_power_db += step;
            if (u->ul_power_db > cfg->ul_pc_max_db) u->ul_power_db = cfg->ul_pc_max_db;
            if (u->ul_power_db < -cfg->ul_pc_max_db) u->ul_power_db = -cfg->ul_pc_max_db;
        }

        s->kpi.nr_ul_tb++;
        if (is_retx) {
            s->kpi.nr_ul_retx++;
            u->ul_retx++;
        } else {
            proc->tbs = tbs;
            proc->attempts = 0;
            proc->rv = 0;
            proc->combining_db = 0.0;
            proc->first_slot = s->slot;
            s->kpi.nr_ul_tb_first++;
            u->ul_sinr_sum += meas;
            u->ul_sinr_cnt++;
        }
        bler = wl_bler_req(eff[wl_qm_index(proc->qm)], proc->req_db);
        s->ul_bler_sum += bler;
        ok = wl_rng_random(&s->rng) > bler;
        if (ok) {
            u->ul_queue -= (double)proc->tbs;
            if (u->ul_queue < 0.0) u->ul_queue = 0.0;
            u->ul_bits += (uint64_t)proc->tbs;
            s->kpi.nr_ul_bits += (uint64_t)proc->tbs;
            if (proc->first_slot >= 0)
                wl_lat_add(&u->ul_lat_n, &u->ul_lat_sum, &u->ul_lat_max,
                           (double)(s->slot - proc->first_slot));
            proc->pending_at = -1;
            proc->rv = 0;
            proc->combining_db = 0.0;
            proc->attempts = 0;
            proc->first_slot = -1;
        } else {
            s->kpi.nr_ul_nack++;
            u->ul_nack++;
            if (!is_retx) s->kpi.nr_ul_nack_first++;
            proc->attempts++;
            proc->rv = (proc->rv + 2) % 4;
            proc->combining_db = 3.0 * (double)proc->attempts < 9.0 ?
                                 3.0 * (double)proc->attempts : 9.0;
            if (proc->attempts >= 4) {
                s->kpi.nr_ul_drop++;
                u->ul_queue -= (double)proc->tbs;
                if (u->ul_queue < 0.0) u->ul_queue = 0.0;
                proc->pending_at = -1;
                proc->attempts = 0;
                proc->combining_db = 0.0;
                proc->rv = 0;
                proc->first_slot = -1;
            } else {
                proc->pending_at = s->slot + cfg->ul_harq_rt_slots;
            }
        }
    }
}

/* ---------------------------------------------------------------- PRACH */
void wl_prach(wl_state *s)
{
    wl_ue *cand[WL_MAX_UE];
    int nc = 0, i, k;

    if ((s->slot % 10) != 0) return;

    for (i = 0; i < s->n_ue; i++) {
        wl_ue *u = &s->ues[i];
        if (u->ra_stage == 1 && s->slot - u->ra_try_slot >= 4) {
            u->ra_stage = 0;
            u->connected = 1;
        }
    }
    for (i = 0; i < s->n_ue; i++)
        if (!s->ues[i].connected && s->ues[i].ra_stage == 0) cand[nc++] = &s->ues[i];

    if (nc == 0 && s->slot > 0 && (s->slot % 100) == 0 && s->n_ue > 0) {
        wl_ue *u = &s->ues[wl_rng_randrange(&s->rng, s->n_ue)];
        u->connected = 0;
        u->ra_stage = 0;
        cand[nc++] = u;
    }
    if (nc == 0) return;

    s->kpi.nr_prach++;

    {
        int pre[WL_MAX_UE], used[WL_MAX_UE], cnt[WL_MAX_UE];
        int nu = 0;
        for (i = 0; i < nc; i++) {
            int p = wl_rng_randrange(&s->rng, 64);
            int f = 0;
            for (k = 0; k < nu; k++) {
                if (used[k] == p) {
                    cnt[k]++;
                    f = 1;
                    break;
                }
            }
            if (!f) {
                used[nu] = p;
                cnt[nu] = 1;
                nu++;
            }
            pre[i] = p;
        }
        for (i = 0; i < nc; i++) {
            int idx = -1;
            for (k = 0; k < nu; k++) {
                if (used[k] == pre[i]) {
                    idx = k;
                    break;
                }
            }
            if (idx < 0 || cnt[idx] > 1) {
                s->kpi.nr_ra_fail++;
                continue;
            }
            if (wl_rng_random(&s->rng) < wl_bler_of(cand[i]->snr_db, 2, 120)) {
                s->kpi.nr_ra_fail++;
                continue;
            }
            cand[i]->ra_stage = 1;
            cand[i]->ra_try_slot = s->slot;
            s->kpi.nr_ra_ok++;
        }
    }
}

/* ---------------------------------------------------------------- LTE */
void wl_lte_tick(wl_state *s)
{
    const wl_config *cfg = &s->cfg;
    wl_ue *active[WL_MAX_UE];
    int n = 0, i, step, prb, subset_n;
    if (!cfg->scenario_mixed) return;

    for (i = 0; i < s->n_ue; i++)
        if (s->ues[i].connected) active[n++] = &s->ues[i];
    if (n == 0) return;

    subset_n = (n + 1) / 2;
    if (subset_n > cfg->lte_prb / 10) subset_n = cfg->lte_prb / 10;
    if (subset_n < 1) subset_n = 1;
    prb = cfg->lte_prb / subset_n;
    if (prb < 1) prb = 1;

    for (i = 0, step = 0; i < subset_n; i++, step += 2) {
        wl_ue *u = active[step < n ? step : n - 1];
        int all[WL_MAX_RB], a, tbs;
        double eff[4], tf, bler;
        const wl_mcs *mcs;

        for (a = 0; a < cfg->lte_prb; a++) all[a] = a;
        wl_eff_sinr(s, &u->ch, all, cfg->lte_prb, 0.0, 0.0, 0, eff);
        mcs = wl_pick_mcs_eff(g_lte_table, WL_LTE_MCS, eff);
        tf = (double)prb * (double)cfg->lte_re_per_prb *
             (double)mcs->qm * (double)mcs->rate / 1024.0;
        {
            double q = u->dl_queue > 0.0 ? u->dl_queue : 0.0;
            tbs = ((int)(tf < q ? tf : q)) & ~7;
        }
        if (tbs <= 0) continue;

        s->kpi.lte_dl_tb++;
        bler = wl_bler_req(eff[wl_qm_index(mcs->qm)] - cfg->mismatch_db, mcs->req);
        if (wl_rng_random(&s->rng) > bler) {
            u->dl_queue -= (double)tbs;
            if (u->dl_queue < 0.0) u->dl_queue = 0.0;
            u->dl_bits += (uint64_t)tbs;
            s->kpi.lte_dl_bits += (uint64_t)tbs;
        } else {
            s->kpi.lte_nack++;
        }
    }
}

/* ---------------------------------------------------------------- WiFi */
double wl_wifi_tick(wl_state *s, int nr_gets)
{
    double penalty = 0.0;
    int i;
    if (!s->cfg.scenario_mixed) return 0.0;

    for (i = 0; i < s->n_wifi; i++) {
        wl_wifi *sta = &s->wifi[i];
        const wl_mcs *mcs;
        int bits;

        if (sta->backoff > 0) {
            sta->backoff--;
            continue;
        }
        if (wl_rng_random(&s->rng) > s->cfg.wifi_attempt_p) {
            sta->backoff = wl_rng_randint(&s->rng, 1, 8);
            continue;
        }
        sta->attempts++;
        s->kpi.wifi_attempt++;

        if (s->cfg.wifi_shared_band && nr_gets) {
            if (wl_rng_random(&s->rng) < 0.2) {
                sta->collisions++;
                s->kpi.wifi_coll++;
                if (penalty < 6.0) penalty = 6.0;
                sta->backoff = wl_rng_randint(&s->rng, 1, 8);
            } else {
                sta->backoff = 1;
            }
            continue;
        }

        mcs = wl_pick_mcs(g_nr_table, WL_NR_MCS, sta->snr_db);
        bits = (int)(1500.0 * 8.0 *
                     (0.35 + 0.65 * (double)mcs->qm * (double)mcs->rate / 948.0));
        sta->tx_bits += (uint64_t)bits;
        s->kpi.wifi_bits += (uint64_t)bits;
    }
    return penalty;
}

/* ---------------------------------------------------------------- 空口需求 */
int wl_nr_wants_air(const wl_state *s)
{
    int i;
    if ((s->slot % 20) == 0 || (s->slot % 20) == 2) return 1;
    for (i = 0; i < s->n_ue; i++) {
        const wl_ue *u = &s->ues[i];
        if (u->connected && (u->dl_queue > 0.0 || u->ul_queue > 0.0)) return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- 时隙推进 */
void wl_slot_channels(wl_state *s)
{
    int i, cc;
    for (i = 0; i < s->n_ue; i++) {
        wl_ue *u = &s->ues[i];
        for (cc = 0; cc < s->cfg.carrier_count; cc++) {
            wl_channel *ch = cc == 0 ? &u->ch : &u->cc[cc - 1].ch;
            double *cqi_gain = cc == 0 ? u->cqi_gain : u->cc[cc - 1].cqi_gain;
            double (*hist)[WL_MAX_RB] = cc == 0 ? u->cqi_hist : u->cc[cc - 1].cqi_hist;
            int *cqi_n = cc == 0 ? &u->cqi_n : &u->cc[cc - 1].cqi_n;
            int *cqi_head = cc == 0 ? &u->cqi_head : &u->cc[cc - 1].cqi_head;
            int rb, old, cap;

            if (ch->fd > 0.0) {
                wl_ch_advance(ch);
            } else if ((s->slot % s->cfg.coherence_slots) == 0) {
                wl_ch_realize(ch, &s->rng);
            }

            cap = s->cfg.cqi_delay_slots;
            *cqi_head = (*cqi_head + 1) % cap;
            for (rb = 0; rb < ch->n_rb; rb++)
                hist[*cqi_head][rb] = ch->gain_db[rb];
            if (*cqi_n < cap) (*cqi_n)++;
            old = (*cqi_head - *cqi_n + 1 + cap * 2) % cap;
            for (rb = 0; rb < ch->n_rb; rb++)
                cqi_gain[rb] = hist[old][rb];
        }
    }
}

/* 泊松抽样（Knuth）：只用 PCG32 均匀数，同 seed 逐值可复现。
 * lambda 上限截断 + 迭代上限只用于防止极端配置下的病态循环。 */
static int wl_traffic_poisson(wl_rng *r, double lambda)
{
    double L, p = 1.0;
    int k = 0;

    if (!(lambda > 0.0)) return 0;
    if (lambda > 100.0) lambda = 100.0;
    L = wl_exp(-lambda);
    do {
        k++;
        p *= wl_rng_random(r);
    } while (p > L && k < 1024);
    return k - 1;
}

void wl_slot_arrivals(wl_state *s)
{
    int i;
    const wl_config *c = &s->cfg;
    /* state 可被库调用方在未走 validate 的情况下初始化，这里再兜底一次。 */
    double dl_cap = c->dl_queue_cap > 0.0 ? c->dl_queue_cap : 200000.0;
    double ul_cap = c->ul_queue_cap > 0.0 ? c->ul_queue_cap : 20000.0;

    for (i = 0; i < s->n_ue; i++) {
        wl_ue *u = &s->ues[i];
        double dl_add = 0.0, ul_add = 0.0;

        switch (c->traffic_profile) {
        case WL_TRAFFIC_POISSON:
            /* 包大小沿用 dl_bits_per_slot / ul_bits，均值折算为到达个数。 */
            {
                double pkt_dl = c->dl_bits_per_slot > 0.0 ? c->dl_bits_per_slot : 1.0;
                double pkt_ul = c->ul_bits > 0.0 ? c->ul_bits : 1.0;
                dl_add = pkt_dl * (double)wl_traffic_poisson(&s->rng,
                                        c->poisson_dl_mean / pkt_dl);
                ul_add = pkt_ul * (double)wl_traffic_poisson(&s->rng,
                                        c->poisson_ul_mean / pkt_ul);
            }
            break;

        case WL_TRAFFIC_ON_OFF:
            if (u->onoff_remaining <= 0) {
                u->onoff_state = !u->onoff_state;
                u->onoff_remaining = u->onoff_state ? c->onoff_on_slots
                                                    : c->onoff_off_slots;
                if (u->onoff_remaining < 1) u->onoff_remaining = 1;
            }
            u->onoff_remaining--;
            if (u->onoff_state) {
                dl_add = c->dl_bits_per_slot;
                ul_add = c->ul_bits;
            }
            break;

        case WL_TRAFFIC_MIX:
            if (u->traffic_class == 1) {            /* URLLC：小包周期 */
                dl_add = c->urllc_bits_per_slot;
                ul_add = c->urllc_bits_per_slot;
            } else if (u->traffic_class == 2) {     /* mMTC：稀疏小包 */
                if (wl_rng_random(&s->rng) < c->mmtc_arrival_p) {
                    dl_add = c->mmtc_bits_per_slot;
                    ul_add = c->mmtc_bits_per_slot;
                }
            } else {                                /* eMBB：持续大包 + 伯努利上行 */
                dl_add = c->embb_bits_per_slot;
                if (wl_rng_random(&s->rng) < c->ul_arrival_p)
                    ul_add = c->ul_bits;
            }
            break;

        case WL_TRAFFIC_FULL_BUFFER:
        default:
            /* 旧逻辑逐字节保持：DL full-buffer 恒塞，UL 伯努利。 */
            if (c->dl_full_buffer) dl_add = c->dl_bits_per_slot;
            if (wl_rng_random(&s->rng) < c->ul_arrival_p) ul_add = c->ul_bits;
            break;
        }

        u->dl_queue += dl_add;
        u->ul_queue += ul_add;
        if (u->dl_queue > dl_cap) u->dl_queue = dl_cap;
        if (u->ul_queue > ul_cap) u->ul_queue = ul_cap;
    }
}

#ifdef WL_PROFILE
/* MAC/控制层分账：slot_step 里的各段（仿真侧信道/到达单独成桶，便于把
 * "台架"与"芯片 MAC 工作量"分开看）。 */
uint64_t g_wl_prof_mac[9];
static inline uint32_t wl_mac_now(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}
#define WL_MAC_BEG() uint32_t _tm = wl_mac_now()
#define WL_MAC_ADD(i) do { uint32_t _tn = wl_mac_now(); \
                           g_wl_prof_mac[i] += (uint64_t)(_tn - _tm); \
                           _tm = _tn; } while (0)
/* P4.33/P4.34：lte_tick 窗口 7-counter 累计（idx 0 cycles,1 array_busy,15 dma_beats,
 * 54 state_dma,56 state_cpu,64 agu_busy,65 bus_busy）。 */
uint64_t g_wl_win_lte[7];
static uint32_t g_wl_win_lte_pre[7];
static inline uint32_t wl_winlte_rd(uint32_t idx)
{
    return *(volatile uint32_t *)(0x50000100u + 4u * idx);
}
#define WIN_LTE_PRE() do { \
    static const uint32_t _wi[7] = { 0u, 1u, 15u, 54u, 56u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_lte_pre[_k] = wl_winlte_rd(_wi[_k]); } while (0)
#define WIN_LTE_ADD() do { \
    static const uint32_t _wi[7] = { 0u, 1u, 15u, 54u, 56u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_lte[_k] += wl_winlte_rd(_wi[_k]) - g_wl_win_lte_pre[_k]; } while (0)
#else
#define WL_MAC_BEG()
#define WL_MAC_ADD(i) do { } while (0)
#define WIN_LTE_PRE() do { } while (0)
#define WIN_LTE_ADD() do { } while (0)
#endif

void wl_slot_step(wl_state *s)
{
    int wants, gets, cc;
    double penalty;

    WL_MAC_BEG();
    s->cce_used = 0;
    wl_slot_channels(s);
    WL_MAC_ADD(0);
    wl_slot_arrivals(s);
    WL_MAC_ADD(1);

    wants = wl_nr_wants_air(s);
    gets = wants && (!s->cfg.wifi_shared_band || wl_rng_random(&s->rng) < 0.7);
    penalty = wl_wifi_tick(s, gets);
    WL_MAC_ADD(2);

    if (gets) {
        wl_broadcast(s);
        WL_MAC_ADD(3);
        /* 每载波独立跑一遍 DL/UL 调度与 PHY 链路，KPI 累加到同一结果字；
         * 每载波有自己的 CORESET/PDCCH 容量，因此切换载波时重置 CCE 计数。 */
        for (cc = 0; cc < s->cfg.carrier_count; cc++) {
            uint64_t fft0 = s->phy_ctx.st.fft_ops;
            uint64_t ldpc0 = s->phy_ctx.st.ldpc_ops;
            int64_t links0 = s->phy_ctx.st.tb_ok + s->phy_ctx.st.tb_fail;
            if (cc > 0) s->cce_used = 0;
            wl_schedule_dl(s, penalty, cc);
            WL_MAC_ADD(4);
            wl_schedule_ul(s, penalty, cc);
            /* v5 per-carrier PHY 工作量：本载波调度前后 PHY 统计差分归集。 */
            if (cc < WL_MAX_CARRIER) {
                s->cc_fft_ops[cc] += s->phy_ctx.st.fft_ops - fft0;
                s->cc_ldpc_ops[cc] += s->phy_ctx.st.ldpc_ops - ldpc0;
                s->cc_links[cc] += (s->phy_ctx.st.tb_ok + s->phy_ctx.st.tb_fail) - links0;
            }
            s->cce_sum += s->cce_used;
        }
        WL_MAC_ADD(5);
        wl_prach(s);
        WL_MAC_ADD(6);
    }
    WIN_LTE_PRE();
    wl_lte_tick(s);
    WIN_LTE_ADD();
    WL_MAC_ADD(7);

    s->slot++;
#if defined(__GNUC__)
    /* 推进到本 slot 末尾后再打点：该戳是 slot k 的 CGRA 墙钟边界，供 VP 按事务
     * 计算与后继 CPU 准备工作的重叠。 */
    if (gpcp_vp_slot_mark) gpcp_vp_slot_mark();
#endif
}

void wl_run_to_end(wl_state *s)
{
    while (s->slot < s->cfg.slots) wl_slot_step(s);
}

