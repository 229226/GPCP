/* wl_cli.c —— argv 解析 / preset / 用法
 *
 * 参数表 **一字不差**地沿用改造前 host_main.c 的 if-else 链（保语义），
 * 只有三处变化：
 *   1. 标准格式化输出 -> wl_emit；
 *   2. 落点参数（--result/--heavy-result/--json）由平台摘除，程序不再认识它们；
 *   3. 返回值改为 WL_CLI_*，让主流程统一决定退出码（便于单元测试与 --repeat 语义统一）。
 *
 * 注意：atoi/atof/strcmp 属"纯计算"型 libc 函数，数值解析必须与宿主 libc
 * 逐位一致（否则 --phy-rate-cap 0.19 这类参数会解析成不同 double，
 * 结果字随之漂移），因此这里保留它们；本层严禁任何 stdio/文件/时间 I/O。
 */
#include "wl_cli.h"

#include <stdlib.h>
#include <string.h>

#include "wl_emit.h"

static int on_off(const char *s)
{
    return s != 0 && (strcmp(s, "on") == 0 || strcmp(s, "1") == 0 ||
                      strcmp(s, "true") == 0);
}

static int heavy_mask(const char *v)
{
    if (strcmp(v, "fft") == 0) return WL_HEAVY_FFT;
    if (strcmp(v, "ldpc") == 0) return WL_HEAVY_LDPC;
    if (strcmp(v, "mimo") == 0) return WL_HEAVY_MIMO;
    return 0;   /* all */
}

static int traffic_profile_of(const char *v, int *out)
{
    if (strcmp(v, "full") == 0) { *out = WL_TRAFFIC_FULL_BUFFER; return 0; }
    if (strcmp(v, "poisson") == 0) { *out = WL_TRAFFIC_POISSON; return 0; }
    if (strcmp(v, "onoff") == 0 || strcmp(v, "on-off") == 0) {
        *out = WL_TRAFFIC_ON_OFF;
        return 0;
    }
    if (strcmp(v, "mix") == 0) { *out = WL_TRAFFIC_MIX; return 0; }
    return -1;
}

static int channel_model_of(const char *v, int *out)
{
    if (strcmp(v, "simplified") == 0) { *out = WL_CH_SIMPLIFIED; return 0; }
    if (strcmp(v, "tdl-a") == 0 || strcmp(v, "tdl_a") == 0) { *out = WL_CH_TDL_A; return 0; }
    if (strcmp(v, "tdl-b") == 0 || strcmp(v, "tdl_b") == 0) { *out = WL_CH_TDL_B; return 0; }
    if (strcmp(v, "tdl-c") == 0 || strcmp(v, "tdl_c") == 0) { *out = WL_CH_TDL_C; return 0; }
    return -1;
}

/* combo 真实工作点（架构研究用）：MIX 业务 + QoS + RLC/PDCP + 前传 +
 * TDL 信道 + 邻区干扰 + CA + 大规模 MIMO 一次叠加。三档只拉开规模：
 *   combo-s: 1 载波 × 1 小区 × 2x2(rank2) × 100 slot —— host 秒级~十几秒
 *   combo-m: 2 载波 × 2 小区 × 2x2(rank2) × 100 slot —— 约 2~3 倍
 *   combo-l: 3 载波 × 3 小区 × 4x4(rank4) × 50 slot  —— 最重，几分钟内
 * 载波 × 小区 × rank × UE 是乘法关系，大档收敛 slots 控制总计算量。 */
static void combo_common(wl_config *c)
{
    c->n_ue = 8;
    c->nr_prb = 51;
    /* 三类 MIX：eMBB 持续 + URLLC 小包 + mMTC 稀疏到达 */
    c->traffic_profile = WL_TRAFFIC_MIX;
    c->mix_embb_pct = 34;
    c->mix_urllc_pct = 33;
    c->mix_mmtc_pct = 33;
    c->urllc_bits_per_slot = 1200.0;
    c->mmtc_bits_per_slot = 2000.0;
    c->mmtc_arrival_p = 0.5;
    /* QoS 加权调度 + RLC AM 重传/分段 + PDCP 排队时延 */
    c->qos_profile = 1;
    c->rlc_arq = 1;
    c->pdcp_queue = 0.5;
    /* 前传 eCPRI 开销：16 bit I/Q、0.25 ms RTT */
    c->fronthaul = 1;
    c->fh_quant_bits = 16;
    c->fh_rtt_ms = 0.25;
}

/* preset 在参数流中出现时立即套用，后续显式参数仍可覆盖。 */
static void apply_preset(wl_config *c, const char *name)
{
    if (strcmp(name, "overload") == 0) {
        c->n_ue = 16;
        c->dl_bits_per_slot = 12000.0;
        c->ul_arrival_p = 0.35;
        c->coreset_rb = 16;
        c->wifi_sta = 8;
        c->wifi_shared_band = 1;
    } else if (strcmp(name, "cell-edge") == 0) {
        c->speed_kmh = 30.0;
        c->delay_spread_ns = 1500.0;
        c->mismatch_db = 4.0;
        c->ul_loss_db = 6.0;
        c->ul_target_sinr_db = 12.0;
    } else if (strcmp(name, "high-mobility") == 0) {
        c->speed_kmh = 120.0;
        c->delay_spread_ns = 1000.0;
        c->cqi_delay_slots = 8;
        c->coherence_slots = 4;
    } else if (strcmp(name, "phy-heavy") == 0) {
        c->phy.enable = 1;
        c->phy.max_prb = 8;
        c->phy.target_coded = 4096;
    } else if (strcmp(name, "nr-full") == 0) {
        /* NR FR1 满带宽工作点：273 PRB / 4096 点 FFT / LDPC BG2。
         * rate_cap=0.19 是 BG2/Zc=80 在 80 个码块容量下的合法码率窗口
         * （TB 信息上限 62056 bits），属工作点定义而非运行时截断。 */
        c->nr_prb = WL_PHY_MAX_PRB;
        c->coreset_rb = 48;
        c->rbg_size = 8;
        c->n_ue = 1;
        c->phy.enable = 1;
        c->phy.max_prb = WL_PHY_MAX_PRB;
        c->phy.fixed_prb = WL_PHY_MAX_PRB;
        c->phy.target_coded = 0;
        c->phy.rate_cap = 0.19;
        c->phy.n_sym = 14;
        c->phy.ce_mode = 1;
    } else if (strcmp(name, "traffic-poisson") == 0) {
        c->traffic_profile = WL_TRAFFIC_POISSON;
    } else if (strcmp(name, "traffic-onoff") == 0) {
        c->traffic_profile = WL_TRAFFIC_ON_OFF;
    } else if (strcmp(name, "traffic-mix") == 0) {
        c->traffic_profile = WL_TRAFFIC_MIX;
    } else if (strcmp(name, "channel-tdl-a") == 0) {
        c->channel_model = WL_CH_TDL_A;
    } else if (strcmp(name, "channel-tdl-b") == 0) {
        c->channel_model = WL_CH_TDL_B;
    } else if (strcmp(name, "channel-tdl-c") == 0) {
        c->channel_model = WL_CH_TDL_C;
    } else if (strcmp(name, "interference-mild") == 0) {
        c->phy.interference_ratio_lin = 0.5;
        c->phy.irc_mode = 0;
    } else if (strcmp(name, "interference-strong-irc") == 0) {
        c->phy.interference_ratio_lin = 2.0;
        c->phy.irc_mode = 1;
    } else if (strcmp(name, "multi-cell-2") == 0) {
        c->n_cells = 2;
        c->cell_isolation_db = 6.0;
        c->neighbor_load_var = 0.5;     /* 邻区负载逐 slot 起伏（B2 加厚） */
    } else if (strcmp(name, "multi-cell-3") == 0) {
        c->n_cells = 3;
        c->cell_isolation_db = 6.0;
        c->neighbor_load_var = 0.5;
    } else if (strcmp(name, "qos-mix") == 0) {
        c->qos_profile = 1;
        c->traffic_profile = WL_TRAFFIC_MIX;
        /* 三类各 1/3，保证小规模 UE 集合里也有 URLLC/eMBB/mMTC 对比。
         * URLLC/mMTC 给持续负载，使 QoS 的资源再分配在时延/队列上可观测。 */
        c->mix_embb_pct = 34;
        c->mix_urllc_pct = 33;
        c->mix_mmtc_pct = 33;
        c->urllc_bits_per_slot = 1200.0;
        c->mmtc_bits_per_slot = 2000.0;
        c->mmtc_arrival_p = 0.5;
    } else if (strcmp(name, "rlc-pdcp") == 0) {
        c->rlc_arq = 1;
        c->pdcp_queue = 0.5;
        c->traffic_profile = WL_TRAFFIC_MIX;
    } else if (strcmp(name, "fronthaul") == 0) {
        c->fronthaul = 1;
        c->fh_quant_bits = 16;
        c->fh_rtt_ms = 0.25;
    } else if (strcmp(name, "ca-2cc") == 0) {
        c->carrier_count = 2;
    } else if (strcmp(name, "ca-3cc") == 0) {
        c->carrier_count = 3;
    } else if (strcmp(name, "mimo-2x2") == 0) {
        c->n_tx_ant = 2;
        c->n_rx_ant = 2;
        c->rank = 2;
    } else if (strcmp(name, "mimo-4x4") == 0) {
        c->n_tx_ant = 4;
        c->n_rx_ant = 4;
        c->rank = 4;
    } else if (strcmp(name, "combo-s") == 0) {
        combo_common(c);
        c->slots = 100;
        c->carrier_count = 1;
        c->n_cells = 1;
        c->cell_isolation_db = 20.0;
        c->neighbor_load_pct = 60.0;
        c->neighbor_load_var = 0.5;
        c->channel_model = WL_CH_TDL_A;
        c->phy.interference_ratio_lin = 0.5;
        c->phy.irc_mode = 0;
        c->n_tx_ant = 2;
        c->n_rx_ant = 2;
        c->rank = 2;
    } else if (strcmp(name, "combo-m") == 0) {
        combo_common(c);
        c->slots = 100;
        c->carrier_count = 2;
        c->n_cells = 2;
        c->cell_isolation_db = 12.0;
        c->neighbor_load_pct = 80.0;
        c->neighbor_load_var = 0.5;
        c->channel_model = WL_CH_TDL_B;
        c->phy.interference_ratio_lin = 1.0;
        c->phy.irc_mode = 0;
        c->n_tx_ant = 2;
        c->n_rx_ant = 2;
        c->rank = 2;
    } else if (strcmp(name, "combo-l") == 0) {
        combo_common(c);
        c->slots = 50;
        c->carrier_count = 3;
        c->n_cells = 3;
        c->cell_isolation_db = 6.0;
        c->neighbor_load_pct = 100.0;
        c->neighbor_load_var = 0.5;
        c->channel_model = WL_CH_TDL_C;
        c->phy.interference_ratio_lin = 1.5;
        c->phy.irc_mode = 0;
        c->n_tx_ant = 4;
        c->n_rx_ant = 4;
        c->rank = 4;
    }
    /* default 或未知名字：不改变任何参数 */
}

void wl_cli_usage(void)
{
    wl_emit_str(
        "wlbench —— 独立通用无线协议 benchmark\n"
        "用法: wlbench_host [选项]\n\n"
        "[场景]\n"
        "  --scenario mixed|nr-only      场景（默认 mixed；nr-only 关闭 WiFi）\n"
        "  --preset NAME                 default|overload|cell-edge|high-mobility|phy-heavy|nr-full|traffic-poisson|traffic-onoff|traffic-mix|channel-tdl-a|channel-tdl-b|channel-tdl-c|interference-mild|interference-strong-irc|multi-cell-2|multi-cell-3|ca-2cc|ca-3cc|mimo-2x2|mimo-4x4|qos-mix|rlc-pdcp|fronthaul|combo-s|combo-m|combo-l\n"
        "                                出现即套用，后续显式参数覆盖\n"
        "  --lite                        轻量工作点（6 PRB × 2 slot，优先于其它参数）\n"
        "  --smoke                       极小工作点（1 PRB × 1 slot，LDPC 迭代 1，优先于其它参数）\n"
        "  --slots N --ues N --seed N    时隙数 / UE 数 / 随机种子\n\n"
        "[规模]\n"
        "  --nr-prb N --slot-ms F --lte-prb N --wifi-sta N\n"
        "  --carriers N                  载波数（CA，1..3，默认 1）\n"
        "  --wifi-shared on|off --carrier-ghz F\n\n"
        "[传播]\n"
        "  --channel simplified|tdl-a|tdl-b|tdl-c  信道模型（默认 simplified）\n"
        "  --speed-kmh F --delay-spread NS --coherence N --cqi-delay N\n\n"
        "[调度]\n"
        "  --coreset-rb N --coreset-sym N --rbg-size N --layers N\n"
        "  --rank N --tx-ant N --rx-ant N  大规模 MIMO：固定层数/天线数（默认 1/1/1）\n"
        "  --mimo-loss-db F --sinr-map eesm|lin --olla on|off --mismatch-db F\n"
        "  --ul-pc on|off --ul-loss-db F --ul-target F\n"
        "  --qos N                       >0 启用按业务类的 QoS 加权调度（URLLC>eMBB>mMTC）\n\n"
        "[业务]\n"
        "  --traffic full|poisson|onoff|mix 到达模型（默认 full = 旧 full-buffer 行为）\n"
        "  --dl-bits N --ul-p F --ul-bits N\n"
        "  --rlc-arq 0|1                 启用 RLC AM 重传/分段近似（默认 0）\n"
        "  --pdcp-queue F                PDCP/RLC 排队时延系数（queue/rate 计入 lat，默认 0）\n"
        "  --fronthaul 0|1               启用前传 eCPRI 开销近似（默认 0）\n"
        "  --fh-quant N                  eCPRI I/Q 量化位宽（默认 16）\n"
        "  --fh-rtt F                    前传时延 ms（默认 0.25）\n\n"
        "[PHY]\n"
        "  --phy on|off --phy-prb N --phy-bits N --phy-ce 0|1\n"
        "  --phy-fixed-prb N             固定带宽工作点（NR 满带宽用 273）\n"
        "  --phy-rate-cap F              码率上限（LDPC 码块容量约束，0 = 不限）\n"
        "  --phy-scs KHZ --phy-sym N\n"
        "  --phy-interference F          干扰/噪声功率比（线性，>=0，默认 0）\n"
        "  --phy-irc 0|1                0 = 不抑制，1 = 干扰感知抑制\n"
        "  --cells N                     同频邻区数（默认 1 = 单小区）\n"
        "  --cell-isolation F            邻区隔离/衰减 dB（默认 40）\n"
        "  --cell-load F                 邻区负载百分比 0..100（默认 100）\n"
        "  --cell-load-var F             邻区负载逐 slot 起伏幅度 0..1（默认 0 = 固定）\n\n"
        "[分项]\n"
        "  --heavy on|off --heavy-only all|fft|ldpc|mimo\n"
        "  --heavy-fft N --heavy-ldpc N --heavy-iter N\n"
        "  --heavy-schedule layered|flooding --heavy-ldpc-snr F\n"
        "  --heavy-mimo-snr F --heavy-mimo-trials N\n"
        "  --heavy-mimo-nrx N --heavy-mimo-ntx N\n\n"
        "[输出]\n"
        "  --result FILE --heavy-result FILE --quiet --json FILE --repeat N\n"
        "  --bench-rx N                  单链路 prepare+RX 重复 N 次并报耗时\n"
        "  --help|-h\n");
}

int wl_cli_parse(int argc, char **argv, wl_cli *o)
{
    wl_config *c;
    wl_heavy_cfg *hc;
    int run;
    int lite = 0;
    int smoke = 0;

    if (o == 0) return WL_CLI_ERR;
    c = &o->cfg;
    hc = &o->hc;

    wl_config_default(c);
    wl_heavy_default_config(hc);
    o->quiet = 0;
    o->repeat = 1;
    o->bench_rx = 0;
    o->heavy = 0;

    for (run = 1; run < argc; run++) {
        const char *k = argv[run];
        const char *v = (run + 1 < argc) ? argv[run + 1] : 0;

        if (strcmp(k, "--help") == 0 || strcmp(k, "-h") == 0) return WL_CLI_HELP;
        if (strcmp(k, "--quiet") == 0) { o->quiet = 1; continue; }
        if (strcmp(k, "--lite") == 0) { lite = 1; continue; }
        if (strcmp(k, "--smoke") == 0) { smoke = 1; continue; }
        if (v == 0) {
            wl_emit_str("缺少参数值: ");
            wl_emit_str(k);
            wl_emit_nl();
            return WL_CLI_ERR;
        }

        if (strcmp(k, "--preset") == 0) {
            apply_preset(c, v);
        } else if (strcmp(k, "--scenario") == 0) {
            if (strcmp(v, "nr-only") == 0) {
                c->scenario_mixed = 0;
                c->wifi_sta = 0;
            } else {
                c->scenario_mixed = 1;
            }
        } else if (strcmp(k, "--slots") == 0) {
            c->slots = atoi(v);
        } else if (strcmp(k, "--ues") == 0) {
            c->n_ue = atoi(v);
        } else if (strcmp(k, "--seed") == 0) {
            c->seed = atoi(v);
            hc->seed = c->seed;
        } else if (strcmp(k, "--nr-prb") == 0) {
            c->nr_prb = atoi(v);
        } else if (strcmp(k, "--carriers") == 0) {
            c->carrier_count = atoi(v);
        } else if (strcmp(k, "--slot-ms") == 0) {
            c->slot_ms = atof(v);
        } else if (strcmp(k, "--lte-prb") == 0) {
            c->lte_prb = atoi(v);
        } else if (strcmp(k, "--wifi-sta") == 0) {
            c->wifi_sta = atoi(v);
        } else if (strcmp(k, "--wifi-shared") == 0) {
            c->wifi_shared_band = on_off(v);
        } else if (strcmp(k, "--carrier-ghz") == 0) {
            c->carrier_ghz = atof(v);
        } else if (strcmp(k, "--speed-kmh") == 0) {
            c->speed_kmh = atof(v);
        } else if (strcmp(k, "--channel") == 0) {
            int model;
            if (channel_model_of(v, &model) != 0) {
                wl_emit_str("wlbench: --channel must be simplified|tdl-a|tdl-b|tdl-c\n");
                return WL_CLI_ERR;
            }
            c->channel_model = model;
        } else if (strcmp(k, "--delay-spread") == 0) {
            c->delay_spread_ns = atof(v);
        } else if (strcmp(k, "--coherence") == 0) {
            c->coherence_slots = atoi(v);
        } else if (strcmp(k, "--cqi-delay") == 0) {
            c->cqi_delay_slots = atoi(v);
        } else if (strcmp(k, "--coreset-rb") == 0) {
            c->coreset_rb = atoi(v);
        } else if (strcmp(k, "--coreset-sym") == 0) {
            c->coreset_sym = atoi(v);
        } else if (strcmp(k, "--rbg-size") == 0) {
            c->rbg_size = atoi(v);
        } else if (strcmp(k, "--layers") == 0) {
            c->max_layers = atoi(v);
        } else if (strcmp(k, "--rank") == 0) {
            c->rank = atoi(v);
        } else if (strcmp(k, "--tx-ant") == 0) {
            c->n_tx_ant = atoi(v);
        } else if (strcmp(k, "--rx-ant") == 0) {
            c->n_rx_ant = atoi(v);
        } else if (strcmp(k, "--mimo-loss-db") == 0) {
            c->mimo_layer_loss_db = atof(v);
        } else if (strcmp(k, "--sinr-map") == 0) {
            c->sinr_map_lin = strcmp(v, "lin") == 0;
        } else if (strcmp(k, "--olla") == 0) {
            c->olla = on_off(v);
        } else if (strcmp(k, "--mismatch-db") == 0) {
            c->mismatch_db = atof(v);
        } else if (strcmp(k, "--ul-pc") == 0) {
            c->ul_pc = on_off(v);
        } else if (strcmp(k, "--ul-loss-db") == 0) {
            c->ul_loss_db = atof(v);
        } else if (strcmp(k, "--ul-target") == 0) {
            c->ul_target_sinr_db = atof(v);
        } else if (strcmp(k, "--dl-bits") == 0) {
            c->dl_bits_per_slot = atof(v);
        } else if (strcmp(k, "--traffic") == 0) {
            int prof;
            if (traffic_profile_of(v, &prof) != 0) {
                wl_emit_str("wlbench: --traffic must be full|poisson|onoff|mix\n");
                return WL_CLI_ERR;
            }
            c->traffic_profile = prof;
        } else if (strcmp(k, "--ul-p") == 0) {
            c->ul_arrival_p = atof(v);
        } else if (strcmp(k, "--ul-bits") == 0) {
            c->ul_bits = atof(v);
        } else if (strcmp(k, "--qos") == 0) {
            c->qos_profile = atoi(v);
        } else if (strcmp(k, "--rlc-arq") == 0) {
            c->rlc_arq = atoi(v);
        } else if (strcmp(k, "--pdcp-queue") == 0) {
            c->pdcp_queue = atof(v);
        } else if (strcmp(k, "--fronthaul") == 0) {
            c->fronthaul = atoi(v);
        } else if (strcmp(k, "--fh-quant") == 0) {
            c->fh_quant_bits = atoi(v);
        } else if (strcmp(k, "--fh-rtt") == 0) {
            c->fh_rtt_ms = atof(v);
        } else if (strcmp(k, "--cells") == 0) {
            c->n_cells = atoi(v);
        } else if (strcmp(k, "--cell-isolation") == 0) {
            c->cell_isolation_db = atof(v);
        } else if (strcmp(k, "--cell-load") == 0) {
            c->neighbor_load_pct = atof(v);
        } else if (strcmp(k, "--cell-load-var") == 0) {
            c->neighbor_load_var = atof(v);
        } else if (strcmp(k, "--phy") == 0) {
            c->phy.enable = on_off(v);
        } else if (strcmp(k, "--phy-prb") == 0) {
            c->phy.max_prb = atoi(v);
        } else if (strcmp(k, "--phy-fixed-prb") == 0) {
            c->phy.fixed_prb = atoi(v);
        } else if (strcmp(k, "--phy-rate-cap") == 0) {
            c->phy.rate_cap = atof(v);
        } else if (strcmp(k, "--phy-bits") == 0) {
            c->phy.target_coded = atoi(v);
        } else if (strcmp(k, "--phy-ce") == 0) {
            c->phy.ce_mode = atoi(v);
        } else if (strcmp(k, "--phy-scs") == 0) {
            c->phy.scs_khz = atof(v);
        } else if (strcmp(k, "--phy-sym") == 0) {
            c->phy.n_sym = atoi(v);
        } else if (strcmp(k, "--phy-interference") == 0) {
            c->phy.interference_ratio_lin = atof(v);
        } else if (strcmp(k, "--phy-irc") == 0) {
            c->phy.irc_mode = atoi(v);
        } else if (strcmp(k, "--heavy") == 0) {
            o->heavy = on_off(v);
        } else if (strcmp(k, "--heavy-only") == 0) {
            hc->only_mask = heavy_mask(v);
            o->heavy = 1;
        } else if (strcmp(k, "--heavy-fft") == 0) {
            hc->fft_n = atoi(v);
        } else if (strcmp(k, "--heavy-ldpc") == 0) {
            hc->ldpc_blocks = atoi(v);
        } else if (strcmp(k, "--heavy-iter") == 0) {
            hc->ldpc_iter = atoi(v);
        } else if (strcmp(k, "--heavy-schedule") == 0) {
            hc->ldpc_layered = strcmp(v, "flooding") != 0 && strcmp(v, "0") != 0;
        } else if (strcmp(k, "--heavy-ldpc-snr") == 0) {
            hc->ldpc_snr_db = atof(v);
        } else if (strcmp(k, "--heavy-mimo-snr") == 0) {
            hc->mimo_snr_db = atof(v);
        } else if (strcmp(k, "--heavy-mimo-trials") == 0) {
            hc->mimo_trials = atoi(v);
        } else if (strcmp(k, "--heavy-mimo-nrx") == 0) {
            hc->mimo_nrx = atoi(v);
        } else if (strcmp(k, "--heavy-mimo-ntx") == 0) {
            hc->mimo_ntx = atoi(v);
        } else if (strcmp(k, "--repeat") == 0) {
            o->repeat = atoi(v);
            if (o->repeat < 1) {
                wl_emit_str("wlbench: --repeat must be >= 1\n");
                return WL_CLI_ERR;
            }
        } else if (strcmp(k, "--bench-rx") == 0) {
            o->bench_rx = atoi(v);
            if (o->bench_rx < 1) {
                wl_emit_str("wlbench: --bench-rx must be >= 1\n");
                return WL_CLI_ERR;
            }
        } else {
            wl_emit_str("未知参数: ");
            wl_emit_str(k);
            wl_emit_nl();
            return WL_CLI_ERR;
        }
        run++;
    }

    /* 邻区模型由 PHY 使用：把顶层配置同步到 PHY 副本。 */
    c->phy.n_cells = c->n_cells;
    c->phy.cell_isolation_db = c->cell_isolation_db;
    c->phy.neighbor_load_pct = c->neighbor_load_pct;
    c->phy.neighbor_load_var = c->neighbor_load_var;
    c->phy.slot = 0;            /* 调度路径按 slot 覆盖；bench 固定 0 */

    if (lite) {
        /* lite 轻量工作点（--lite 优先于其它参数）：与 wlbench_cgra --lite 同参，
         * 供宿主/VP/SoC 快速正确性验证与 VP 周期校准。 */
        c->nr_prb = 6;
        c->coreset_rb = 6;
        c->phy.fixed_prb = 6;
        c->phy.max_prb = 6;
        c->n_ue = 1;
        c->slots = 2;
        c->carrier_count = 1;
        c->n_cells = 1;
        c->channel_model = WL_CH_SIMPLIFIED;
        c->seed = 1;
        c->phy.n_cells = c->n_cells;
    }

    if (smoke) {
        /* smoke 极小工作点（--smoke 优先于其它参数，含 --lite）：1 PRB × 1 slot
         * × 1 UE × 1 CC × 1 cell，LDPC 迭代降到 1，供 host/VP/SoC 分钟级快速
         * 验证与周期对照。rbg_size 随带宽收紧（校验要求 RBG 不大于 PRB 数）。 */
        c->nr_prb = 1;
        c->phy.fixed_prb = 1;
        c->phy.max_prb = 1;
        c->coreset_rb = 1;
        c->n_ue = 1;
        c->slots = 1;
        c->carrier_count = 1;
        c->n_cells = 1;
        c->channel_model = WL_CH_SIMPLIFIED;
        c->phy.ldpc_iter = 1;
        c->seed = 1;
        c->phy.n_cells = c->n_cells;
        c->rbg_size = 1;
    }

    {
        char err[256];
        if (wl_config_validate(c, err, sizeof(err)) != 0) {
            wl_emit_str("配置非法: ");
            wl_emit_str(err);
            wl_emit_nl();
            return WL_CLI_ERR;
        }
    }
    return WL_CLI_OK;
}
