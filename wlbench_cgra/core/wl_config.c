/* wlbench —— 默认配置、链路表与配置哈希
 * 由原 wlbench.c 按职责拆分；纯 C11，无 libc/libm。
 */
#include "wl_internal.h"

/* ---------------------------------------------------------------- 链路表 */
wl_mcs g_nr_table[WL_NR_MCS] = {
    {0, 2, 120, 0}, {1, 2, 157, 0}, {3, 2, 193, 0}, {5, 2, 308, 0},
    {7, 2, 449, 0}, {9, 2, 602, 0}, {11, 4, 378, 0}, {13, 4, 490, 0},
    {15, 4, 616, 0}, {17, 6, 438, 0}, {20, 6, 553, 0}, {22, 6, 650, 0},
    {24, 6, 753, 0}, {26, 6, 873, 0}, {27, 8, 873, 0}, {28, 8, 948, 0}
};

wl_mcs g_lte_table[WL_LTE_MCS] = {
    {0, 2, 120, 0}, {2, 2, 193, 0}, {4, 2, 308, 0}, {6, 2, 449, 0},
    {8, 2, 602, 0}, {10, 4, 378, 0}, {12, 4, 490, 0}, {14, 4, 616, 0},
    {16, 4, 616, 0}, {18, 6, 438, 0}, {20, 6, 553, 0}, {22, 6, 650, 0},
    {24, 6, 753, 0}, {26, 6, 873, 0}, {28, 6, 948, 0}
};

const double g_eesm_beta[4] = {2.0, 4.0, 8.0, 12.0};

int wl_qm_index(int qm)
{
    if (qm == 2) return 0;
    if (qm == 4) return 1;
    if (qm == 6) return 2;
    return 3;
}

double wl_required_sinr(int qm, int rate)
{
    double se = (double)qm * (double)rate / 1024.0;
    double x = wl_exp2(se) - 1.0;
    if (x < 1e-3) x = 1e-3;
    return 10.0 * wl_log10(x) + 2.0;
}

void wl_link_init(void)
{
    int i;
    for (i = 0; i < WL_NR_MCS; i++)
        g_nr_table[i].req = wl_required_sinr(g_nr_table[i].qm, g_nr_table[i].rate);
    for (i = 0; i < WL_LTE_MCS; i++)
        g_lte_table[i].req = wl_required_sinr(g_lte_table[i].qm, g_lte_table[i].rate);
}

double wl_bler_req(double sinr_db, double req_db)
{
    return 1.0 / (1.0 + wl_exp((sinr_db - req_db) / 0.6));
}

double wl_bler_of(double sinr_db, int qm, int rate)
{
    return wl_bler_req(sinr_db, wl_required_sinr(qm, rate));
}

const wl_mcs *wl_pick_mcs(const wl_mcs *tab, int n, double sinr_db)
{
    const wl_mcs *best = &tab[0];
    int i;
    for (i = 0; i < n; i++)
        if (tab[i].req <= sinr_db - 1.0) best = &tab[i];
    return best;
}

const wl_mcs *wl_pick_mcs_eff(const wl_mcs *tab, int n, const double eff[4])
{
    const wl_mcs *best = &tab[0];
    int i;
    for (i = 0; i < n; i++) {
        int k = wl_qm_index(tab[i].qm);
        if (tab[i].req <= eff[k] - 1.0) best = &tab[i];
    }
    return best;
}

int wl_cce_level(double sinr_db)
{
    if (sinr_db >= 10.0) return 1;
    if (sinr_db >= 4.0) return 2;
    if (sinr_db >= -2.0) return 4;
    return 8;
}

double wl_lin_db(const double *v, int n)
{
    double acc = 0.0;
    int i;
    if (n <= 0) return -99.0;
    for (i = 0; i < n; i++) acc += wl_pow10(v[i] / 10.0);
    acc /= (double)n;
    return 10.0 * wl_log10(acc > 1e-12 ? acc : 1e-12);
}

double wl_eesm_db(const double *v, int n, double beta)
{
    double acc = 0.0;
    int i;
    if (n <= 0) return -99.0;
    for (i = 0; i < n; i++) acc += wl_exp(-(wl_pow10(v[i] / 10.0)) / beta);
    acc /= (double)n;
    return 10.0 * wl_log10(-beta * wl_log(acc > 1e-12 ? acc : 1e-12));
}

/* ---------------------------------------------------------------- 默认配置 */
void wl_config_default(wl_config *c)
{
    wl_memzero(c, sizeof(*c));
    c->slots = 500;
    c->n_ue = 8;
    c->seed = 1;
    c->carrier_count = 1;       /* 单载波 = 旧行为 */
    c->nr_prb = 51;
    c->nr_re_per_prb = 12 * 14 - 12;
    c->coreset_rb = 24;
    c->coreset_sym = 3;
    c->rbg_size = 4;
    c->max_layers = 2;
    c->n_tx_ant = 1;            /* 单天线/rank1 = 旧行为 */
    c->n_rx_ant = 1;
    c->rank = 1;
    c->mimo_layer_loss_db = 3.0;
    c->sinr_map_lin = 0;
    c->olla = 1;
    c->olla_step_up = 0.05;
    c->olla_step_down = 0.45;
    c->olla_max_db = 6.0;
    c->mismatch_db = 0.0;
    c->lte_prb = 50;
    c->lte_re_per_prb = 12 * 14 - 12;
    c->wifi_sta = 4;
    c->wifi_attempt_p = 0.55;
    c->wifi_shared_band = 0;
    c->dl_full_buffer = 1;
    c->dl_bits_per_slot = 4000.0;
    c->ul_arrival_p = 0.10;
    c->ul_bits = 1200.0;
    /* 默认 FULL_BUFFER = 旧行为（dl_full_buffer/dl_bits_per_slot/ul_arrival_p 原样生效）。 */
    c->traffic_profile = WL_TRAFFIC_FULL_BUFFER;
    c->mix_embb_pct = 60;
    c->mix_urllc_pct = 20;
    c->mix_mmtc_pct = 20;
    c->embb_bits_per_slot = 4000.0;
    c->urllc_bits_per_slot = 300.0;
    c->mmtc_bits_per_slot = 200.0;
    c->mmtc_arrival_p = 0.05;
    c->poisson_dl_mean = 4000.0;
    c->poisson_ul_mean = 120.0;
    c->onoff_on_slots = 10;
    c->onoff_off_slots = 10;
    c->dl_queue_cap = 200000.0;
    c->ul_queue_cap = 20000.0;
    c->channel_model = WL_CH_SIMPLIFIED;
    c->ul_harq_rt_slots = 3;
    c->ul_pc = 1;
    c->ul_target_sinr_db = 10.0;
    c->ul_pc_step_db = 0.5;
    c->ul_pc_max_db = 10.0;
    c->ul_loss_db = 0.0;
    c->delay_spread_ns = 500.0;
    c->coherence_slots = 20;
    c->speed_kmh = 3.0;
    c->carrier_ghz = 3.5;
    c->slot_ms = 1.0;
    c->cqi_delay_slots = 4;
    c->scenario_mixed = 1;
    c->n_cells = 1;                 /* 单小区，无邻区干扰（旧行为） */
    c->cell_isolation_db = 40.0;    /* 大隔离 = 邻区不产生可见干扰 */
    c->neighbor_load_pct = 100.0;
    c->neighbor_load_var = 0.0;     /* 0 = 逐 slot 负载固定（旧行为） */
    c->qos_profile = 0;             /* 0 = 不启用 QoS 加权（旧行为，零回归） */
    c->qos_w_urllc = 3;
    c->qos_w_embb = 2;
    c->qos_w_mmtc = 1;
    c->rlc_arq = 0;                 /* 0 = 不启用 RLC AM 近似（旧行为，零回归） */
    c->pdcp_queue = 0.0;            /* 0 = 不把 PDCP 排队时延计入 lat */
    c->fronthaul = 0;                /* 0 = 不启用前传开销（旧行为，零回归） */
    c->fh_quant_bits = 16;           /* eCPRI I/Q 量化位宽 */
    c->fh_rtt_ms = 0.25;             /* 前传时延默认 0.25 ms */

    c->phy.enable = 1;
    /* default 主链路固定满带宽工作点：273 PRB / 4096 点 FFT，FFT/MMSE 叶核真实执行。 */
    c->phy.max_prb = 273;
    c->phy.target_coded = 1024;
    c->phy.fixed_prb = 273;    /* 固定带宽，忽略 target_coded 反推 */
    /* 273 PRB 满带宽下 TB 必须落在 WL_MAX_CB 个码块容量内，码率上限由
     * LDPC BG2/Zc=80 的 CB 容量决定（与 perf_probe/phy_selftest 工作点一致）。 */
    c->phy.rate_cap = 0.19;
    c->phy.n_sym = 14;
    c->phy.ce_mode = 1;
    c->phy.noise_fig_db = 0.0;
    c->phy.interference_ratio_lin = 0.0;
    c->phy.irc_mode = 0;
    c->phy.n_cells = 1;
    c->phy.cell_isolation_db = 40.0;
    c->phy.neighbor_load_pct = 100.0;
    c->phy.neighbor_load_var = 0.0;
    c->phy.slot = 0;
    c->phy.ds_ns = 500.0;
    c->phy.speed_kmh = 3.0;
    c->phy.fc_ghz = 3.5;
    c->phy.scs_khz = 15.0;
    c->phy.ldpc_iter = 8;      /* LDPC 译码迭代上限，默认 8 = 旧行为 */
}

/* 不依赖 libc 的定长错误串写入。 */
static void wl_err_set(char *err, size_t cap, const char *msg)
{
    size_t i = 0;
    if (err == 0 || cap == 0) return;
    while (msg[i] != '\0' && i + 1 < cap) {
        err[i] = msg[i];
        i++;
    }
    err[i] = '\0';
}

int wl_config_validate(const wl_config *c, char *err, size_t err_cap)
{
    if (c == 0) {
        wl_err_set(err, err_cap, "null config");
        return -1;
    }
    wl_err_set(err, err_cap, "");
    if (c->slots < 1) {
        wl_err_set(err, err_cap, "slots must be >= 1");
        return -1;
    }
    if (c->n_ue < 1 || c->n_ue > WL_MAX_UE) {
        wl_err_set(err, err_cap, "ues must be in [1, 16]");
        return -1;
    }
    if (c->nr_prb < 1 || c->nr_prb > WL_MAX_RB) {
        wl_err_set(err, err_cap, "nr-prb out of range");
        return -1;
    }
    if (c->carrier_count < 1 || c->carrier_count > WL_MAX_CARRIER) {
        wl_err_set(err, err_cap, "carriers must be in [1, 3]");
        return -1;
    }
    if (c->coreset_rb < 1 || c->coreset_rb > c->nr_prb) {
        wl_err_set(err, err_cap, "coreset-rb out of range");
        return -1;
    }
    if (c->coreset_sym < 1 || c->coreset_sym > 14) {
        wl_err_set(err, err_cap, "coreset-sym out of range");
        return -1;
    }
    if (c->rbg_size < 1 || c->rbg_size > c->nr_prb) {
        wl_err_set(err, err_cap, "rbg-size out of range");
        return -1;
    }
    if (c->max_layers < 1 || c->max_layers > 2) {
        wl_err_set(err, err_cap, "layers must be 1 or 2");
        return -1;
    }
    {
        int max_rank = c->n_tx_ant < c->n_rx_ant ? c->n_tx_ant : c->n_rx_ant;
        if (c->n_tx_ant < 1 || c->n_tx_ant > WL_MAX_ANT ||
            c->n_rx_ant < 1 || c->n_rx_ant > WL_MAX_ANT) {
            wl_err_set(err, err_cap, "tx/rx ant out of range");
            return -1;
        }
        if (c->rank < 1 || c->rank > max_rank) {
            wl_err_set(err, err_cap, "rank must be in [1, min(tx-ant, rx-ant)]");
            return -1;
        }
    }
    if (c->lte_prb < 1 || c->lte_prb > WL_MAX_RB) {
        wl_err_set(err, err_cap, "lte-prb out of range");
        return -1;
    }
    if (c->wifi_sta < 0 || c->wifi_sta > WL_MAX_WIFI) {
        wl_err_set(err, err_cap, "wifi-sta out of range");
        return -1;
    }
    if (!(c->slot_ms > 0.0) || !(c->carrier_ghz > 0.0)) {
        wl_err_set(err, err_cap, "slot-ms and carrier-ghz must be positive");
        return -1;
    }
    if (c->speed_kmh < 0.0) {
        wl_err_set(err, err_cap, "speed-kmh must be >= 0");
        return -1;
    }
    if (c->phy.max_prb < 1 || c->phy.max_prb > WL_PHY_MAX_PRB) {
        wl_err_set(err, err_cap, "phy-prb out of range");
        return -1;
    }
    if (c->phy.fixed_prb < 0 || c->phy.fixed_prb > WL_PHY_MAX_PRB) {
        wl_err_set(err, err_cap, "phy fixed bandwidth out of range");
        return -1;
    }
    if (c->phy.target_coded < 128 && c->phy.fixed_prb <= 0) {
        wl_err_set(err, err_cap, "phy-bits must be >= 128 (or set fixed prb)");
        return -1;
    }
    if (c->phy.rate_cap < 0.0 || c->phy.rate_cap > 1.0) {
        wl_err_set(err, err_cap, "phy rate cap must be in [0,1]");
        return -1;
    }
    /* !(>=0) 同时拒绝 NaN */
    if (!(c->phy.interference_ratio_lin >= 0.0)) {
        wl_err_set(err, err_cap, "phy interference ratio must be >= 0");
        return -1;
    }
    if (c->phy.irc_mode != 0 && c->phy.irc_mode != 1) {
        wl_err_set(err, err_cap, "phy irc-mode must be 0 or 1");
        return -1;
    }
    if (c->n_cells < 1) {
        wl_err_set(err, err_cap, "cells must be >= 1");
        return -1;
    }
    /* !(a<=x<=b) 同时拒绝 NaN */
    if (!(c->cell_isolation_db >= 0.0) || !(c->cell_isolation_db <= 200.0)) {
        wl_err_set(err, err_cap, "cell isolation must be in [0,200] dB");
        return -1;
    }
    if (!(c->neighbor_load_pct >= 0.0) || !(c->neighbor_load_pct <= 100.0)) {
        wl_err_set(err, err_cap, "neighbor load must be in [0,100]");
        return -1;
    }
    if (!(c->neighbor_load_var >= 0.0) || !(c->neighbor_load_var <= 1.0)) {
        wl_err_set(err, err_cap, "neighbor load var must be in [0,1]");
        return -1;
    }
    if (c->qos_profile < 0) {
        wl_err_set(err, err_cap, "qos profile must be >= 0");
        return -1;
    }
    if (c->qos_w_urllc < 1 || c->qos_w_embb < 1 || c->qos_w_mmtc < 1) {
        wl_err_set(err, err_cap, "qos weights must be >= 1");
        return -1;
    }
    if (c->rlc_arq != 0 && c->rlc_arq != 1) {
        wl_err_set(err, err_cap, "rlc-arq must be 0 or 1");
        return -1;
    }
    /* !(>=0) 同时拒绝 NaN */
    if (!(c->pdcp_queue >= 0.0)) {
        wl_err_set(err, err_cap, "pdcp-queue must be >= 0");
        return -1;
    }
    if (c->fronthaul != 0 && c->fronthaul != 1) {
        wl_err_set(err, err_cap, "fronthaul must be 0 or 1");
        return -1;
    }
    if (c->fh_quant_bits < 1 || c->fh_quant_bits > 32) {
        wl_err_set(err, err_cap, "fh-quant bits must be in [1,32]");
        return -1;
    }
    /* !(>=0) 同时拒绝 NaN */
    if (!(c->fh_rtt_ms >= 0.0)) {
        wl_err_set(err, err_cap, "fh-rtt must be >= 0");
        return -1;
    }
    /* ---- LDPC 码块容量：超限显式拒绝，绝不静默截断 ----
     * 最坏情形 = 满 qm=8、最大带宽、码率上限（未设上限时按 1.0 估），
     * 该 TB 的信息比特数必须仍能被 WL_MAX_CB 个码块装下。 */
    {
        int prb = c->phy.fixed_prb > 0 ? c->phy.fixed_prb : c->phy.max_prb;
        double rate = c->phy.rate_cap > 0.0 ? c->phy.rate_cap : 1.0;
        double worst = (double)prb * 12.0 * 12.0 * 8.0 * rate;
        /* 待分割比特 = TB + CRC24A，容量 = WL_MAX_CB × 776 */
        if (worst > (double)(WL_MAX_CB * WL_LDPC_CB_INFO_MAX)) {
            wl_err_set(err, err_cap,
                       "tb exceeds LDPC CB cap (62056 bits); "
                       "reduce phy-prb/rate or set rate cap");
            return -1;
        }
    }
    if (c->scenario_mixed != 0 && c->scenario_mixed != 1) {
        wl_err_set(err, err_cap, "scenario must be nr-only or mixed");
        return -1;
    }
    if (c->traffic_profile != WL_TRAFFIC_FULL_BUFFER &&
        c->traffic_profile != WL_TRAFFIC_POISSON &&
        c->traffic_profile != WL_TRAFFIC_ON_OFF &&
        c->traffic_profile != WL_TRAFFIC_MIX) {
        wl_err_set(err, err_cap, "traffic profile out of range");
        return -1;
    }
    if (c->traffic_profile == WL_TRAFFIC_MIX) {
        if (c->mix_embb_pct < 0 || c->mix_urllc_pct < 0 || c->mix_mmtc_pct < 0 ||
            c->mix_embb_pct + c->mix_urllc_pct + c->mix_mmtc_pct != 100) {
            wl_err_set(err, err_cap, "mix percentages must be >= 0 and sum to 100");
            return -1;
        }
    }
    if (c->embb_bits_per_slot < 0.0 || c->urllc_bits_per_slot < 0.0 ||
        c->mmtc_bits_per_slot < 0.0) {
        wl_err_set(err, err_cap, "traffic bits per slot must be >= 0");
        return -1;
    }
    if (c->mmtc_arrival_p < 0.0 || c->mmtc_arrival_p > 1.0) {
        wl_err_set(err, err_cap, "mmtc arrival probability must be in [0,1]");
        return -1;
    }
    if (c->poisson_dl_mean < 0.0 || c->poisson_ul_mean < 0.0) {
        wl_err_set(err, err_cap, "poisson means must be >= 0");
        return -1;
    }
    if (c->onoff_on_slots < 1 || c->onoff_off_slots < 1) {
        wl_err_set(err, err_cap, "on-off phase slots must be >= 1");
        return -1;
    }
    if (!(c->dl_queue_cap > 0.0) || !(c->ul_queue_cap > 0.0)) {
        wl_err_set(err, err_cap, "queue caps must be positive");
        return -1;
    }
    if (c->channel_model != WL_CH_SIMPLIFIED &&
        c->channel_model != WL_CH_TDL_A &&
        c->channel_model != WL_CH_TDL_B &&
        c->channel_model != WL_CH_TDL_C) {
        wl_err_set(err, err_cap, "channel model out of range");
        return -1;
    }
    return 0;
}

uint32_t wl_hash_u32(uint32_t h, uint32_t v)
{
    h ^= v;
    h *= 16777619u;
    return h;
}

uint32_t wl_hash_milli(uint32_t h, double v)
{
    return wl_hash_u32(h, (uint32_t)(int32_t)wl_round_i(v * 1000.0));
}

/* 配置指纹：防止旧二进制跑新参数。只用整数/毫单位，跨平台一致。 */
uint32_t wl_config_hash(const wl_config *c)
{
    uint32_t h = 2166136261u;
    h = wl_hash_u32(h, (uint32_t)c->slots);
    h = wl_hash_u32(h, (uint32_t)c->n_ue);
    h = wl_hash_u32(h, (uint32_t)c->seed);
    h = wl_hash_u32(h, (uint32_t)c->nr_prb);
    h = wl_hash_u32(h, (uint32_t)c->nr_re_per_prb);
    h = wl_hash_u32(h, (uint32_t)c->coreset_rb);
    h = wl_hash_u32(h, (uint32_t)c->coreset_sym);
    h = wl_hash_u32(h, (uint32_t)c->rbg_size);
    h = wl_hash_u32(h, (uint32_t)c->max_layers);
    h = wl_hash_u32(h, (uint32_t)c->n_tx_ant);
    h = wl_hash_u32(h, (uint32_t)c->n_rx_ant);
    h = wl_hash_u32(h, (uint32_t)c->rank);
    h = wl_hash_u32(h, (uint32_t)c->sinr_map_lin);
    h = wl_hash_u32(h, (uint32_t)c->olla);
    h = wl_hash_milli(h, c->mismatch_db);
    h = wl_hash_u32(h, (uint32_t)c->lte_prb);
    h = wl_hash_u32(h, (uint32_t)c->lte_re_per_prb);
    h = wl_hash_u32(h, (uint32_t)c->wifi_sta);
    h = wl_hash_u32(h, (uint32_t)c->wifi_shared_band);
    h = wl_hash_u32(h, (uint32_t)c->dl_full_buffer);
    h = wl_hash_u32(h, (uint32_t)c->ul_harq_rt_slots);
    h = wl_hash_u32(h, (uint32_t)c->ul_pc);
    h = wl_hash_u32(h, (uint32_t)c->cqi_delay_slots);
    h = wl_hash_u32(h, (uint32_t)c->coherence_slots);
    h = wl_hash_u32(h, (uint32_t)c->scenario_mixed);
    h = wl_hash_milli(h, c->mimo_layer_loss_db);
    h = wl_hash_milli(h, c->olla_step_up);
    h = wl_hash_milli(h, c->olla_step_down);
    h = wl_hash_milli(h, c->olla_max_db);
    h = wl_hash_milli(h, c->wifi_attempt_p);
    h = wl_hash_milli(h, c->dl_bits_per_slot);
    h = wl_hash_milli(h, c->ul_arrival_p);
    h = wl_hash_milli(h, c->ul_bits);
    h = wl_hash_u32(h, (uint32_t)c->traffic_profile);
    h = wl_hash_u32(h, (uint32_t)c->channel_model);
    h = wl_hash_u32(h, (uint32_t)c->mix_embb_pct);
    h = wl_hash_u32(h, (uint32_t)c->mix_urllc_pct);
    h = wl_hash_u32(h, (uint32_t)c->mix_mmtc_pct);
    h = wl_hash_milli(h, c->embb_bits_per_slot);
    h = wl_hash_milli(h, c->urllc_bits_per_slot);
    h = wl_hash_milli(h, c->mmtc_bits_per_slot);
    h = wl_hash_milli(h, c->mmtc_arrival_p);
    h = wl_hash_milli(h, c->poisson_dl_mean);
    h = wl_hash_milli(h, c->poisson_ul_mean);
    h = wl_hash_u32(h, (uint32_t)c->onoff_on_slots);
    h = wl_hash_u32(h, (uint32_t)c->onoff_off_slots);
    h = wl_hash_milli(h, c->dl_queue_cap);
    h = wl_hash_milli(h, c->ul_queue_cap);
    h = wl_hash_milli(h, c->ul_target_sinr_db);
    h = wl_hash_milli(h, c->ul_pc_step_db);
    h = wl_hash_milli(h, c->ul_pc_max_db);
    h = wl_hash_milli(h, c->ul_loss_db);
    h = wl_hash_milli(h, c->delay_spread_ns);
    h = wl_hash_milli(h, c->speed_kmh);
    h = wl_hash_u32(h, (uint32_t)c->n_cells);
    h = wl_hash_milli(h, c->cell_isolation_db);
    h = wl_hash_milli(h, c->neighbor_load_pct);
    h = wl_hash_milli(h, c->neighbor_load_var);
    h = wl_hash_u32(h, (uint32_t)c->qos_profile);
    h = wl_hash_u32(h, (uint32_t)c->qos_w_urllc);
    h = wl_hash_u32(h, (uint32_t)c->qos_w_embb);
    h = wl_hash_u32(h, (uint32_t)c->qos_w_mmtc);
    h = wl_hash_u32(h, (uint32_t)c->rlc_arq);
    h = wl_hash_milli(h, c->pdcp_queue);
    h = wl_hash_u32(h, (uint32_t)c->fronthaul);
    h = wl_hash_u32(h, (uint32_t)c->fh_quant_bits);
    h = wl_hash_milli(h, c->fh_rtt_ms);
    h = wl_hash_milli(h, c->carrier_ghz);
    h = wl_hash_u32(h, (uint32_t)c->carrier_count);
    h = wl_hash_milli(h, c->slot_ms);
    h = wl_hash_u32(h, (uint32_t)c->phy.enable);
    h = wl_hash_u32(h, (uint32_t)c->phy.max_prb);
    h = wl_hash_u32(h, (uint32_t)c->phy.target_coded);
    h = wl_hash_u32(h, (uint32_t)c->phy.fixed_prb);
    h = wl_hash_milli(h, c->phy.rate_cap);
    h = wl_hash_u32(h, (uint32_t)c->phy.n_sym);
    h = wl_hash_u32(h, (uint32_t)c->phy.ce_mode);
    h = wl_hash_milli(h, c->phy.noise_fig_db);
    h = wl_hash_milli(h, c->phy.interference_ratio_lin);
    h = wl_hash_u32(h, (uint32_t)c->phy.irc_mode);
    return h;
}
