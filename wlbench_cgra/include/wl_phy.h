/* wl_phy —— CP-OFDM 物理层链路（纯 C11，无 libc/libm、无动态内存）
 *
 * 这一层真的做基带运算，不是查表：
 *   CRC24A -> CB 分割 + CRC24B -> LDPC(BG2/Zc=80) 编码 -> 打孔/速率匹配
 *   -> 加扰 -> QAM 映射 -> 资源映射 -> IFFT + CP
 *   -> TDL 多径 + AWGN -> 去 CP + FFT
 *   -> DMRS 最小二乘信道估计（可选频域平滑）-> MMSE 均衡
 *   -> max-log LLR -> 解扰 -> 解速率匹配 -> LDPC 译码
 *   -> 逐 CB CRC24B -> TB CRC24A -> ACK/NACK
 *
 * 工作点对齐 NR FR1 满带宽（273 PRB / 4096 点 FFT / LDPC BG2）。
 * 全程只依赖 <stdint.h> 与 wl_math.h，同一份代码可在主机与裸机上跑；
 * 随机数、量化、浮点顺序都是确定的，同 seed 逐比特可复现。
 */
#ifndef WLBENCH_PHY_H
#define WLBENCH_PHY_H

#include <stdint.h>

#include "wl_compat.h"
#include "wl_ldpc.h"

WL_EXTERN_C_BEGIN

/* ---------------------------------------------------------------- 容量上限
 * 链路带宽由 cfg->fixed_prb（固定工作点）或 target_coded（按比特预算反推）
 * 决定，实际 PRB 数不超过 WL_PHY_MAX_PRB，因此下面的缓冲区是编译期确定的，
 * 不需要任何动态分配。273 PRB × 12 SC = 3276 子载波，4096 点 FFT 可容纳。
 */
#define WL_PHY_MAX_PRB      273                     /* FR1 100 MHz @15 kHz */
#define WL_PHY_MAX_SC       (WL_PHY_MAX_PRB * 12)   /* 3276 个子载波 */
#define WL_PHY_MAX_FFT      4096
#define WL_PHY_MAX_SYM      14
#define WL_PHY_MAX_TAPS     3

/* CP 长度 = n_fft/8，时域缓冲要能装下 n_fft + cp + 余量。 */
#define WL_PHY_MAX_CP       (WL_PHY_MAX_FFT / 8)
#define WL_PHY_MAX_TD       (WL_PHY_MAX_FFT + WL_PHY_MAX_CP + 64)

/* CB 分割：每 CB 系统比特 K=800，扣除 CRC24B 后信息位 776。
 * 满带宽 320000 coded bits ÷ 4000 bits/CB = 80，故 WL_MAX_CB=80 恰好覆盖。 */
#define WL_MAX_CB           80

#define WL_PHY_MAX_CODED    320000                  /* 速率匹配后的比特 */
#define WL_PHY_SCR_WORDS    (WL_PHY_MAX_CODED / 64) /* 位打包扰码（P3.2） */
#define WL_PHY_MAX_ENC      (WL_MAX_CB * WL_LDPC_N_HOST)  /* 332800 */
#define WL_PHY_MAX_INFO     (WL_MAX_CB * WL_LDPC_K_HOST)  /* 64000  */

/* TB 信息比特上限（不含 CRC24A）：80×776 - 24 = 62056 bits。
 * 超限在 wl_config_validate 与 phy_run 双重拒绝并计入 cb_clamp_cnt，
 * 禁止静默截断。 */
#define WL_LDPC_TB_INFO_MAX (WL_MAX_CB * WL_LDPC_CB_INFO_MAX - 24)

/* 主链路 LDPC 译码迭代上限（归一化 min-sum / layered）。 */
#ifndef WL_PHY_LDPC_ITER
#define WL_PHY_LDPC_ITER    8
#endif

/* 编译期自检：容量常量之间必须自洽 */
WL_STATIC_ASSERT(WL_PHY_MAX_SC == WL_PHY_MAX_PRB * 12, "PRB/SC 换算不一致");
WL_STATIC_ASSERT(WL_PHY_MAX_FFT >= WL_PHY_MAX_SC, "FFT 点数装不下满带宽子载波");
WL_STATIC_ASSERT(WL_LDPC_TB_INFO_MAX <= WL_PHY_MAX_INFO,
                 "TB 信息上限超出 info 缓冲");
WL_STATIC_ASSERT(WL_MAX_CB * WL_LDPC_N_HOST <= WL_PHY_MAX_ENC,
                 "CB 码字总长超出 enc 缓冲");
WL_STATIC_ASSERT(WL_PHY_MAX_TD >= WL_PHY_MAX_FFT + WL_PHY_MAX_CP,
                 "时域缓冲装不下 FFT + CP");

typedef struct {
    double re;
    double im;
} wl_ph_c;

/* ---------------------------------------------------------------- 配置 */
typedef struct {
    int    enable;        /* 0 = 只算统计 BLER，1 = 跑真实链路 */
    int    max_prb;       /* 单次链路的 PRB 上限，<= WL_PHY_MAX_PRB */
    int    target_coded;  /* 每次链路的目标编码比特数，决定带宽 */
    int    fixed_prb;     /* >0 = 固定带宽工作点（NR 满带宽 preset 用） */
    double rate_cap;      /* >0 = 码率上限（LDPC CB 容量约束） */
    int    n_sym;         /* 每时隙 OFDM 符号数，<= WL_PHY_MAX_SYM */
    int    ce_mode;       /* 0 = LS + 线性插值，1 = 追加频域平滑 */
    double noise_fig_db;  /* 接收机噪声系数，等效降低 SNR */
    double interference_ratio_lin; /* 干扰功率/噪声功率，线性比；0 = 无干扰（旧行为） */
    int    irc_mode;      /* 0 = 不抑制（旧行为），1 = 干扰感知抑制（近似，抑制一半） */
    int    n_cells;       /* 同频邻区数，1 = 无邻区干扰（旧行为）；PHY 副本 */
    double cell_isolation_db; /* 邻区相对本小区的隔离/衰减，dB；PHY 副本 */
    double neighbor_load_pct; /* 邻区资源占用/负载，0..100；PHY 副本 */
    double neighbor_load_var; /* 邻区负载逐 slot 起伏幅度（0 = 不起伏）；PHY 副本 */
    int    slot;          /* 当前时隙号（逐 slot 邻区负载起伏用；bench 为 0） */
    double ds_ns;         /* 时延扩展，决定多径间隔 */
    double speed_kmh;     /* 多普勒 */
    double fc_ghz;        /* 载频 */
    double scs_khz;       /* 子载波间隔，决定采样率 */
    int    ldpc_iter;     /* LDPC 译码迭代上限；<=0 回落到 WL_PHY_LDPC_ITER */
} wl_phy_cfg;

/* ---------------------------------------------------------------- 统计 */
typedef struct {
    int64_t  tb_ok;
    int64_t  tb_fail;
    uint64_t bits_ok;
    int64_t  raw_err;      /* 解调硬判后的误比特（编码比特，pre-FEC） */
    int64_t  raw_bits;
    int64_t  dec_err;      /* 译码后的误比特（信息比特，post-FEC） */
    int64_t  dec_bits;
    double   evm_acc;      /* 判决导向 EVM，线性幅度 */
    int64_t  evm_n;
    double   nmse_acc;     /* 信道估计归一化均方误差，线性 */
    int64_t  nmse_n;
    double   snr_acc;      /* 由 DMRS 残差估出的 SNR，dB */
    int64_t  snr_n;
    double   rate_acc;     /* 实际码率 */
    int64_t  rate_n;
    int64_t  fft_ops;      /* 累计蝶形数 */
    int64_t  ldpc_ops;     /* 累计「迭代次数 × 边数」 */
    int64_t  ldpc_iters;   /* 累计 LDPC 译码迭代次数 */
    int64_t  cb_cnt;       /* 累计跑的 CB 数 */
    int64_t  cb_fail;      /* CRC24B 失败的 CB 数 */
    int64_t  cb_clamp_cnt; /* TB 超 CB 容量被拒绝的次数（正常应为 0） */
    int64_t  prb_sum;      /* 累计链路带宽，用于求均值 */
    double   sigma2;       /* 最近一次链路的噪声估计（内部用） */
} wl_phy_stats;

/* 每 CB 的分割元数据：TX 写入，RX 按同一张表反解。 */
typedef struct {
    int info_bits;   /* 该 CB 承载的有效信息比特（≤ 776） */
    int start;       /* 在 info[] / rx_info[] 中的起始比特 */
    int ecb;         /* 该 CB 占用的传输比特数 E */
    int coded_off;   /* 在 coded[] / llr[] 中的起始位置 */
    int iters;       /* RX 实际迭代次数 */
    int ok;          /* RX: CRC24B 通过 */
} wl_cb_meta;

/* ---------------------------------------------------------------- 上下文
 * 全部为编译期固定容量，随 wl_state 落在 .bss（≈4.3 MiB），禁止栈分配。
 */
typedef struct {
    wl_ph_c tx[WL_PHY_MAX_FFT];
    wl_ph_c rx[WL_PHY_MAX_FFT];
    wl_ph_c td[WL_PHY_MAX_TD];
    wl_ph_c grid[WL_PHY_MAX_SYM][WL_PHY_MAX_SC];
    wl_ph_c h_ir[WL_PHY_MAX_FFT];          /* 时域冲激响应 */
    wl_ph_c h_fft[WL_PHY_MAX_FFT];         /* 真实频响的一次 FFT 工作区 */
    wl_ph_c h_true[WL_PHY_MAX_FFT];        /* 真实频响（只给指标用） */
    wl_ph_c h_ls[WL_PHY_MAX_SC];
    wl_ph_c h_est[WL_PHY_MAX_SC];
    wl_ph_c eq[WL_PHY_MAX_SC];

    uint8_t info[WL_PHY_MAX_INFO];
    uint8_t enc[WL_PHY_MAX_ENC];           /* 逐 CB 码字（调试/golden 用） */
    uint8_t coded[WL_PHY_MAX_CODED];
    uint8_t rx_info[WL_PHY_MAX_INFO];

    /* TX 生成一次、RX 直接读回的确定性序列（同一传输收发用同一 c_init，
     * 真实调制解调器不会重复生成刚用过的序列；数值与重新生成逐位相同） */
    double  dmrs_re[2][WL_PHY_MAX_SC];     /* DMRS QPSK 参考（偶数子载波有效） */
    double  dmrs_im[2][WL_PHY_MAX_SC];
    uint64_t scr[WL_PHY_SCR_WORDS];        /* 位打包加扰比特（bit k = c(k)） */

    int16_t llr[WL_PHY_MAX_CODED];         /* 解扰后的传输比特 LLR */
    int32_t llr_cb[WL_LDPC_N_HOST];        /* 单个 CB 的译码输入（含打孔位） */
    uint8_t cw_cb[WL_LDPC_N_HOST];         /* 单个 CB 的译码输出码字 */
    uint8_t cb_info[WL_LDPC_K_HOST];       /* 单个 CB 的 800 比特（含 CRC24B） */

    wl_cb_meta cb_meta[WL_MAX_CB];

    wl_phy_stats st;
} wl_phy_ctx;

/* ---------------------------------------------------------------- 静态激励
 * wl_phy_prepare() 在计时区外跑 TX/信道/AWGN，得到频域接收 grid；
 * wl_phy_rx() 只从 grid 开始跑 RX。wl_phy_link() 仍等价于
 * prepare + rx，保持原有行为和自描述结果字布局不变。
 */
typedef struct {
    wl_ph_c grid[WL_PHY_MAX_SYM][WL_PHY_MAX_SC];
    double  dmrs_re[2][WL_PHY_MAX_SC];
    double  dmrs_im[2][WL_PHY_MAX_SC];
    wl_ph_c h_true[WL_PHY_MAX_FFT];
    uint8_t info[WL_PHY_MAX_INFO];
    uint8_t coded[WL_PHY_MAX_CODED];
    uint64_t scr[WL_PHY_SCR_WORDS];
    wl_cb_meta cb_meta[WL_MAX_CB];
    int     n_sym, n_data_sym, prb, n_sc, n_fft, off, cp;
    int     coded_cap, info_len, enc_len, qm, n_cb;
    int     dmrs_sym[2];
    double  hpow;
    double  rate;
} wl_stim;

/* ---------------------------------------------------------------- API */
void wl_phy_init(wl_phy_ctx *p, const wl_phy_cfg *c);

/* 计时区外生成 static stimulus；成功返回 0。 */
int wl_phy_prepare(wl_phy_ctx *p, const wl_phy_cfg *c, double snr_db,
                   int qm, double rate, uint64_t seed, wl_stim *stim);

/* 只跑 RX（CE/均衡/LLR/解扰/解速率匹配/LDPC/CRC）。返回 1 = CRC 通过。 */
int wl_phy_rx(wl_phy_ctx *p, const wl_phy_cfg *c, const wl_stim *stim);

/* 跑一条完整链路。返回 1 = CRC 通过（ACK），0 = 失败（NACK）。
 * snr_db 是每 RE 的 SNR；qm ∈ {2,4,6,8}；rate 是码率（0..1）。
 * 带宽由 cfg->fixed_prb 或 cfg->target_coded / qm 反推，内部限幅到
 * cfg->max_prb。TB 超出 WL_MAX_CB 个码块容量时拒绝并计入 cb_clamp_cnt。 */
int wl_phy_link(wl_phy_ctx *p, const wl_phy_cfg *c, double snr_db,
                int qm, double rate, uint64_t seed);

/* 供自检使用的原语 */
void wl_phy_fft(wl_ph_c *x, int n, int inverse);
void wl_phy_map(const uint8_t *bits, int nbits, int qm, wl_ph_c *out);
void wl_phy_demap(const wl_ph_c *sym, int nsym, int qm, double sigma2,
                  int16_t *llr);
void wl_phy_slice(wl_ph_c *v, int qm);

/* CRC：TB 层 CRC24A（gCRC24A）与 CB 层 CRC24B（gCRC24B），
 * 位流口径一致（比特 LSB-first 进 LFSR，CRC 按 MSB-first 追加）。 */
uint32_t ph_crc24(const uint8_t *bits, int n);
uint32_t ph_crc24b(const uint8_t *bits, int n);

/* CB 分割算式：入参为待分割比特数（TB 载荷 + CRC24A）。
 * 返回所需码块数；超过 WL_MAX_CB 时返回 0（调用方必须拒绝，禁止截断）。 */
int wl_phy_cb_count(int info_bits);

WL_EXTERN_C_END

#endif /* WLBENCH_PHY_H */
