/* wlbench —— 自描述结果字打包
 * 由原 wlbench.c 按职责拆分；纯 C11，无 libc/libm。
 */
#include "wl_internal.h"

/* ---------------------------------------------------------------- 结果打包 */
uint32_t wl_ppm(double num, double den)
{
    double v;
    if (den <= 0.0) return 0;
    v = num * 1000000.0 / den;
    if (v <= 0.0) return 0;
    if (v > 4294967295.0) return 4294967295u;
    return (uint32_t)(v + 0.5);
}

uint32_t wl_i32(double v)
{
    return (uint32_t)(int32_t)wl_round_i(v);
}

void wl_put_u64(uint32_t *w, int idx, uint64_t v)
{
    w[idx] = (uint32_t)(v & 0xFFFFFFFFu);
    w[idx + 1] = (uint32_t)(v >> 32);
}

uint32_t wl_clamp_u32(double v)
{
    if (v <= 0.0) return 0;
    if (v > 4294967295.0) return 4294967295u;
    return (uint32_t)(v + 0.5);
}

/* 固定形状叶核：清零 309 字结果块并写 16 字自描述头。
 * 只有裸指针/标量参数，循环上界与字段下标均为编译期常量（R3）。
 * 数据区（KPI/UE/PHY）仍由 wl_result_pack 填充。 */
void wl_result_words(uint32_t *words, uint32_t config_hash, uint32_t slots,
                     uint32_t n_ue, uint32_t flags)
{
    int i;

    for (i = 0; i < WL_RESULT_WORDS; i++)
        words[i] = 0;

    words[WL_R_MAGIC] = WL_RESULT_MAGIC;
    words[WL_R_VERSION] = WL_RESULT_VERSION;
    words[WL_R_LENGTH] = (uint32_t)WL_RESULT_WORDS;
    words[WL_R_FIELD_COUNT] = (uint32_t)WL_R_DATA_WORDS;
    words[WL_R_CONFIG_HASH] = config_hash;
    words[WL_R_SLOTS] = slots;
    words[WL_R_UES] = n_ue;
    words[WL_R_FLAGS] = flags;
    words[WL_R_KPI_OFF] = (uint32_t)WL_R_KPI_OFFSET;
    words[WL_R_KPI_WORDS] = (uint32_t)WL_R_KPI_WORDS_COUNT;
    words[WL_R_UE_OFF] = (uint32_t)WL_R_UE_OFFSET;
    words[WL_R_UE_WORDS] = (uint32_t)(WL_MAX_UE * WL_UE_STRIDE);
    words[WL_R_PHY_OFF] = (uint32_t)WL_R_PHY_OFFSET;
    words[WL_R_PHY_WORDS] = (uint32_t)WL_R_PHY_WORDS_COUNT;
    words[WL_R_CLASS_OFF] = (uint32_t)WL_R_CLASS_OFFSET;
    words[WL_R_CLASS_WORDS] = (uint32_t)WL_R_CLASS_WORDS_COUNT;
    words[WL_R_CC_OFF] = (uint32_t)WL_R_CC_OFFSET;
    words[WL_R_CC_WORDS] = (uint32_t)WL_R_CC_WORDS_COUNT;
    words[WL_R_CELL_OFF] = (uint32_t)WL_R_CELL_OFFSET;
    words[WL_R_CELL_WORDS] = (uint32_t)WL_R_CELL_WORDS_COUNT;
    words[WL_R_LAYER_OFF] = (uint32_t)WL_R_LAYER_OFFSET;
    words[WL_R_LAYER_WORDS] = (uint32_t)WL_R_LAYER_WORDS_COUNT;
    words[WL_R_SECTION_COUNT] = (uint32_t)WL_R_SECTIONS;
    words[WL_R_HEAD_RESERVED] = 0;
}

/* UE 区每个槽的 8 个字段，固定展开 16 槽：槽下标为字面量，
 * 结构体成员访问 s->ues[k] 也是常量下标（R3）。 */
#define WL_RESULT_UE_ENTRY(k) do {                                                    \
    const int _on_k = ((k) < s->n_ue);                                                \
    const wl_ue *_u = _on_k ? &s->ues[k] : (const wl_ue *)0;                          \
    int base_k = WL_R_UE_OFFSET + (k) * WL_UE_STRIDE;                                 \
    wl_put_u64(words, base_k + WL_UE_DL_BITS_LO, _on_k ? _u->dl_bits : 0u);           \
    wl_put_u64(words, base_k + WL_UE_UL_BITS_LO, _on_k ? _u->ul_bits : 0u);           \
    words[base_k + WL_UE_DL_QUEUE] = _on_k ? wl_clamp_u32(_u->dl_queue) : 0u;         \
    words[base_k + WL_UE_UL_QUEUE] = _on_k ? wl_clamp_u32(_u->ul_queue) : 0u;         \
    words[base_k + WL_UE_DL_NACK] = _on_k ? (uint32_t)_u->dl_nack : 0u;               \
    words[base_k + WL_UE_UL_NACK] = _on_k ? (uint32_t)_u->ul_nack : 0u;               \
    words[base_k + WL_UE_OLLA_MDB] = _on_k ? wl_i32(_u->olla_db * 1000.0) : 0;        \
    words[base_k + WL_UE_UL_POWER_MDB] = _on_k ? wl_i32(_u->ul_power_db * 1000.0) : 0; \
} while (0)

int wl_result_pack(const wl_state *s, uint32_t *words, int out_cap)
{
    const wl_kpi *k = &s->kpi;
    uint32_t flags = 0;
    double lat_sum = 0.0, lat_max = 0.0, ul_lat_sum = 0.0;
    int64_t lat_n = 0, ul_lat_n = 0;
    double served_sum = 0.0, served_sq = 0.0;
    double spread = 0.0, rbg_spread = 0.0;
    double olla_mean = 0.0, ul_power_mean = 0.0, ul_sinr_mean = 0.0;
    int n_sinr = 0;
    int i;

    if (words == 0 || out_cap < WL_RESULT_WORDS) return -1;

    if (s->phy_enabled) flags |= 1u;
    if (s->q16_enabled || WL_PHY_Q16) flags |= 2u;
    if (s->heavy_enabled) flags |= 4u;

    /* 清零 + 16 字自描述头交给固定形状叶核；分区表全部由编译期常量导出。 */
    wl_result_words(words, wl_config_hash(&s->cfg), (uint32_t)s->cfg.slots,
                    (uint32_t)s->n_ue, flags);

    words[WL_R_NR_DL_TB] = (uint32_t)k->nr_dl_tb;
    words[WL_R_NR_DL_TB_FIRST] = (uint32_t)k->nr_dl_tb_first;
    words[WL_R_NR_DL_RETX] = (uint32_t)k->nr_dl_retx;
    words[WL_R_NR_DL_NACK] = (uint32_t)k->nr_dl_nack;
    words[WL_R_NR_DL_NACK_FIRST] = (uint32_t)k->nr_dl_nack_first;
    words[WL_R_NR_RANK2] = (uint32_t)k->nr_rank2;
    words[WL_R_NR_LAYERS_SUM] = (uint32_t)k->nr_layers_sum;
    wl_put_u64(words, WL_R_NR_DL_BITS_LO, k->nr_dl_bits);

    words[WL_R_NR_UL_TB] = (uint32_t)k->nr_ul_tb;
    words[WL_R_NR_UL_TB_FIRST] = (uint32_t)k->nr_ul_tb_first;
    words[WL_R_NR_UL_NACK] = (uint32_t)k->nr_ul_nack;
    words[WL_R_NR_UL_NACK_FIRST] = (uint32_t)k->nr_ul_nack_first;
    words[WL_R_NR_UL_RETX] = (uint32_t)k->nr_ul_retx;
    words[WL_R_NR_UL_DROP] = (uint32_t)k->nr_ul_drop;
    wl_put_u64(words, WL_R_NR_UL_BITS_LO, k->nr_ul_bits);

    words[WL_R_NR_PDCCH] = (uint32_t)k->nr_pdcch;
    words[WL_R_NR_SSB] = (uint32_t)k->nr_ssb;
    words[WL_R_NR_SIB1] = (uint32_t)k->nr_sib1;
    words[WL_R_NR_PRACH] = (uint32_t)k->nr_prach;
    words[WL_R_NR_RA_OK] = (uint32_t)k->nr_ra_ok;
    words[WL_R_NR_RA_FAIL] = (uint32_t)k->nr_ra_fail;

    words[WL_R_LTE_TB] = (uint32_t)k->lte_dl_tb;
    words[WL_R_LTE_NACK] = (uint32_t)k->lte_nack;
    wl_put_u64(words, WL_R_LTE_BITS_LO, k->lte_dl_bits);

    words[WL_R_WIFI_ATT] = (uint32_t)k->wifi_attempt;
    words[WL_R_WIFI_COLL] = (uint32_t)k->wifi_coll;
    wl_put_u64(words, WL_R_WIFI_BITS_LO, k->wifi_bits);

    words[WL_R_NR_NACK_PPM] = wl_ppm((double)k->nr_dl_nack,
                                     (double)(k->nr_dl_tb > 0 ? k->nr_dl_tb : 1));
    words[WL_R_NR_FIRST_BLER_PPM] = wl_ppm((double)k->nr_dl_nack_first,
                                           (double)(k->nr_dl_tb_first > 0 ? k->nr_dl_tb_first : 1));
    words[WL_R_NR_EXP_BLER_PPM] = wl_ppm(s->nr_bler_sum,
                                         (double)(s->nr_tb_cnt > 0 ? s->nr_tb_cnt : 1));
    words[WL_R_UL_NACK_PPM] = wl_ppm((double)k->nr_ul_nack,
                                     (double)(k->nr_ul_tb > 0 ? k->nr_ul_tb : 1));
    words[WL_R_UL_FIRST_BLER_PPM] = wl_ppm((double)k->nr_ul_nack_first,
                                           (double)(k->nr_ul_tb_first > 0 ? k->nr_ul_tb_first : 1));
    words[WL_R_UL_EXP_BLER_PPM] = wl_ppm(s->ul_bler_sum,
                                         (double)(k->nr_ul_tb > 0 ? k->nr_ul_tb : 1));

    for (i = 0; i < s->n_ue; i++) {
        const wl_ue *u = &s->ues[i];
        lat_n += u->dl_lat_n;
        lat_sum += u->dl_lat_sum;
        if (u->dl_lat_max > lat_max) lat_max = u->dl_lat_max;
        ul_lat_n += u->ul_lat_n;
        ul_lat_sum += u->ul_lat_sum;
        served_sum += (double)u->dl_bits;
        served_sq += (double)u->dl_bits * (double)u->dl_bits;
        spread += wl_ch_spread_db(&u->ch);
        rbg_spread += wl_ch_rbg_spread_db(&u->ch, s->cfg.rbg_size);
        olla_mean += u->olla_db;
        ul_power_mean += u->ul_power_db;
        if (u->ul_sinr_cnt > 0) {
            ul_sinr_mean += u->ul_sinr_sum / (double)u->ul_sinr_cnt;
            n_sinr++;
        }
    }
    if (s->n_ue > 0) {
        spread /= (double)s->n_ue;
        rbg_spread /= (double)s->n_ue;
        olla_mean /= (double)s->n_ue;
        ul_power_mean /= (double)s->n_ue;
    }
    if (n_sinr > 0) ul_sinr_mean /= (double)n_sinr;

    words[WL_R_LAT_MEAN_MSLOT] = lat_n > 0 ? wl_clamp_u32(lat_sum / (double)lat_n * 1000.0) : 0;
    words[WL_R_LAT_MAX_MSLOT] = wl_clamp_u32(lat_max * 1000.0);
    words[WL_R_UL_LAT_MEAN_MSLOT] = ul_lat_n > 0 ?
        wl_clamp_u32(ul_lat_sum / (double)ul_lat_n * 1000.0) : 0;

    if (served_sum > 0.0 && s->n_ue > 0)
        words[WL_R_JAIN_PPM] = wl_ppm(served_sum * served_sum,
                                      (double)s->n_ue * served_sq);
    else
        words[WL_R_JAIN_PPM] = 0;

    words[WL_R_FS_GAIN_PPM] = s->flat_bits > 0.0 ?
        wl_i32((s->fs_bits / s->flat_bits - 1.0) * 1000000.0) : 0;
    words[WL_R_CCE_UTIL_PPM] = (s->cfg.slots > 0 && s->cce_cap > 0) ?
        wl_ppm((double)s->cce_sum /
               ((double)s->cfg.slots * (double)s->cfg.carrier_count),
               (double)s->cce_cap) : 0;
    words[WL_R_CCE_BLOCKED] = (uint32_t)s->cce_blocked;
    words[WL_R_OLLA_MEAN_MDB] = wl_i32(olla_mean * 1000.0);
    words[WL_R_UL_POWER_MEAN_MDB] = wl_i32(ul_power_mean * 1000.0);
    words[WL_R_UL_SINR_MEAN_MDB] = wl_i32(ul_sinr_mean * 1000.0);
    words[WL_R_LAYERS_MEAN_MILLI] = k->nr_dl_tb_first > 0 ?
        wl_clamp_u32((double)k->nr_layers_sum / (double)k->nr_dl_tb_first * 1000.0) : 0;
    words[WL_R_RBG_PER_TB_MILLI] = k->nr_dl_tb > 0 ?
        wl_clamp_u32((double)s->rbg_alloc_sum / (double)k->nr_dl_tb * 1000.0) : 0;
    words[WL_R_SPREAD_MDB] = wl_i32(spread * 1000.0);
    words[WL_R_RBG_SPREAD_MDB] = wl_i32(rbg_spread * 1000.0);
    /* KPI 保留字保持 0：cb_clamp_cnt 不进结果字（契约不动，避免再升 schema）。
     * 该计数通过 API（wl_phy_stats.cb_clamp_cnt）与 host 的 stderr 告警可见，
     * 见 docs/correctness.md「显式上限」小节。 */
    words[WL_R_KPI_RESERVED] = 0;

    /* ---- PHY 结果块 ---- */
    {
#if WL_PHY_Q16
        const wl_phy_stat_fx *ph = &g_fx.st;
#else
        const wl_phy_stats *ph = &s->phy_ctx.st;
#endif
        int64_t links = ph->tb_ok + ph->tb_fail;
        double evm = ph->evm_n > 0 ? ph->evm_acc / (double)ph->evm_n : 0.0;
        double nmse = ph->nmse_n > 0 ? ph->nmse_acc / (double)ph->nmse_n : 0.0;
        double snr = ph->snr_n > 0 ? ph->snr_acc / (double)ph->snr_n : -99.0;
        words[WL_R_PHY_TB_OK] = (uint32_t)ph->tb_ok;
        words[WL_R_PHY_TB_FAIL] = (uint32_t)ph->tb_fail;
        wl_put_u64(words, WL_R_PHY_BITS_LO, ph->bits_ok);
        words[WL_R_PHY_BLER_PPM] = wl_ppm((double)ph->tb_fail,
                                         (double)(links > 0 ? links : 1));
        words[WL_R_PHY_RAW_BER_PPM] = wl_ppm((double)ph->raw_err,
                                            (double)(ph->raw_bits > 0 ? ph->raw_bits : 1));
        words[WL_R_PHY_POST_BER_PPM] = wl_ppm((double)ph->dec_err,
                                             (double)(ph->dec_bits > 0 ? ph->dec_bits : 1));
        words[WL_R_PHY_EVM_MDB] = wl_i32(evm > 1e-9 ? 20.0 * wl_log10(evm) * 1000.0 : 0.0);
        words[WL_R_PHY_NMSE_MDB] = wl_i32(nmse > 1e-9 ? 10.0 * wl_log10(nmse) * 1000.0 : 0.0);
        words[WL_R_PHY_SNR_EST_MDB] = wl_i32(snr * 1000.0);
        words[WL_R_PHY_RATE_MILLI] = wl_clamp_u32(ph->rate_n > 0 ?
            ph->rate_acc / (double)ph->rate_n * 1000.0 : 0.0);
        words[WL_R_PHY_FFT_OPS] = (uint32_t)ph->fft_ops;
        words[WL_R_PHY_LDPC_OPS] = (uint32_t)ph->ldpc_ops;
        words[WL_R_PHY_LINKS] = (uint32_t)links;
        words[WL_R_PHY_PRB_MILLI] = wl_clamp_u32(links > 0 ?
            (double)ph->prb_sum / (double)links * 1000.0 : 0.0);
        words[WL_R_PHY_LDPC_ITERS] = (uint32_t)ph->ldpc_iters;
    }

    /* UE 区固定 16 槽展开：槽内偏移全部是编译期常量，未使用的槽写 0，
     * 与原先只写 n_ue 个槽的逐字结果保持一致。 */
    WL_RESULT_UE_ENTRY(0);  WL_RESULT_UE_ENTRY(1);  WL_RESULT_UE_ENTRY(2);
    WL_RESULT_UE_ENTRY(3);  WL_RESULT_UE_ENTRY(4);  WL_RESULT_UE_ENTRY(5);
    WL_RESULT_UE_ENTRY(6);  WL_RESULT_UE_ENTRY(7);  WL_RESULT_UE_ENTRY(8);
    WL_RESULT_UE_ENTRY(9);  WL_RESULT_UE_ENTRY(10); WL_RESULT_UE_ENTRY(11);
    WL_RESULT_UE_ENTRY(12); WL_RESULT_UE_ENTRY(13); WL_RESULT_UE_ENTRY(14);
    WL_RESULT_UE_ENTRY(15);

    /* ---- v5 CLASS 段：按 UE 的 traffic_class 汇总（单维时 Σ == 聚合 DL bits） ---- */
    {
        uint64_t cb[3] = {0, 0, 0};
        int64_t ctb[3] = {0, 0, 0}, cnk[3] = {0, 0, 0}, cln[3] = {0, 0, 0};
        double clat[3] = {0, 0, 0}, cq[3] = {0, 0, 0};
        int cl, base, ui;
        for (ui = 0; ui < s->n_ue; ui++) {
            const wl_ue *u = &s->ues[ui];
            cl = u->traffic_class;
            if (cl < 0 || cl > 2) cl = 0;
            cb[cl] += u->dl_bits;
            ctb[cl] += u->dl_tbs;
            cnk[cl] += u->dl_nack;
            cln[cl] += u->dl_lat_n;
            clat[cl] += u->dl_lat_sum;
            cq[cl] += u->dl_queue;
        }
        for (cl = 0; cl < 3; cl++) {
            base = WL_R_CLASS_OFFSET + cl * WL_R_CLASS_STRIDE;
            wl_put_u64(words, base + WL_R_CLASS_EMBB_BITS_LO, cb[cl]);
            words[base + WL_R_CLASS_EMBB_LAT_MSLOT] = cln[cl] > 0 ?
                wl_clamp_u32(clat[cl] / (double)cln[cl] * 1000.0) : 0;
            words[base + WL_R_CLASS_EMBB_QUEUE_BITS] = wl_clamp_u32(cq[cl]);
            words[base + WL_R_CLASS_EMBB_TB] = (uint32_t)ctb[cl];
            words[base + WL_R_CLASS_EMBB_NACK] = (uint32_t)cnk[cl];
        }
    }

    /* ---- v5 CC 段：每载波 bits 与 PHY 工作量（Σ bits == DL bits） ---- */
    {
        int cci;
        for (cci = 0; cci < WL_MAX_CARRIER; cci++) {
            int base = WL_R_CC_OFFSET + cci * WL_R_CC_STRIDE;
            wl_put_u64(words, base + WL_R_CC0_BITS_LO, s->cc_bits[cci]);
            words[base + WL_R_CC0_FFT_OPS] = (uint32_t)s->cc_fft_ops[cci];
            words[base + WL_R_CC0_LDPC_OPS] = (uint32_t)s->cc_ldpc_ops[cci];
            words[base + WL_R_CC0_LINKS] = (uint32_t)s->cc_links[cci];
        }
    }

    /* ---- v5 CELL 段：本小区 bits + 邻区干扰强度/计数 ---- */
    {
        int base = WL_R_CELL_OFFSET;
        wl_put_u64(words, base + WL_R_CELL_OWN_BITS_LO, k->nr_dl_bits);
        words[base + WL_R_CELL_NEIGHBOR_POWER_MILLI] = s->nbr_count > 0 ?
            wl_clamp_u32(s->nbr_power_acc / (double)s->nbr_count * 1000.0) : 0;
        words[base + WL_R_CELL_NEIGHBOR_COUNT] = (uint32_t)s->nbr_count;
    }

    /* ---- v5 LAYER 段：每层 bits（Σ == DL bits）与 PHY 工作量分摊 ---- */
    {
        int l, base;
        uint64_t fft_total = s->phy_ctx.st.fft_ops;
        int nl = s->cfg.rank > 1 ? s->cfg.rank : 1;
        uint64_t ops_each;
        if (nl > WL_MAX_LAYER) nl = WL_MAX_LAYER;
        ops_each = fft_total / (uint64_t)(nl > 0 ? nl : 1);
        for (l = 0; l < WL_MAX_LAYER; l++) {
            base = WL_R_LAYER_OFFSET + l * WL_R_LAYER_STRIDE;
            wl_put_u64(words, base + WL_R_LAYER0_BITS_LO, s->layer_bits[l]);
            if (l < nl)
                words[base + WL_R_LAYER0_PHY_OPS] = (uint32_t)(l + 1 == nl ?
                    fft_total - ops_each * (uint64_t)(nl - 1) : ops_each);
        }
    }
    return WL_RESULT_WORDS;
}

int wl_result_capacity(void)
{
    return WL_RESULT_WORDS;
}

int wl_result_version(void)
{
    return (int)WL_RESULT_VERSION;
}
