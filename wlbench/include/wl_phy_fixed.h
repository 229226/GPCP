#ifndef WLBENCH_PHY_FIXED_H
#define WLBENCH_PHY_FIXED_H

/* Q16 定点版 PHY 链路（全 PHY 数据面）。
 *
 * 与浮点版 wl_phy.c 并存：后者是 golden 参考，前者是定点实现。
 * 数值格式：Q16（int32），范围 ±32768，精度 1.5e-5。
 *   - 选 Q16 而非 Q14：MMSE 除法和信道估计的动态范围大，Q16 更稳
 *   - 结果字布局与单位与浮点版完全一致，仅数值精度不同
 *
 * 编解码部分（CRC/卷积/Viterbi/速率匹配/Gold 加扰）本来就是整数，
 * 与浮点版逐位一致，不需要定点化。
 */

#include <stddef.h>
#include <stdint.h>

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

#define WL_FX_MAX_FFT   256
#define WL_FX_MAX_SC    240
#define WL_FX_MAX_SYM   32
#define WL_FX_MAX_CODED 8192
#define WL_FX_MAX_INFO  4096
#define WL_FX_MAX_ENC   8192

#define FX_SHIFT 24
#define FX_ONE   (1 << FX_SHIFT)

typedef int32_t fx_t;

typedef struct { fx_t re, im; } fxc_t;

#define WL_FX_TAPS 3

typedef struct {
    int      enable;
    int      max_prb;
    int      target_coded;
    int      n_sym;
    int      ce_mode;
    double   noise_fig_db;
    double   ds_ns;
    double   speed_kmh;
    double   fc_ghz;
    double   scs_khz;
} wl_phy_cfg_fx;

typedef struct {
    int64_t tb_ok, tb_fail;
    uint64_t bits_ok;
    int64_t dec_err, dec_bits;
    int64_t raw_err, raw_bits;
    double  evm_acc;
    int     evm_n;
    double  nmse_acc;
    int     nmse_n;
    double  snr_acc;
    int     snr_n;
    double  rate_acc;
    int     rate_n;
    int64_t prb_sum;
    int64_t fft_ops, viterbi_ops;
    /* Q16 变体暂不支持 NR 满带宽（仍是 K=7 卷积码 + Viterbi 主路径），
     * 因此 LDPC 口径字段恒为 0；浮点链路才是 NR/LDPC 的默认与门禁口径。
     * 详见 docs/phy-variants.md。 */
    int64_t ldpc_ops, ldpc_iters, cb_clamp_cnt;
    double  sigma2;
} wl_phy_stat_fx;

typedef struct {
    uint8_t  info[WL_FX_MAX_INFO];
    uint8_t  enc[WL_FX_MAX_ENC];
    uint8_t  coded[WL_FX_MAX_CODED];
    uint8_t  rx_info[WL_FX_MAX_INFO];
    int16_t  llr[WL_FX_MAX_CODED];
    int16_t  llr_dec[WL_FX_MAX_ENC];
    uint64_t dec[WL_FX_MAX_INFO];
    fxc_t    tx[WL_FX_MAX_FFT];
    fxc_t    rx[WL_FX_MAX_FFT];
    fxc_t    td[WL_FX_MAX_FFT + 64];
    fxc_t    grid[WL_FX_MAX_SYM][WL_FX_MAX_SC];
    fxc_t    h_ir[WL_FX_MAX_FFT];
    fxc_t    h_true[WL_FX_MAX_FFT];
    fxc_t    h_ls[WL_FX_MAX_SC];
    fxc_t    h_est[WL_FX_MAX_SC];
    fxc_t    eq[WL_FX_MAX_SC];
    wl_phy_stat_fx st;
} wl_phy_ctx_fx;

void wl_phy_init_fx(wl_phy_ctx_fx *p, const wl_phy_cfg_fx *c);

/* 跑一条完整链路，返回 1 = CRC 通过。 */
int wl_q16_link(wl_phy_ctx_fx *p, const wl_phy_cfg_fx *c, double snr_db,
                int qm, double rate, uint64_t seed);

/* 定点 FFT（Q16，块浮点），返回累计右移位数。 */
int wl_phy_fft_fx(fxc_t *x, int n, int inverse);

WL_EXTERN_C_END

#endif /* WLBENCH_PHY_FIXED_H */
