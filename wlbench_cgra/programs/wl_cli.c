/* wl_cli.c —— default-only 参数解析（变体契约面）
 *
 * 变体只保留 default 主链路 + 阶段 A/B 的确定性维度，argv 面因此收敛为：
 *   --preset default            旧主链路
 *   --preset traffic-… / channel-… / interference-…  阶段 A 维度
 *   --preset ca-2cc|ca-3cc      阶段 B1 载波聚合（2/3 载波）
 *   --preset mimo-2x2|mimo-4x4  阶段 B3 固定 2/4 层（每层独立 PHY 链路）
 *   --slots N --seed N          时隙数与随机种子（golden 固定 200 / 1）
 *   --carriers N                载波数（1..3，默认 1）
 *   --rank N --tx-ant N --rx-ant N  固定层数/天线数（默认 1/1/1）
 *   --result FILE --json FILE   落点参数：由平台层（am/host）摘除并落盘，
 *                               程序层不碰文件，这里只消费其值以保持一致
 *   --quiet                     抑制摘要输出（golden 重算与对账脚本使用）
 *   --lite                      轻量工作点（6 PRB/1 UE/2 slot/1cc/1cell/simplified）；
 *                               无值开关，与 --preset 互斥且优先
 *   --smoke                     冒烟工作点（1 PRB/1 UE/1 slot/1cc/1cell/simplified，
 *                               ldpc_iter=1）；无值开关，优先于 --lite/--preset
 *   --help | -h
 * 任何其它参数（场景/调度/PHY 其它开关/重负载）都判错，让变体不会暗含
 * 未被构建覆盖的路径。
 *
 * 与源仓一致：atoi/strcmp 属纯计算型 libc，数值解析必须与宿主 libc 逐位一致，
 * 因此保留；本层严禁任何 stdio/文件/时间 I/O。
 */
#include "wl_cli.h"

#include <stdlib.h>
#include <string.h>

#include "wl_emit.h"

static void err_unknown(const char *k)
{
    wl_emit_str("未知参数（变体只支持 default 主链路）: ");
    wl_emit_str(k);
    wl_emit_nl();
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
 *   combo-s: 1 载波 × 1 小区 × 2x2(rank2) × 100 slot
 *   combo-m: 2 载波 × 2 小区 × 2x2(rank2) × 100 slot
 *   combo-l: 3 载波 × 3 小区 × 4x4(rank4) × 50 slot  —— 最重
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

void wl_cli_usage(void)
{
    wl_emit_str(
        "wlbench_cgra —— wlbench 的 default 主链路变体（cgracc 下沉验证）\n"
        "用法: wlbench_cgra_host [选项]\n\n"
        "[参数]\n"
        "  --preset default              唯一支持的旧 preset（保持 FULL_BUFFER 旧行为）\n"
        "  --preset traffic-poisson     泊松到达模型\n"
        "  --preset traffic-onoff       ON-OFF 突发模型\n"
        "  --preset traffic-mix         eMBB/URLLC/mMTC 混合模型\n"
        "  --preset channel-tdl-a       23 tap TDL-A 信道近似\n"
        "  --preset channel-tdl-b       23 tap TDL-B 信道近似\n"
        "  --preset channel-tdl-c       24 tap TDL-C 信道近似\n"
        "  --preset interference-mild           干扰/噪声比 0.5，不抑制\n"
        "  --preset interference-strong-irc     干扰/噪声比 2.0，干扰感知抑制\n"
        "  --preset ca-2cc|ca-3cc       载波聚合：2/3 载波（各载波独立 PHY/调度）\n"
        "  --preset mimo-2x2|mimo-4x4   大规模 MIMO：固定 2/4 层（每层独立 PHY 链路）\n"
        "  --preset multi-cell-2|multi-cell-3  同频邻区数 2/3（隔离 6 dB，邻区负载逐 slot 起伏）\n"
        "  --preset combo-s|combo-m|combo-l  工作点组合：MIX+QoS+RLC/PDCP+前传+TDL+邻区+CA+MIMO\n"
        "                                s=1cc×1cell×2x2×100slot, m=2cc×2cell×2x2×100slot,\n"
        "                                l=3cc×3cell×4x4×50slot（最重，耗时数分钟）\n"
        "  --traffic full|poisson|onoff|mix 到达模型（默认 full）\n"
        "  --channel simplified|tdl-a|tdl-b|tdl-c 信道模型（默认 simplified）\n"
        "  --qos N                      >0 启用按业务类的 QoS 加权调度（URLLC>eMBB>mMTC）\n"
        "  --rlc-arq 0|1                启用 RLC AM 重传/分段近似（默认 0）\n"
        "  --pdcp-queue F               PDCP/RLC 排队时延系数（>=0，默认 0）\n"
        "  --fronthaul 0|1              启用前传 eCPRI 开销近似（默认 0）\n"
        "  --fh-quant N                 eCPRI 每 RE I/Q 量化位宽 1..32（默认 16）\n"
        "  --fh-rtt F                   前传时延 ms（>=0，默认 0.25）\n"
        "  --carriers N                  载波数（1..3，默认 1）\n"
        "  --rank N --tx-ant N --rx-ant N 固定层数/天线数（默认 1/1/1）\n"
        "  --slots N                     时隙数（默认 500；golden 用 200）\n"
        "  --seed N                      随机种子（默认 1）\n"
        "  --lite                        轻量工作点：6 PRB/1 UE/2 slot/1 载波/1 小区/\n"
        "                                simplified，seed=1（与 --preset 互斥，优先）\n"
        "  --smoke                       冒烟工作点：1 PRB/1 UE/1 slot/1 载波/1 小区/\n"
        "                                simplified，ldpc_iter=1（优先于 --lite）\n\n"
        "[输出]\n"
        "  --result FILE                 结果字块落点（平台层摘除并落盘）\n"
        "  --json FILE                   JSON 摘要落点（平台层摘除并落盘）\n"
        "  --help|-h                     本帮助\n\n"
        "场景/传播/调度/PHY/重负载参数在变体中不可用。\n");
}

int wl_cli_parse(int argc, char **argv, wl_cli *o)
{
    wl_config *c;
    int run;
    int lite = 0;
    int smoke = 0;

    if (o == 0) return WL_CLI_ERR;
    c = &o->cfg;

    wl_config_default(c);
    /* 变体不跑重负载：hc 只占位（结构由 wl_cli.h 固定），不初始化任何算子参数。 */
    memset(&o->hc, 0, sizeof(o->hc));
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
            if (strcmp(v, "default") == 0) {
                /* 保持 FULL_BUFFER 旧行为 */
            } else if (strcmp(v, "traffic-poisson") == 0) {
                c->traffic_profile = WL_TRAFFIC_POISSON;
            } else if (strcmp(v, "traffic-onoff") == 0) {
                c->traffic_profile = WL_TRAFFIC_ON_OFF;
            } else if (strcmp(v, "traffic-mix") == 0) {
                c->traffic_profile = WL_TRAFFIC_MIX;
            } else if (strcmp(v, "channel-tdl-a") == 0) {
                c->channel_model = WL_CH_TDL_A;
            } else if (strcmp(v, "channel-tdl-b") == 0) {
                c->channel_model = WL_CH_TDL_B;
            } else if (strcmp(v, "channel-tdl-c") == 0) {
                c->channel_model = WL_CH_TDL_C;
            } else if (strcmp(v, "interference-mild") == 0) {
                c->phy.interference_ratio_lin = 0.5;
                c->phy.irc_mode = 0;
            } else if (strcmp(v, "interference-strong-irc") == 0) {
                c->phy.interference_ratio_lin = 2.0;
                c->phy.irc_mode = 1;
            } else if (strcmp(v, "multi-cell-2") == 0) {
                c->n_cells = 2;
                c->cell_isolation_db = 6.0;
                c->neighbor_load_var = 0.5;     /* 邻区负载逐 slot 起伏（B2 加厚） */
            } else if (strcmp(v, "multi-cell-3") == 0) {
                c->n_cells = 3;
                c->cell_isolation_db = 6.0;
                c->neighbor_load_var = 0.5;
            } else if (strcmp(v, "qos-mix") == 0) {
                c->qos_profile = 1;
                c->traffic_profile = WL_TRAFFIC_MIX;
                /* 三类各 1/3，保证小规模 UE 集合里也有 URLLC/eMBB/mMTC 对比。 */
                c->mix_embb_pct = 34;
                c->mix_urllc_pct = 33;
                c->mix_mmtc_pct = 33;
                c->urllc_bits_per_slot = 1200.0;
                c->mmtc_bits_per_slot = 2000.0;
                c->mmtc_arrival_p = 0.5;
            } else if (strcmp(v, "rlc-pdcp") == 0) {
                c->rlc_arq = 1;
                c->pdcp_queue = 0.5;
                c->traffic_profile = WL_TRAFFIC_MIX;
            } else if (strcmp(v, "fronthaul") == 0) {
                c->fronthaul = 1;
                c->fh_quant_bits = 16;
                c->fh_rtt_ms = 0.25;
            } else if (strcmp(v, "ca-2cc") == 0) {
                c->carrier_count = 2;
            } else if (strcmp(v, "ca-3cc") == 0) {
                c->carrier_count = 3;
            } else if (strcmp(v, "mimo-2x2") == 0) {
                c->n_tx_ant = 2;
                c->n_rx_ant = 2;
                c->rank = 2;
            } else if (strcmp(v, "mimo-4x4") == 0) {
                c->n_tx_ant = 4;
                c->n_rx_ant = 4;
                c->rank = 4;
            } else if (strcmp(v, "combo-s") == 0) {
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
            } else if (strcmp(v, "combo-m") == 0) {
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
            } else if (strcmp(v, "combo-l") == 0) {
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
            } else {
                wl_emit_str("变体只支持 default/traffic-*/channel-tdl-*/interference-*/multi-cell-*/ca-*/mimo-*/combo-* preset: ");
                wl_emit_str(v);
                wl_emit_nl();
                return WL_CLI_ERR;
            }
        } else if (strcmp(k, "--traffic") == 0) {
            int prof;
            if (traffic_profile_of(v, &prof) != 0) {
                wl_emit_str("wlbench_cgra: --traffic must be full|poisson|onoff|mix\n");
                return WL_CLI_ERR;
            }
            c->traffic_profile = prof;
        } else if (strcmp(k, "--channel") == 0) {
            int model;
            if (channel_model_of(v, &model) != 0) {
                wl_emit_str("wlbench_cgra: --channel must be simplified|tdl-a|tdl-b|tdl-c\n");
                return WL_CLI_ERR;
            }
            c->channel_model = model;
        } else if (strcmp(k, "--slots") == 0) {
            c->slots = atoi(v);
        } else if (strcmp(k, "--carriers") == 0) {
            c->carrier_count = atoi(v);
        } else if (strcmp(k, "--rank") == 0) {
            c->rank = atoi(v);
        } else if (strcmp(k, "--tx-ant") == 0) {
            c->n_tx_ant = atoi(v);
        } else if (strcmp(k, "--rx-ant") == 0) {
            c->n_rx_ant = atoi(v);
        } else if (strcmp(k, "--seed") == 0) {
            c->seed = atoi(v);
        } else if (strcmp(k, "--cells") == 0) {
            c->n_cells = atoi(v);
        } else if (strcmp(k, "--cell-isolation") == 0) {
            c->cell_isolation_db = atof(v);
        } else if (strcmp(k, "--cell-load") == 0) {
            c->neighbor_load_pct = atof(v);
        } else if (strcmp(k, "--cell-load-var") == 0) {
            c->neighbor_load_var = atof(v);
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
        } else if (strcmp(k, "--phy-interference") == 0) {
            c->phy.interference_ratio_lin = atof(v);
        } else if (strcmp(k, "--phy-irc") == 0) {
            c->phy.irc_mode = atoi(v);
        } else if (strcmp(k, "--result") == 0 || strcmp(k, "--json") == 0) {
            /* 落点归属平台层：am/host 已在调用 wl_program_main 前摘除，
             * 这里消费掉参数值只为 CLI 面一致。 */
        } else {
            err_unknown(k);
            return WL_CLI_ERR;
        }
        run++;
    }

    /* --smoke 优先于 --lite/--preset：解析结束后统一覆盖，保证 host/SoC/golden
     * 使用同一组最小参数（C-SMOKE@1），ldpc_iter=1 关掉最重的译码迭代。 */
    if (smoke) {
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
        /* 默认 rbg_size=4 超出 smoke 的 1 PRB 带宽，收敛到带宽内以满足配置校验。 */
        c->rbg_size = 1;
    } else if (lite) {
        c->nr_prb = 6;
        c->phy.fixed_prb = 6;
        c->phy.max_prb = 6;
        c->n_ue = 1;
        c->slots = 2;
        c->carrier_count = 1;
        c->n_cells = 1;
        c->channel_model = WL_CH_SIMPLIFIED;
        c->seed = 1;
        /* coreset 默认 24 RB 超出 lite 带宽，收敛到带宽内以满足配置校验。 */
        c->coreset_rb = 6;
    }

    /* 邻区模型由 PHY 使用：把顶层配置同步到 PHY 副本。 */
    c->phy.n_cells = c->n_cells;
    c->phy.cell_isolation_db = c->cell_isolation_db;
    c->phy.neighbor_load_pct = c->neighbor_load_pct;
    c->phy.neighbor_load_var = c->neighbor_load_var;
    c->phy.slot = 0;            /* 调度路径按 slot 覆盖；bench 固定 0 */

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