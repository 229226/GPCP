/* wl_report.c —— 结果文本产出（逐字复刻改造前 host_main.c 的输出排版） */
#include "wl_report.h"

#include "wl_am.h"
#include "wl_emit.h"
#include "wl_prog_internal.h"

/* 把 lo/hi 两个字还原成 64 位值（契约定义：lo | hi << 32）。 */
uint64_t wl_rd64(const uint32_t *w, int idx)
{
    return (uint64_t)w[idx] | ((uint64_t)w[idx + 1] << 32);
}

/* ---------------------------------------------------------------- 结果字块 */
void wl_report_result_block(const uint32_t *words)
{
    int i;
    wl_doc_begin(WL_AM_DOC_RESULT);
    wl_emit_str("# wlbench result v");
    wl_emit_u32((uint32_t)wl_result_version());
    wl_emit_str(": index value\n");
    for (i = 0; i < (int)WL_RESULT_WORDS; i++) {
        wl_emit_i32((int32_t)i);
        wl_emit_str(" ");
        wl_emit_u32(words[i]);
        wl_emit_nl();
    }
    wl_doc_end();
}

/* ---------------------------------------------------------------- heavy 块 */
void wl_report_heavy_block(const wl_heavy_cfg *hc, const wl_heavy_stats *hs,
                           const uint32_t *heavy_words)
{
    int i;
    (void)hc;
    (void)hs;
    wl_doc_begin(WL_AM_DOC_HEAVY);
    wl_emit_str("# wlbench heavy result v");
    wl_emit_u32((uint32_t)WL_HEAVY_VERSION);
    wl_emit_nl();
    for (i = 0; i < (int)WL_HEAVY_RESULT_WORDS; i++) {
        wl_emit_i32((int32_t)i);
        wl_emit_str(" ");
        wl_emit_u32(heavy_words[i]);
        wl_emit_nl();
    }
    wl_doc_end();
}

/* ---------------------------------------------------------------- v5 细分段
 * 四个自描述段（CLASS/CC/CELL/LAYER）是 v5 新增的维度拆分；单独成块打印，
 * 不改动任何既有摘要行。维度摘要行只在非默认配置时出现。 */
static const char *const V5_CLASS_NAMES[3] = {"eMBB", "URLLC", "mMTC"};
static const char *const V5_CH_NAMES[4] = {"simplified", "tdl-a", "tdl-b",
                                           "tdl-c"};

static int v5_dim_active(const wl_config *c)
{
    return c->carrier_count > 1 || c->n_cells > 1 || c->rank > 1 ||
           c->channel_model != WL_CH_SIMPLIFIED ||
           c->phy.interference_ratio_lin > 0.0 || c->qos_profile > 0 ||
           c->rlc_arq || c->fronthaul ||
           c->traffic_profile != WL_TRAFFIC_FULL_BUFFER;
}

static void report_v5_sections(const wl_config *c, const uint32_t *words)
{
    int k, i, l;

    wl_emit_str("V5-CLASS  ");
    for (k = 0; k < 3; k++) {
        int base = WL_R_CLASS_OFFSET + k * WL_R_CLASS_STRIDE;
        if (k) wl_emit_str(" | ");
        wl_emit_str(V5_CLASS_NAMES[k]);
        wl_emit_str(" bits ");
        wl_emit_u64(wl_rd64(words, base + WL_R_CLASS_EMBB_BITS_LO));
        wl_emit_str(" lat ");
        wl_emit_fixed((double)words[base + WL_R_CLASS_EMBB_LAT_MSLOT] / 1000.0,
                      2);
        wl_emit_str(" q ");
        wl_emit_u32(words[base + WL_R_CLASS_EMBB_QUEUE_BITS]);
        wl_emit_str(" tb ");
        wl_emit_u32(words[base + WL_R_CLASS_EMBB_TB]);
        wl_emit_str(" nack ");
        wl_emit_u32(words[base + WL_R_CLASS_EMBB_NACK]);
    }
    wl_emit_nl();

    wl_emit_str("V5-CC     ");
    for (i = 0; i < WL_MAX_CARRIER; i++) {
        int base = WL_R_CC_OFFSET + i * WL_R_CC_STRIDE;
        if (i) wl_emit_str(" | ");
        wl_emit_str("cc");
        wl_emit_i32(i);
        wl_emit_str(" bits ");
        wl_emit_u64(wl_rd64(words, base + WL_R_CC0_BITS_LO));
        wl_emit_str(" fft ");
        wl_emit_u32(words[base + WL_R_CC0_FFT_OPS]);
        wl_emit_str(" ldpc ");
        wl_emit_u32(words[base + WL_R_CC0_LDPC_OPS]);
        wl_emit_str(" links ");
        wl_emit_u32(words[base + WL_R_CC0_LINKS]);
    }
    wl_emit_nl();

    wl_emit_str("V5-CELL   own ");
    wl_emit_u64(wl_rd64(words, WL_R_CELL_OFFSET + WL_R_CELL_OWN_BITS_LO));
    wl_emit_str("  nbr_power ");
    wl_emit_fixed((double)words[WL_R_CELL_OFFSET +
                               WL_R_CELL_NEIGHBOR_POWER_MILLI] / 1000.0, 3);
    wl_emit_str("  nbr_cnt ");
    wl_emit_u32(words[WL_R_CELL_OFFSET + WL_R_CELL_NEIGHBOR_COUNT]);
    wl_emit_nl();

    wl_emit_str("V5-LAYER  ");
    for (l = 0; l < WL_MAX_LAYER; l++) {
        int base = WL_R_LAYER_OFFSET + l * WL_R_LAYER_STRIDE;
        if (l) wl_emit_str(" | ");
        wl_emit_str("L");
        wl_emit_i32(l);
        wl_emit_str(" bits ");
        wl_emit_u64(wl_rd64(words, base + WL_R_LAYER0_BITS_LO));
        wl_emit_str(" ops ");
        wl_emit_u32(words[base + WL_R_LAYER0_PHY_OPS]);
    }
    wl_emit_nl();

    if (v5_dim_active(c)) {
        wl_emit_str("V5-DIM    carriers ");
        wl_emit_i32(c->carrier_count);
        wl_emit_str("  cells ");
        wl_emit_i32(c->n_cells);
        wl_emit_str("  mimo ");
        wl_emit_i32(c->n_tx_ant);
        wl_emit_str("x");
        wl_emit_i32(c->n_rx_ant);
        wl_emit_str("/rank");
        wl_emit_i32(c->rank);
        wl_emit_str("  tdl ");
        wl_emit_str(V5_CH_NAMES[c->channel_model >= 0 && c->channel_model <= 3
                                    ? c->channel_model
                                    : 0]);
        wl_emit_str("  interf ");
        wl_emit_fixed(c->phy.interference_ratio_lin, 2);
        wl_emit_str("  qos ");
        wl_emit_i32(c->qos_profile);
        wl_emit_str("  rlc ");
        wl_emit_i32(c->rlc_arq);
        wl_emit_str("/pdcp ");
        wl_emit_fixed(c->pdcp_queue, 2);
        wl_emit_str("  fh ");
        wl_emit_i32(c->fronthaul);
        wl_emit_str("/");
        wl_emit_i32(c->fh_quant_bits);
        wl_emit_str("bit/");
        wl_emit_fixed(c->fh_rtt_ms, 2);
        wl_emit_str("ms");
        wl_emit_nl();
    }
}

/* ---------------------------------------------------------------- 人类摘要 */
void wl_report_summary(const wl_config *c, const uint32_t *words)
{
    double secs = (double)c->slots * c->slot_ms / 1000.0;
    double nr_dl_mbps, nr_ul_mbps, lte_mbps, wifi_mbps;

    if (secs <= 0.0) secs = 1e-9;
    nr_dl_mbps = (double)wl_rd64(words, WL_R_NR_DL_BITS_LO) / secs / 1e6;
    nr_ul_mbps = (double)wl_rd64(words, WL_R_NR_UL_BITS_LO) / secs / 1e6;
    lte_mbps = (double)wl_rd64(words, WL_R_LTE_BITS_LO) / secs / 1e6;
    wifi_mbps = (double)wl_rd64(words, WL_R_WIFI_BITS_LO) / secs / 1e6;

    /* wlbench v%u · %s · %d slots (%g ms) · %d UE · seed %d */
    wl_emit_str("wlbench v");
    wl_emit_u32((uint32_t)wl_result_version());
    wl_emit_str(" · ");
    wl_emit_str(c->scenario_mixed ? "mixed" : "nr-only");
    wl_emit_str(" · ");
    wl_emit_i32((int32_t)c->slots);
    wl_emit_str(" slots (");
    wl_emit_g((double)c->slots * c->slot_ms, 6);
    wl_emit_str(" ms) · ");
    wl_emit_i32((int32_t)c->n_ue);
    wl_emit_str(" UE · seed ");
    wl_emit_i32((int32_t)c->seed);
    wl_emit_nl();

    /* NR   DL %.2f Mb/s  UL %.2f Mb/s  TB %u  NACK %.1f%% (首传 %.1f%%)  重传 %u */
    wl_emit_str("NR   DL ");
    wl_emit_fixed(nr_dl_mbps, 2);
    wl_emit_str(" Mb/s  UL ");
    wl_emit_fixed(nr_ul_mbps, 2);
    wl_emit_str(" Mb/s  TB ");
    wl_emit_u32(words[WL_R_NR_DL_TB]);
    wl_emit_str("  NACK ");
    wl_emit_fixed((double)words[WL_R_NR_NACK_PPM] / 10000.0, 1);
    wl_emit_str("% (首传 ");
    wl_emit_fixed((double)words[WL_R_NR_FIRST_BLER_PPM] / 10000.0, 1);
    wl_emit_str("%)  重传 ");
    wl_emit_u32(words[WL_R_NR_DL_RETX]);
    wl_emit_nl();

    /*      PDCCH %u  SSB %u  SIB1 %u  PRACH %u (成功 %u / 失败 %u) */
    wl_emit_str("     PDCCH ");
    wl_emit_u32(words[WL_R_NR_PDCCH]);
    wl_emit_str("  SSB ");
    wl_emit_u32(words[WL_R_NR_SSB]);
    wl_emit_str("  SIB1 ");
    wl_emit_u32(words[WL_R_NR_SIB1]);
    wl_emit_str("  PRACH ");
    wl_emit_u32(words[WL_R_NR_PRACH]);
    wl_emit_str(" (成功 ");
    wl_emit_u32(words[WL_R_NR_RA_OK]);
    wl_emit_str(" / 失败 ");
    wl_emit_u32(words[WL_R_NR_RA_FAIL]);
    wl_emit_str(")");
    wl_emit_nl();

    /*      队列时延 %.2f slot (最大 %.2f)  公平性 J=%.3f  频选增益 %+.2f%%  CCE 占用 %.1f%% */
    wl_emit_str("     队列时延 ");
    wl_emit_fixed((double)words[WL_R_LAT_MEAN_MSLOT] / 1000.0, 2);
    wl_emit_str(" slot (最大 ");
    wl_emit_fixed((double)words[WL_R_LAT_MAX_MSLOT] / 1000.0, 2);
    wl_emit_str(")  公平性 J=");
    wl_emit_fixed((double)words[WL_R_JAIN_PPM] / 1000000.0, 3);
    wl_emit_str("  频选增益 ");
    wl_emit_fixed_sign((double)(int32_t)words[WL_R_FS_GAIN_PPM] / 10000.0, 2);
    wl_emit_str("%  CCE 占用 ");
    wl_emit_fixed((double)words[WL_R_CCE_UTIL_PPM] / 10000.0, 1);
    wl_emit_str("%");
    wl_emit_nl();

    /*      平均 %.2f 层  OLLA %+.2f dB  信道起伏 %.1f dB */
    wl_emit_str("     平均 ");
    wl_emit_fixed((double)words[WL_R_LAYERS_MEAN_MILLI] / 1000.0, 2);
    wl_emit_str(" 层  OLLA ");
    wl_emit_fixed_sign((double)(int32_t)words[WL_R_OLLA_MEAN_MDB] / 1000.0, 2);
    wl_emit_str(" dB  信道起伏 ");
    wl_emit_fixed((double)(int32_t)words[WL_R_SPREAD_MDB] / 1000.0, 1);
    wl_emit_str(" dB");
    wl_emit_nl();

    /* UL   功控平均偏置 %+.2f dB  gNB 实测 SINR %.2f dB */
    wl_emit_str("UL   功控平均偏置 ");
    wl_emit_fixed_sign((double)(int32_t)words[WL_R_UL_POWER_MEAN_MDB] / 1000.0, 2);
    wl_emit_str(" dB  gNB 实测 SINR ");
    wl_emit_fixed((double)(int32_t)words[WL_R_UL_SINR_MEAN_MDB] / 1000.0, 2);
    wl_emit_str(" dB");
    wl_emit_nl();

    /* LTE  DL %.2f Mb/s  TB %u  NACK %.1f%% */
    wl_emit_str("LTE  DL ");
    wl_emit_fixed(lte_mbps, 2);
    wl_emit_str(" Mb/s  TB ");
    wl_emit_u32(words[WL_R_LTE_TB]);
    wl_emit_str("  NACK ");
    wl_emit_fixed(words[WL_R_LTE_TB] > 0
                      ? (double)words[WL_R_LTE_NACK] /
                            (double)words[WL_R_LTE_TB] * 100.0
                      : 0.0,
                  1);
    wl_emit_str("%");
    wl_emit_nl();

    /* WiFi %.2f Mb/s  尝试 %u  碰撞 %u */
    wl_emit_str("WiFi ");
    wl_emit_fixed(wifi_mbps, 2);
    wl_emit_str(" Mb/s  尝试 ");
    wl_emit_u32(words[WL_R_WIFI_ATT]);
    wl_emit_str("  碰撞 ");
    wl_emit_u32(words[WL_R_WIFI_COLL]);
    wl_emit_nl();

    if (c->phy.enable) {
        /* PHY  链路 %u 条  BLER %.1f%%  解调 %.2e -> 译码 %.2e */
        wl_emit_str("PHY  链路 ");
        wl_emit_u32(words[WL_R_PHY_LINKS]);
        wl_emit_str(" 条  BLER ");
        wl_emit_fixed((double)words[WL_R_PHY_BLER_PPM] / 10000.0, 1);
        wl_emit_str("%  解调 ");
        wl_emit_sci((double)words[WL_R_PHY_RAW_BER_PPM] / 1e6, 2);
        wl_emit_str(" -> 译码 ");
        wl_emit_sci((double)words[WL_R_PHY_POST_BER_PPM] / 1e6, 2);
        wl_emit_nl();

        /*      EVM %.2f dB  CE-NMSE %.2f dB  估计 SNR %.2f dB  码率 %.3f  PRB %.1f */
        wl_emit_str("     EVM ");
        wl_emit_fixed((double)(int32_t)words[WL_R_PHY_EVM_MDB] / 1000.0, 2);
        wl_emit_str(" dB  CE-NMSE ");
        wl_emit_fixed((double)(int32_t)words[WL_R_PHY_NMSE_MDB] / 1000.0, 2);
        wl_emit_str(" dB  估计 SNR ");
        wl_emit_fixed((double)(int32_t)words[WL_R_PHY_SNR_EST_MDB] / 1000.0, 2);
        wl_emit_str(" dB  码率 ");
        wl_emit_fixed((double)words[WL_R_PHY_RATE_MILLI] / 1000.0, 3);
        wl_emit_str("  PRB ");
        wl_emit_fixed((double)words[WL_R_PHY_PRB_MILLI] / 1000.0, 1);
        wl_emit_nl();

        /*      LDPC 迭代 %u  ops %u  FFT 蝶形 %u */
        wl_emit_str("     LDPC 迭代 ");
        wl_emit_u32(words[WL_R_PHY_LDPC_ITERS]);
        wl_emit_str("  ops ");
        wl_emit_u32(words[WL_R_PHY_LDPC_OPS]);
        wl_emit_str("  FFT 蝶形 ");
        wl_emit_u32(words[WL_R_PHY_FFT_OPS]);
        wl_emit_nl();
    }

    /* v5 细分段：始终打印四个维度块；维度摘要行仅非默认配置出现。 */
    report_v5_sections(c, words);

    /* 非默认流量模型才打印：默认 FULL_BUFFER 的摘要逐字节不变。 */
    if (c->traffic_profile != WL_TRAFFIC_FULL_BUFFER) {
        wl_emit_str("TRAFFIC ");
        if (c->traffic_profile == WL_TRAFFIC_POISSON) {
            wl_emit_str("poisson  DL 均值 ");
            wl_emit_fixed(c->poisson_dl_mean, 0);
            wl_emit_str(" bits/slot  UL 均值 ");
            wl_emit_fixed(c->poisson_ul_mean, 0);
            wl_emit_str(" bits/slot");
        } else if (c->traffic_profile == WL_TRAFFIC_ON_OFF) {
            wl_emit_str("on-off  on ");
            wl_emit_i32((int32_t)c->onoff_on_slots);
            wl_emit_str(" / off ");
            wl_emit_i32((int32_t)c->onoff_off_slots);
            wl_emit_str(" slots");
        } else {
            wl_emit_str("mix  eMBB ");
            wl_emit_i32((int32_t)c->mix_embb_pct);
            wl_emit_str("% / URLLC ");
            wl_emit_i32((int32_t)c->mix_urllc_pct);
            wl_emit_str("% / mMTC ");
            wl_emit_i32((int32_t)c->mix_mmtc_pct);
            wl_emit_str("%");
        }
        wl_emit_str("  DL 队列上限 ");
        wl_emit_fixed(c->dl_queue_cap, 0);
        wl_emit_str("  UL 队列上限 ");
        wl_emit_fixed(c->ul_queue_cap, 0);
        wl_emit_nl();
    }

    /* result words: %d  config_hash 0x%08x */
    wl_emit_str("result words: ");
    wl_emit_i32((int32_t)wl_result_capacity());
    wl_emit_str("  config_hash 0x");
    wl_emit_hex(words[WL_R_CONFIG_HASH], 8, 1);
    wl_emit_nl();
}

void wl_report_heavy_summary(const wl_heavy_cfg *hc, const wl_heavy_stats *hs)
{
    /* HEAVY  FFT %d 点  checksum %08x  ops %llu */
    wl_emit_str("HEAVY  FFT ");
    wl_emit_i32((int32_t)hc->fft_n);
    wl_emit_str(" 点  checksum ");
    wl_emit_hex(hs->fft_checksum, 8, 1);
    wl_emit_str("  ops ");
    wl_emit_u64(hs->fft_ops);
    wl_emit_nl();

    /*        LDPC %d 块 × 迭代 %llu（%s）  checksum %08x  误比特 %lld  未收敛 %lld */
    wl_emit_str("       LDPC ");
    wl_emit_i32((int32_t)hc->ldpc_blocks);
    wl_emit_str(" 块 × 迭代 ");
    wl_emit_u64(hs->ldpc_iters);
    wl_emit_str(hc->ldpc_layered ? "（layered）" : "（flooding）");
    wl_emit_str("  checksum ");
    wl_emit_hex(hs->ldpc_checksum, 8, 1);
    wl_emit_str("  误比特 ");
    wl_emit_i64(hs->ldpc_errors);
    wl_emit_str("  未收敛 ");
    wl_emit_i64(hs->ldpc_uncorrected);
    wl_emit_nl();

    /*        MIMO %dx%d 试次 %d  checksum %08x  符号错误 %lld */
    wl_emit_str("       MIMO ");
    wl_emit_i32((int32_t)hc->mimo_nrx);
    wl_emit_str("x");
    wl_emit_i32((int32_t)hc->mimo_ntx);
    wl_emit_str(" 试次 ");
    wl_emit_i32((int32_t)hc->mimo_trials);
    wl_emit_str("  checksum ");
    wl_emit_hex(hs->mimo_checksum, 8, 1);
    wl_emit_str("  符号错误 ");
    wl_emit_i64(hs->mimo_errors);
    wl_emit_nl();
}

/* ---------------------------------------------------------------- JSON 文档 */
void wl_report_json(const wl_config *c, const uint32_t *words)
{
    wl_doc_begin(WL_AM_DOC_JSON);
    wl_emit_str("{\n");
    wl_emit_str("  \"schema\": \"wlbench-summary/1\",\n");
    wl_emit_str("  \"correct\": null,\n");
    wl_emit_str("  \"verdict\": \"UNVERIFIED\",\n");

    wl_emit_str("  \"version\": ");
    wl_emit_i32((int32_t)wl_result_version());
    wl_emit_str(",\n");

    wl_emit_str("  \"words\": ");
    wl_emit_i32((int32_t)wl_result_capacity());
    wl_emit_str(",\n");

    wl_emit_str("  \"seed\": ");
    wl_emit_i32((int32_t)c->seed);
    wl_emit_str(",\n");

    wl_emit_str("  \"slots\": ");
    wl_emit_i32((int32_t)c->slots);
    wl_emit_str(",\n");

    wl_emit_str("  \"scenario\": \"");
    wl_emit_str(c->scenario_mixed ? "mixed" : "nr-only");
    wl_emit_str("\",\n");

    wl_emit_str("  \"nr_dl_bits\": ");
    wl_emit_u64(wl_rd64(words, WL_R_NR_DL_BITS_LO));
    wl_emit_str(",\n");

    wl_emit_str("  \"nr_ul_bits\": ");
    wl_emit_u64(wl_rd64(words, WL_R_NR_UL_BITS_LO));
    wl_emit_str(",\n");

    wl_emit_str("  \"nr_dl_tb\": ");
    wl_emit_u32(words[WL_R_NR_DL_TB]);
    wl_emit_str(",\n");

    wl_emit_str("  \"nr_nack_ppm\": ");
    wl_emit_u32(words[WL_R_NR_NACK_PPM]);
    wl_emit_str(",\n");

    wl_emit_str("  \"phy_bler_ppm\": ");
    wl_emit_u32(words[WL_R_PHY_BLER_PPM]);
    wl_emit_str(",\n");

    wl_emit_str("  \"config_hash\": \"");
    wl_emit_hex(words[WL_R_CONFIG_HASH], 8, 1);
    wl_emit_str("\"\n");

    wl_emit_str("}\n");
    wl_doc_end();
}
