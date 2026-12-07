/* wlbench 内部共享声明（不对外暴露）。
 *
 * 只包含核心层跨文件使用的类型、函数与全局量。公开 API 见 include/wlbench.h。
 * 纯 C11；不使用 libc/libm。
 */
#ifndef WLBENCH_INTERNAL_H
#define WLBENCH_INTERNAL_H

#include "wlbench.h"
#include "wl_math.h"
#if WL_PHY_Q16
#include "wl_phy_fixed.h"
#endif

/* ---- CRC24A kernel（TB 级）与 CRC24B kernel（CB 级） ---- */
uint32_t crc24_step(uint32_t crc, uint32_t word);
uint32_t crc24_tail(uint32_t crc);
uint32_t crc24b_step(uint32_t crc, uint32_t word);
uint32_t crc24b_tail(uint32_t crc);

/* ---- 基础工具与 RNG ---- */
void wl_memzero(void *p, uint64_t bytes);
wl_cplx wl_mkc(double re, double im);
wl_cplx wl_cadd(wl_cplx a, wl_cplx b);
wl_cplx wl_cmul(wl_cplx a, wl_cplx b);
double wl_cabs2(wl_cplx a);

void wl_rng_seed(wl_rng *r, uint64_t seed);
uint32_t wl_rng_u32(wl_rng *r);
double wl_rng_random(wl_rng *r);
double wl_rng_uniform(wl_rng *r, double lo, double hi);
int wl_rng_randrange(wl_rng *r, int hi);
int wl_rng_randint(wl_rng *r, int lo, int hi);

/* ---- 链路表与 AMC ---- */
extern wl_mcs g_nr_table[WL_NR_MCS];
extern wl_mcs g_lte_table[WL_LTE_MCS];
extern const double g_eesm_beta[4];
int wl_qm_index(int qm);
double wl_required_sinr(int qm, int rate);
void wl_link_init(void);
double wl_bler_req(double sinr_db, double req_db);
double wl_bler_of(double sinr_db, int qm, int rate);
const wl_mcs *wl_pick_mcs(const wl_mcs *tab, int n, double sinr_db);
const wl_mcs *wl_pick_mcs_eff(const wl_mcs *tab, int n, const double eff[4]);
int wl_cce_level(double sinr_db);
uint32_t wl_config_hash(const wl_config *c);

/* ---- 信道与调度辅助 ---- */
double wl_lin_db(const double *v, int n);
double wl_eesm_db(const double *v, int n, double beta);
void wl_ch_calc(wl_channel *ch, int normalize);
void wl_ch_realize(wl_channel *ch, wl_rng *rng);
void wl_ch_init(wl_channel *ch, wl_rng *rng, int n_rb, double snr_db,
                double sc_hz, double ds_ns, double doppler_hz, double slot_s,
                int channel_model);
void wl_ch_advance(wl_channel *ch);
double wl_ch_sinr_rb(const wl_channel *ch, int rb, double penalty_db);
double wl_ch_spread_db(const wl_channel *ch);
double wl_ch_rbg_spread_db(const wl_channel *ch, int rbg_size);
double wl_doppler_hz(const wl_state *s);
int wl_take_cce(wl_state *s, int level);
void wl_olla_update(wl_state *s, wl_ue *u, int ack);
void wl_lat_add(int64_t *n, double *sum, double *mx, double v);
void wl_eff_sinr(const wl_state *s, const wl_channel *ch, const int *rbs, int n,
                 double penalty, double extra, const double *gain_db,
                 double out[4]);
void wl_amc_eff(const wl_state *s, const wl_ue *u, const double in[4],
                double out[4]);
void wl_layer_sinr(const wl_state *s, const double in[4], int rank,
                   double out[4]);
int wl_pick_rank(const wl_state *s, const double eff[4]);
int wl_ue_dl_due(const wl_ue *u, int slot);

/* ---- 结果打包辅助 ---- */
uint32_t wl_ppm(double num, double den);
uint32_t wl_i32(double v);
void wl_put_u64(uint32_t *w, int idx, uint64_t v);
uint32_t wl_clamp_u32(double v);

/* ---- 分项 trace（wl_mac.c 拥有，wl_bench.c 回放）---- */
extern wl_bench_job g_bench_jobs[WL_BENCH_MAX_JOBS];
extern int g_bench_njobs;
extern int g_bench_job_idx;
extern int g_bench_mode;
extern wl_stim g_bench_stim;
int wl_phy_exec(wl_state *s, const wl_phy_cfg *c, double snr_db,
                int qm, double rate, uint64_t seed, int uid, int is_retx);

#if WL_PHY_Q16
extern wl_phy_ctx_fx g_fx;
void fx_cfg_from(wl_phy_cfg_fx *o, const wl_phy_cfg *i);
#endif

#endif /* WLBENCH_INTERNAL_H */
