/* wlbench —— 独立通用无线协议 benchmark（公开契约层）
 *
 * 本头文件是 API 与结果字布局的唯一权威定义处。结果字段的 enum 与行尾
 * @unit/@cat/@sign 元数据由 tools/gen_contract.py 解析，生成
 * testbench/contract.gen.py 与 docs/result-contract.md；禁止手改生成物。
 *
 * 约束：纯 C11、固定容量数组、无动态内存、不调用 libc/libm
 * （仅剩编译器可能自行发射的 memcpy/memset 等内建调用）；
 * 所有随机性来自 PCG32（wl_rng.c），同一配置与 seed 逐值可复现。
 */
#ifndef WLBENCH_H
#define WLBENCH_H

#include <stddef.h>
#include <stdint.h>

#include "wl_compat.h"
#include "wl_phy.h"

WL_EXTERN_C_BEGIN

/* Q16 定点链路选择；默认浮点。禁止旧的编译期重负载/硬件宏。 */
#ifndef WL_PHY_Q16
#define WL_PHY_Q16 0
#endif

#define WL_MAX_UE       16
#define WL_MAX_RB       273     /* NR FR1 满带宽（100 MHz @15 kHz） */
#define WL_MAX_TAPS     24      /* TDL-C 24 tap；SIMPLIFIED 仍用 6 tap */
#define WL_SIMPLIFIED_TAPS 6    /* 旧默认 SIMPLIFIED 的固定 tap 数（零回归） */
#define WL_MAX_SIN      8
#define WL_DL_HARQ      8
#define WL_UL_HARQ      4
#define WL_NR_MCS       16
#define WL_LTE_MCS      15
#define WL_CQI_DEPTH    8
#define WL_MAX_RBG      273     /* 与 WL_MAX_RB 同步：RBG 最细为 1 RB */
#define WL_MAX_WIFI     16
#define WL_MAX_CARRIER  3       /* 载波聚合（CA）上限；默认 1 载波 */
#define WL_MAX_ANT      64      /* 天线数上限（仅配置/校验；不做真实阵列） */

#define WL_RESULT_MAGIC     0x574C4243u     /* "WLBC" */
#define WL_RESULT_VERSION   5u
#define WL_R_HEAD_WORDS     24
#define WL_R_SECTIONS       7
#define WL_MAX_LAYER        4       /* per-layer 细分上限 */
#define WL_UE_STRIDE        10

/* ---------------------------------------------------------------- 配置 */
typedef struct {
    int      slots;                 /* 时隙数，1 slot = slot_ms */
    int      n_ue;                  /* UE 数，<= WL_MAX_UE */
    int      seed;
    int      carrier_count;         /* CA 载波数，1 = 单载波（旧行为） */
    int      nr_prb;                /* NR 带宽（PRB，各载波相同） */
    int      nr_re_per_prb;         /* 每 PRB 可用 RE */
    int      coreset_rb;
    int      coreset_sym;
    int      rbg_size;
    int      max_layers;
    int      n_tx_ant;              /* 发射天线数（配置/校验用），默认 1 */
    int      n_rx_ant;              /* 接收天线数（配置/校验用），默认 1 */
    int      rank;                  /* 固定层数；1 = 旧单流/自适应行为，>1 强制该层数 */
    double   mimo_layer_loss_db;
    int      sinr_map_lin;          /* 0 = EESM, 1 = 线性平均 */
    int      olla;
    double   olla_step_up;
    double   olla_step_down;
    double   olla_max_db;
    double   mismatch_db;
    int      lte_prb;
    int      lte_re_per_prb;
    int      wifi_sta;
    double   wifi_attempt_p;
    int      wifi_shared_band;
    int      dl_full_buffer;
    double   dl_bits_per_slot;
    double   ul_arrival_p;
    double   ul_bits;
    int      traffic_profile;       /* WL_TRAFFIC_*，默认 FULL_BUFFER（旧行为） */
    int      mix_embb_pct;          /* MIX：eMBB/URLLC/mMTC 百分比，和必须为 100 */
    int      mix_urllc_pct;
    int      mix_mmtc_pct;
    double   embb_bits_per_slot;    /* MIX：eMBB 每 slot 持续到达比特 */
    double   urllc_bits_per_slot;   /* MIX：URLLC 每 slot 小包比特 */
    double   mmtc_bits_per_slot;    /* MIX：mMTC 稀疏到达时的包比特 */
    double   mmtc_arrival_p;        /* MIX：mMTC 每 slot 到达概率 */
    double   poisson_dl_mean;       /* POISSON：DL 每 slot 平均到达比特 */
    double   poisson_ul_mean;       /* POISSON：UL 每 slot 平均到达比特 */
    int      onoff_on_slots;        /* ON_OFF：on 相位长度（slot） */
    int      onoff_off_slots;       /* ON_OFF：off 相位长度（slot） */
    double   dl_queue_cap;          /* DL 队列上限（默认沿用旧 200000） */
    double   ul_queue_cap;          /* UL 队列上限（默认沿用旧 20000） */
    int      channel_model;         /* WL_CH_*，默认 SIMPLIFIED（旧行为） */
    int      ul_harq_rt_slots;
    int      ul_pc;
    double   ul_target_sinr_db;
    double   ul_pc_step_db;
    double   ul_pc_max_db;
    double   ul_loss_db;
    double   delay_spread_ns;
    int      coherence_slots;
    double   speed_kmh;
    double   carrier_ghz;
    double   slot_ms;
    int      cqi_delay_slots;
    int      scenario_mixed;        /* 1 = NR+LTE+WiFi, 0 = 仅 NR */
    int      n_cells;               /* 同频邻区数，1 = 单小区（旧行为） */
    double   cell_isolation_db;     /* 邻区相对本小区的隔离/衰减，dB */
    double   neighbor_load_pct;     /* 邻区资源占用/负载，0..100 */
    double   neighbor_load_var;     /* 邻区负载逐 slot 起伏幅度（0 = 不起伏，均值 1） */
    int      qos_profile;           /* >0 = 按业务类的 QoS 加权调度（0 = 旧行为） */
    int      qos_w_urllc;           /* QoS：URLLC 调度权重（默认 3） */
    int      qos_w_embb;            /* QoS：eMBB 调度权重（默认 2） */
    int      qos_w_mmtc;            /* QoS：mMTC 调度权重（默认 1） */
    int      rlc_arq;               /* 1 = 启用 RLC AM 重传/分段近似（0 = 旧行为） */
    double   pdcp_queue;            /* PDCP/RLC 排队时延系数（queue/rate 计入 lat；0 = 不计） */
    int      fronthaul;             /* 1 = 启用前传 eCPRI 开销近似（0 = 旧行为） */
    int      fh_quant_bits;         /* eCPRI 每 RE I/Q 量化位宽（默认 16） */
    double   fh_rtt_ms;             /* 前传时延 ms（默认 0.25） */
    wl_phy_cfg phy;
} wl_config;

/* ---------------------------------------------------------------- 结果字布局
 * 固定 uint32_t 数组：16 字自描述头 + KPI / UE / PHY 三段数据区。
 * 单位后缀：ppm 百万分之一；mdb 毫 dB；milli 千分之一；mslot 千分之一时隙；
 * _lo/_hi 为 64 位无符号拆字。有符号字段按 int32_t 解释。
 */
enum {
    WL_R_MAGIC = 0,             /* @unit:raw @cat:exact @sign:u */
    WL_R_VERSION,               /* @unit:raw @cat:exact @sign:u */
    WL_R_LENGTH,                /* @unit:raw @cat:exact @sign:u */
    WL_R_FIELD_COUNT,           /* @unit:raw @cat:exact @sign:u */
    WL_R_CONFIG_HASH,           /* @unit:raw @cat:exact @sign:u */
    WL_R_SLOTS,                 /* @unit:count @cat:exact @sign:u */
    WL_R_UES,                   /* @unit:count @cat:exact @sign:u */
    WL_R_FLAGS,                 /* @unit:raw @cat:exact @sign:u */
    WL_R_KPI_OFF,               /* @unit:raw @cat:exact @sign:u */
    WL_R_KPI_WORDS,             /* @unit:raw @cat:exact @sign:u */
    WL_R_UE_OFF,                /* @unit:raw @cat:exact @sign:u */
    WL_R_UE_WORDS,              /* @unit:raw @cat:exact @sign:u */
    WL_R_PHY_OFF,               /* @unit:raw @cat:exact @sign:u */
    WL_R_PHY_WORDS,             /* @unit:raw @cat:exact @sign:u */
    WL_R_CLASS_OFF,             /* @unit:raw @cat:exact @sign:u */
    WL_R_CLASS_WORDS,           /* @unit:raw @cat:exact @sign:u */
    WL_R_CC_OFF,                /* @unit:raw @cat:exact @sign:u */
    WL_R_CC_WORDS,              /* @unit:raw @cat:exact @sign:u */
    WL_R_CELL_OFF,              /* @unit:raw @cat:exact @sign:u */
    WL_R_CELL_WORDS,            /* @unit:raw @cat:exact @sign:u */
    WL_R_LAYER_OFF,             /* @unit:raw @cat:exact @sign:u */
    WL_R_LAYER_WORDS,           /* @unit:raw @cat:exact @sign:u */
    WL_R_SECTION_COUNT,         /* @unit:raw @cat:exact @sign:u */
    WL_R_HEAD_RESERVED,         /* @unit:raw @cat:exact @sign:u */

    WL_R_NR_DL_TB = WL_R_HEAD_WORDS, /* @unit:count @cat:count @sign:u */
    WL_R_NR_DL_TB_FIRST,        /* @unit:count @cat:count @sign:u */
    WL_R_NR_DL_RETX,            /* @unit:count @cat:count @sign:u */
    WL_R_NR_DL_NACK,            /* @unit:count @cat:count @sign:u */
    WL_R_NR_DL_NACK_FIRST,      /* @unit:count @cat:count @sign:u */
    WL_R_NR_RANK2,              /* @unit:count @cat:count @sign:u */
    WL_R_NR_LAYERS_SUM,         /* @unit:count @cat:count @sign:u */
    WL_R_NR_DL_BITS_LO,         /* @unit:bits @cat:bits @sign:u */
    WL_R_NR_DL_BITS_HI,         /* @unit:bits @cat:bits @sign:u */
    WL_R_NR_UL_TB,              /* @unit:count @cat:count @sign:u */
    WL_R_NR_UL_TB_FIRST,        /* @unit:count @cat:count @sign:u */
    WL_R_NR_UL_NACK,            /* @unit:count @cat:count @sign:u */
    WL_R_NR_UL_NACK_FIRST,      /* @unit:count @cat:count @sign:u */
    WL_R_NR_UL_RETX,            /* @unit:count @cat:count @sign:u */
    WL_R_NR_UL_DROP,            /* @unit:count @cat:count @sign:u */
    WL_R_NR_UL_BITS_LO,         /* @unit:bits @cat:bits @sign:u */
    WL_R_NR_UL_BITS_HI,         /* @unit:bits @cat:bits @sign:u */
    WL_R_NR_PDCCH,              /* @unit:count @cat:count @sign:u */
    WL_R_NR_SSB,                /* @unit:count @cat:count @sign:u */
    WL_R_NR_SIB1,               /* @unit:count @cat:count @sign:u */
    WL_R_NR_PRACH,              /* @unit:count @cat:count @sign:u */
    WL_R_NR_RA_OK,              /* @unit:count @cat:count @sign:u */
    WL_R_NR_RA_FAIL,            /* @unit:count @cat:count @sign:u */
    WL_R_LTE_TB,                /* @unit:count @cat:count @sign:u */
    WL_R_LTE_NACK,              /* @unit:count @cat:count @sign:u */
    WL_R_LTE_BITS_LO,           /* @unit:bits @cat:bits @sign:u */
    WL_R_LTE_BITS_HI,           /* @unit:bits @cat:bits @sign:u */
    WL_R_WIFI_ATT,              /* @unit:count @cat:count @sign:u */
    WL_R_WIFI_COLL,             /* @unit:count @cat:count @sign:u */
    WL_R_WIFI_BITS_LO,          /* @unit:bits @cat:bits @sign:u */
    WL_R_WIFI_BITS_HI,          /* @unit:bits @cat:bits @sign:u */
    WL_R_NR_NACK_PPM,           /* @unit:ppm @cat:ppm @sign:u */
    WL_R_NR_FIRST_BLER_PPM,     /* @unit:ppm @cat:ppm @sign:u */
    WL_R_NR_EXP_BLER_PPM,       /* @unit:ppm @cat:ppm @sign:u */
    WL_R_UL_NACK_PPM,           /* @unit:ppm @cat:ppm @sign:u */
    WL_R_UL_FIRST_BLER_PPM,     /* @unit:ppm @cat:ppm @sign:u */
    WL_R_UL_EXP_BLER_PPM,       /* @unit:ppm @cat:ppm @sign:u */
    WL_R_LAT_MEAN_MSLOT,        /* @unit:mslot @cat:mslot @sign:u */
    WL_R_LAT_MAX_MSLOT,         /* @unit:mslot @cat:mslot @sign:u */
    WL_R_UL_LAT_MEAN_MSLOT,     /* @unit:mslot @cat:mslot @sign:u */
    WL_R_JAIN_PPM,              /* @unit:ppm @cat:ppm @sign:u */
    WL_R_FS_GAIN_PPM,           /* @unit:ppm @cat:ppm_signed @sign:s */
    WL_R_CCE_UTIL_PPM,          /* @unit:ppm @cat:ppm @sign:u */
    WL_R_CCE_BLOCKED,           /* @unit:count @cat:count @sign:u */
    WL_R_OLLA_MEAN_MDB,         /* @unit:mdb @cat:mdb @sign:s */
    WL_R_UL_POWER_MEAN_MDB,     /* @unit:mdb @cat:mdb @sign:s */
    WL_R_UL_SINR_MEAN_MDB,      /* @unit:mdb @cat:mdb @sign:s */
    WL_R_LAYERS_MEAN_MILLI,     /* @unit:milli @cat:milli @sign:u */
    WL_R_RBG_PER_TB_MILLI,      /* @unit:milli @cat:milli @sign:u */
    WL_R_SPREAD_MDB,            /* @unit:mdb @cat:mdb @sign:s */
    WL_R_RBG_SPREAD_MDB,        /* @unit:mdb @cat:mdb @sign:s */
    WL_R_KPI_RESERVED,          /* @unit:raw @cat:exact @sign:u */
    WL_R_KPI_END
};
#define WL_R_KPI_WORDS_COUNT   (WL_R_KPI_END - WL_R_HEAD_WORDS)

/* 每 UE 固定步长，字段下标相对于 UE 分区起点。 */
enum {
    WL_UE_DL_BITS_LO = 0,       /* @unit:bits @cat:ue_bits @sign:u */
    WL_UE_DL_BITS_HI,           /* @unit:bits @cat:ue_bits @sign:u */
    WL_UE_UL_BITS_LO,           /* @unit:bits @cat:ue_bits @sign:u */
    WL_UE_UL_BITS_HI,           /* @unit:bits @cat:ue_bits @sign:u */
    WL_UE_DL_QUEUE,             /* @unit:count @cat:ue_queue @sign:u */
    WL_UE_UL_QUEUE,             /* @unit:count @cat:ue_queue @sign:u */
    WL_UE_DL_NACK,              /* @unit:count @cat:ue_count @sign:u */
    WL_UE_UL_NACK,              /* @unit:count @cat:ue_count @sign:u */
    WL_UE_OLLA_MDB,             /* @unit:mdb @cat:ue_mdb @sign:s */
    WL_UE_UL_POWER_MDB,         /* @unit:mdb @cat:ue_mdb @sign:s */
    WL_UE_END
};

enum {
    WL_R_PHY_TB_OK = WL_R_HEAD_WORDS + WL_R_KPI_WORDS_COUNT + WL_MAX_UE * WL_UE_STRIDE, /* @unit:count @cat:count @sign:u */
    WL_R_PHY_TB_FAIL,           /* @unit:count @cat:count @sign:u */
    WL_R_PHY_BITS_LO,           /* @unit:bits @cat:bits @sign:u */
    WL_R_PHY_BITS_HI,           /* @unit:bits @cat:bits @sign:u */
    WL_R_PHY_BLER_PPM,          /* @unit:ppm @cat:ppm @sign:u */
    WL_R_PHY_RAW_BER_PPM,       /* @unit:ppm @cat:ppm @sign:u */
    WL_R_PHY_POST_BER_PPM,      /* @unit:ppm @cat:ppm @sign:u */
    WL_R_PHY_EVM_MDB,           /* @unit:mdb @cat:mdb @sign:s */
    WL_R_PHY_NMSE_MDB,          /* @unit:mdb @cat:mdb @sign:s */
    WL_R_PHY_SNR_EST_MDB,       /* @unit:mdb @cat:mdb @sign:s */
    WL_R_PHY_RATE_MILLI,        /* @unit:milli @cat:milli @sign:u */
    WL_R_PHY_FFT_OPS,           /* @unit:count @cat:perf_work @sign:u */
    WL_R_PHY_LDPC_OPS,          /* @unit:count @cat:perf_work @sign:u */
    WL_R_PHY_LINKS,             /* @unit:count @cat:count @sign:u */
    WL_R_PHY_PRB_MILLI,         /* @unit:milli @cat:milli @sign:u */
    WL_R_PHY_LDPC_ITERS,        /* @unit:count @cat:perf_work @sign:u */
    WL_R_PHY_END
};

/* per-class 细分（v5）：eMBB / URLLC / mMTC，每类 6 字，下标相对 CLASS 段起点。 */
enum {
    WL_R_CLASS_EMBB_BITS_LO = 0, /* @unit:bits @cat:bits @sign:u */
    WL_R_CLASS_EMBB_BITS_HI,     /* @unit:bits @cat:bits @sign:u */
    WL_R_CLASS_EMBB_LAT_MSLOT,   /* @unit:mslot @cat:mslot @sign:u */
    WL_R_CLASS_EMBB_QUEUE_BITS,  /* @unit:bits @cat:bits @sign:u */
    WL_R_CLASS_EMBB_TB,          /* @unit:count @cat:count @sign:u */
    WL_R_CLASS_EMBB_NACK,        /* @unit:count @cat:count @sign:u */
    WL_R_CLASS_URLLC_BITS_LO,    /* @unit:bits @cat:bits @sign:u */
    WL_R_CLASS_URLLC_BITS_HI,    /* @unit:bits @cat:bits @sign:u */
    WL_R_CLASS_URLLC_LAT_MSLOT,  /* @unit:mslot @cat:mslot @sign:u */
    WL_R_CLASS_URLLC_QUEUE_BITS, /* @unit:bits @cat:bits @sign:u */
    WL_R_CLASS_URLLC_TB,         /* @unit:count @cat:count @sign:u */
    WL_R_CLASS_URLLC_NACK,       /* @unit:count @cat:count @sign:u */
    WL_R_CLASS_MMTC_BITS_LO,     /* @unit:bits @cat:bits @sign:u */
    WL_R_CLASS_MMTC_BITS_HI,     /* @unit:bits @cat:bits @sign:u */
    WL_R_CLASS_MMTC_LAT_MSLOT,   /* @unit:mslot @cat:mslot @sign:u */
    WL_R_CLASS_MMTC_QUEUE_BITS,  /* @unit:bits @cat:bits @sign:u */
    WL_R_CLASS_MMTC_TB,          /* @unit:count @cat:count @sign:u */
    WL_R_CLASS_MMTC_NACK,        /* @unit:count @cat:count @sign:u */
    WL_R_CLASS_END
};

/* per-carrier 细分（v5）：WL_MAX_CARRIER 个载波，每载波 6 字。 */
enum {
    WL_R_CC0_BITS_LO = 0,       /* @unit:bits @cat:bits @sign:u */
    WL_R_CC0_BITS_HI,           /* @unit:bits @cat:bits @sign:u */
    WL_R_CC0_FFT_OPS,           /* @unit:count @cat:perf_work @sign:u */
    WL_R_CC0_LDPC_OPS,          /* @unit:count @cat:perf_work @sign:u */
    WL_R_CC0_LINKS,             /* @unit:count @cat:count @sign:u */
    WL_R_CC0_RESERVED,          /* @unit:raw @cat:exact @sign:u */
    WL_R_CC1_BITS_LO,           /* @unit:bits @cat:bits @sign:u */
    WL_R_CC1_BITS_HI,           /* @unit:bits @cat:bits @sign:u */
    WL_R_CC1_FFT_OPS,           /* @unit:count @cat:perf_work @sign:u */
    WL_R_CC1_LDPC_OPS,          /* @unit:count @cat:perf_work @sign:u */
    WL_R_CC1_LINKS,             /* @unit:count @cat:count @sign:u */
    WL_R_CC1_RESERVED,          /* @unit:raw @cat:exact @sign:u */
    WL_R_CC2_BITS_LO,           /* @unit:bits @cat:bits @sign:u */
    WL_R_CC2_BITS_HI,           /* @unit:bits @cat:bits @sign:u */
    WL_R_CC2_FFT_OPS,           /* @unit:count @cat:perf_work @sign:u */
    WL_R_CC2_LDPC_OPS,          /* @unit:count @cat:perf_work @sign:u */
    WL_R_CC2_LINKS,             /* @unit:count @cat:count @sign:u */
    WL_R_CC2_RESERVED,          /* @unit:raw @cat:exact @sign:u */
    WL_R_CC_END
};

/* per-cell 细分（v5）：本小区 bits + 邻区干扰强度/计数。 */
enum {
    WL_R_CELL_OWN_BITS_LO = 0,      /* @unit:bits @cat:bits @sign:u */
    WL_R_CELL_OWN_BITS_HI,          /* @unit:bits @cat:bits @sign:u */
    WL_R_CELL_NEIGHBOR_POWER_MILLI, /* @unit:milli @cat:milli @sign:u */
    WL_R_CELL_NEIGHBOR_COUNT,       /* @unit:count @cat:count @sign:u */
    WL_R_CELL_RESERVED,             /* @unit:raw @cat:exact @sign:u */
    WL_R_CELL_END
};

/* per-layer 细分（v5）：WL_MAX_LAYER 层，每层 4 字。 */
enum {
    WL_R_LAYER0_BITS_LO = 0,    /* @unit:bits @cat:bits @sign:u */
    WL_R_LAYER0_BITS_HI,        /* @unit:bits @cat:bits @sign:u */
    WL_R_LAYER0_PHY_OPS,        /* @unit:count @cat:perf_work @sign:u */
    WL_R_LAYER0_RESERVED,       /* @unit:raw @cat:exact @sign:u */
    WL_R_LAYER1_BITS_LO,        /* @unit:bits @cat:bits @sign:u */
    WL_R_LAYER1_BITS_HI,        /* @unit:bits @cat:bits @sign:u */
    WL_R_LAYER1_PHY_OPS,        /* @unit:count @cat:perf_work @sign:u */
    WL_R_LAYER1_RESERVED,       /* @unit:raw @cat:exact @sign:u */
    WL_R_LAYER2_BITS_LO,        /* @unit:bits @cat:bits @sign:u */
    WL_R_LAYER2_BITS_HI,        /* @unit:bits @cat:bits @sign:u */
    WL_R_LAYER2_PHY_OPS,        /* @unit:count @cat:perf_work @sign:u */
    WL_R_LAYER2_RESERVED,       /* @unit:raw @cat:exact @sign:u */
    WL_R_LAYER3_BITS_LO,        /* @unit:bits @cat:bits @sign:u */
    WL_R_LAYER3_BITS_HI,        /* @unit:bits @cat:bits @sign:u */
    WL_R_LAYER3_PHY_OPS,        /* @unit:count @cat:perf_work @sign:u */
    WL_R_LAYER3_RESERVED,       /* @unit:raw @cat:exact @sign:u */
    WL_R_LAYER_END
};

/* 业务流量模型类型（仅影响 wl_slot_arrivals 行为，不进结果字）。
 * 必须放在结果字三个 enum 之后：gen_contract.py 只把前三个 enum 当作
 * 结果布局，额外的 enum 不应改变契约生成物。 */
enum {
    WL_TRAFFIC_FULL_BUFFER = 0,     /* 旧行为：DL full-buffer + UL 伯努利 */
    WL_TRAFFIC_POISSON,             /* DL/UL 泊松到达 */
    WL_TRAFFIC_ON_OFF,              /* ON-OFF 突发 */
    WL_TRAFFIC_MIX                  /* eMBB/URLLC/mMTC 混合 */
};

/* 信道模型类型（仅影响 wl_ch_init 的 taps/PDP，不进结果字）。
 * 同样放在结果字三个 enum 之后，不改变契约生成物。 */
enum {
    WL_CH_SIMPLIFIED = 0,           /* 旧默认：6 tap / 2.5·DS 跨度 / 指数 PDP */
    WL_CH_TDL_A,                    /* 23 tap，38.901 TDL-A 近似 */
    WL_CH_TDL_B,                    /* 23 tap，38.901 TDL-B 近似 */
    WL_CH_TDL_C                     /* 24 tap，38.901 TDL-C 近似 */
};

#define WL_R_KPI_OFFSET       WL_R_HEAD_WORDS
#define WL_R_UE_OFFSET        (WL_R_HEAD_WORDS + WL_R_KPI_WORDS_COUNT)
#define WL_R_PHY_OFFSET       (WL_R_UE_OFFSET + WL_MAX_UE * WL_UE_STRIDE)
#define WL_R_PHY_WORDS_COUNT  (WL_R_PHY_END - WL_R_HEAD_WORDS - WL_R_KPI_WORDS_COUNT - WL_MAX_UE * WL_UE_STRIDE)
#define WL_R_CLASS_STRIDE     6
#define WL_R_CC_STRIDE        6
#define WL_R_LAYER_STRIDE     4
#define WL_R_CLASS_OFFSET     (WL_R_PHY_OFFSET + WL_R_PHY_WORDS_COUNT)
#define WL_R_CLASS_WORDS_COUNT (WL_R_CLASS_END)
#define WL_R_CC_OFFSET        (WL_R_CLASS_OFFSET + WL_R_CLASS_WORDS_COUNT)
#define WL_R_CC_WORDS_COUNT   (WL_R_CC_END)
#define WL_R_CELL_OFFSET      (WL_R_CC_OFFSET + WL_R_CC_WORDS_COUNT)
#define WL_R_CELL_WORDS_COUNT (WL_R_CELL_END)
#define WL_R_LAYER_OFFSET     (WL_R_CELL_OFFSET + WL_R_CELL_WORDS_COUNT)
#define WL_R_LAYER_WORDS_COUNT (WL_R_LAYER_END)
#define WL_R_DATA_WORDS  (WL_R_KPI_WORDS_COUNT + WL_MAX_UE * WL_UE_STRIDE + \
                          WL_R_PHY_WORDS_COUNT + WL_R_CLASS_WORDS_COUNT + \
                          WL_R_CC_WORDS_COUNT + WL_R_CELL_WORDS_COUNT + \
                          WL_R_LAYER_WORDS_COUNT)
#define WL_RESULT_WORDS  (WL_R_HEAD_WORDS + WL_R_DATA_WORDS)

/* ---------------------------------------------------------------- 确定性 RNG */
typedef struct {
    uint64_t state;
    uint64_t inc;
    double   spare;
    int      has_spare;
} wl_rng;

typedef struct {
    double re;
    double im;
} wl_cplx;

typedef struct {
    int    mcs;
    int    qm;
    int    rate;
    double req;
} wl_mcs;

typedef struct {
    int     n_rb;
    int     taps;
    int     n_sin;
    double  snr_db;
    double  sc_hz;
    double  ds_ns;
    double  fd;
    double  slot_s;
    double  t;
    double  delays[WL_MAX_TAPS];
    double  amp[WL_MAX_TAPS];
    wl_cplx phasor[WL_MAX_RB][WL_MAX_TAPS];
    wl_cplx state[WL_MAX_TAPS][WL_MAX_SIN];
    wl_cplx rot[WL_MAX_SIN];
    wl_cplx coef[WL_MAX_TAPS];
    double  gain_db[WL_MAX_RB];
    double  cal_db;
} wl_channel;

typedef struct {
    int    rv;
    int    attempts;
    int    pending_at;
    int    tbs;
    int    rank;
    int    qm;
    int    first_slot;
    double combining_db;
    double req_db;
} wl_harq;

/* 载波 1..carrier_count-1 的每 UE 信道视图。0 号载波沿用 wl_ue 里的旧字段
 * （ch/cqi_*），这样 carrier_count==1 的代码路径与随机序列逐字不变。 */
typedef struct {
    wl_channel ch;
    double   cqi_gain[WL_MAX_RB];
    double   cqi_hist[WL_CQI_DEPTH][WL_MAX_RB];
    int      cqi_n;
    int      cqi_head;
} wl_ue_cc;

typedef struct {
    int      uid;
    int      rnti;
    double   snr_db;
    double   dl_queue;
    double   ul_queue;
    double   avg_rate;
    wl_harq  harq[WL_DL_HARQ];
    wl_harq  ul_harq[WL_UL_HARQ];
    double   ul_power_db;
    int      connected;
    int      ra_stage;
    int      ra_try_slot;
    uint64_t dl_bits;
    uint64_t ul_bits;
    int64_t  dl_tbs;
    int64_t  dl_retx;
    int64_t  dl_nack;
    int64_t  ul_nack;
    int64_t  ul_retx;
    double   ul_sinr_sum;
    int64_t  ul_sinr_cnt;
    double   olla_db;
    wl_channel ch;
    double   cqi_gain[WL_MAX_RB];
    double   cqi_hist[WL_CQI_DEPTH][WL_MAX_RB];
    int      cqi_n;
    int      cqi_head;
    int      traffic_class;         /* MIX：0=eMBB 1=URLLC 2=mMTC */
    int      onoff_state;           /* ON_OFF：当前相位 0=off 1=on */
    int      onoff_remaining;       /* ON_OFF：当前相位剩余 slot */
    int64_t  dl_lat_n;
    double   dl_lat_sum;
    double   dl_lat_max;
    int64_t  ul_lat_n;
    double   ul_lat_sum;
    double   ul_lat_max;
    int      dl_head_slot;
    wl_ue_cc cc[WL_MAX_CARRIER - 1];    /* 仅载波 1..N-1 使用 */
} wl_ue;

typedef struct {
    int      sid;
    double   snr_db;
    uint64_t tx_bits;
    int      backoff;
    int      collisions;
    int      attempts;
} wl_wifi;

typedef struct {
    int64_t  nr_dl_tb;
    int64_t  nr_dl_tb_first;
    int64_t  nr_dl_retx;
    int64_t  nr_dl_nack;
    int64_t  nr_dl_nack_first;
    int64_t  nr_rank2;
    int64_t  nr_layers_sum;
    uint64_t nr_dl_bits;
    int64_t  nr_ul_tb;
    int64_t  nr_ul_tb_first;
    int64_t  nr_ul_nack;
    int64_t  nr_ul_nack_first;
    int64_t  nr_ul_retx;
    int64_t  nr_ul_drop;
    uint64_t nr_ul_bits;
    int64_t  nr_pdcch;
    int64_t  nr_ssb;
    int64_t  nr_sib1;
    int64_t  nr_prach;
    int64_t  nr_ra_ok;
    int64_t  nr_ra_fail;
    int64_t  lte_dl_tb;
    int64_t  lte_nack;
    uint64_t lte_dl_bits;
    int64_t  wifi_attempt;
    int64_t  wifi_coll;
    uint64_t wifi_bits;
} wl_kpi;

typedef struct {
    wl_config cfg;
    wl_rng    rng;
    int       slot;
    wl_ue     ues[WL_MAX_UE];
    int       n_ue;
    wl_wifi   wifi[WL_MAX_WIFI];
    int       n_wifi;
    wl_kpi    kpi;
    int       cce_cap;
    int       cce_used;
    int       cce_blocked;
    int       ul_rr;
    int64_t   rbg_alloc_sum;
    int64_t   cce_sum;
    double    fs_bits;
    double    flat_bits;
    double    nr_bler_sum;
    int64_t   nr_tb_cnt;
    double    ul_bler_sum;
    /* v5 细分统计（各维度实现处累加，pack 时写入 CLASS/CC/CELL/LAYER 段）。
     * per-class 由 pack 从 ues[] 按 traffic_class 汇总，故不在此处存。 */
    uint64_t cc_bits[WL_MAX_CARRIER];
    uint64_t cc_fft_ops[WL_MAX_CARRIER];
    uint64_t cc_ldpc_ops[WL_MAX_CARRIER];
    int64_t  cc_links[WL_MAX_CARRIER];
    uint64_t layer_bits[WL_MAX_LAYER];
    double   nbr_power_acc;
    int64_t  nbr_count;
    wl_phy_ctx phy_ctx;
    int       phy_enabled;
    int       q16_enabled;
    int       heavy_enabled;
} wl_state;

typedef struct {
    wl_stim  phy;
    int      qm;
    double   snr_db;
    double   rate;
    uint64_t seed;
} wl_bench_link_stim;

#define WL_BENCH_MAX_JOBS 8192

typedef struct {
    int      slot;
    int      uid;
    int      is_retx;
    int      qm;
    double   snr_db;
    double   rate;
    uint64_t seed;
    int      ok;
} wl_bench_job;

/* 只保留算子/任务/失配计数；周期由运行方在计时区自行测量。 */
typedef struct {
    uint64_t ops;
    int      jobs;
    int      mismatches;
} wl_bench_stats;

/* ---- 公开 API ---- */
void wl_config_default(wl_config *c);
int  wl_config_validate(const wl_config *c, char *err, size_t err_cap);
void wl_state_init(wl_state *s, const wl_config *c);
void wl_slot_step(wl_state *s);
void wl_run_to_end(wl_state *s);

int wl_result_pack(const wl_state *s, uint32_t *out, int out_cap);
int wl_result_capacity(void);
int wl_result_version(void);

int wl_bench_prepare(wl_state *s, const wl_config *c,
                     wl_bench_link_stim *stim);
int wl_bench_run(wl_state *s, const wl_config *c,
                 const wl_bench_link_stim *stim);
void wl_bench_record(wl_state *s);
int  wl_bench_run_mac(wl_state *s, wl_bench_stats *stats);
int  wl_bench_run_rx(wl_state *s, wl_bench_stats *stats);

WL_EXTERN_C_END

#endif /* WLBENCH_H */
