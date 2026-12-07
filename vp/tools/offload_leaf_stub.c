/* offload_leaf_stub —— offload-aware 标定叶核桩（T11）
 *
 * run_vp_cgra 时 LDPC 42 层核与 PHY 块核（FFT/MMSE/demap/map/CRC）被 CGRA
 * 下沉，CPU 侧不执行这些计算。calibrate 以 -DWL_CGRA_LEAF=1 编译，qemu
 * 标定只应统计 CPU 侧非下沉工作（编排/调度/拷贝）。本桩把这些下沉叶核
 * 替换为空实现，使 dynamic insn 回落到 CPU 侧真实量级。
 *
 * 桩仅用于标定，不参与功能产物；默认 host 宏路径不受影响。
 */
#include <stdint.h>
#include <stddef.h>

/* ---- LDPC decode 叶核（wl_ldpc_cgra.c）---- */
int wl_ldpc_decode_cgra(const int32_t *llr, int max_iter, uint8_t *cw)
{
    (void)llr; (void)cw;
    return max_iter;
}

/* ---- FFT 块核（wl_fft_blk.c）---- */
void wl_fft8_blk(double *re, double *im) { (void)re; (void)im; }
void wl_fft4096_blk(double *re, double *im) { (void)re; (void)im; }
void wl_ifft4096_blk(double *re, double *im) { (void)re; (void)im; }

/* ---- MMSE / demap 块核（wl_scalar_blk.c）---- */
void wl_mmse_sc_blk(double yr, double yi, double hr, double hi,
                    double sigma2, double *out)
{
    (void)yr; (void)yi; (void)hr; (void)hi; (void)sigma2;
    if (out) { out[0] = 0.0; out[1] = 0.0; }
}

void wl_mmse_run_blk(const double *yr, const double *yi,
                     const double *hr, const double *hi,
                     double sigma2, double *or_, double *oi, int n_sc)
{
    (void)yr; (void)yi; (void)hr; (void)hi; (void)sigma2;
    (void)or_; (void)oi; (void)n_sc;
}

void wl_demap_qpsk_blk(double yr, double yi, double sigma2, double *out)
{
    (void)yr; (void)yi; (void)sigma2;
    if (out) { out[0] = 0.0; out[1] = 0.0; }
}

void wl_demap_qam16_blk(double yr, double yi, double sigma2, double *out)
{
    (void)yr; (void)yi; (void)sigma2;
    if (out) { out[0] = 0.0; out[1] = 0.0; }
}

void wl_demap_qam64_blk(double yr, double yi, double sigma2, double *out)
{
    (void)yr; (void)yi; (void)sigma2;
    if (out) { out[0] = 0.0; out[1] = 0.0; }
}

void wl_demap_run_blk(const double *yr, const double *yi, double sigma2,
                      int16_t *llr, int nsym, int qm)
{
    (void)yr; (void)yi; (void)sigma2; (void)llr; (void)nsym; (void)qm;
}

/* ---- map 块核（wl_map_blk.c）---- */
void wl_map_qpsk_blk(int b0, int b1, double *out)
{
    (void)b0; (void)b1;
    if (out) { out[0] = 0.0; out[1] = 0.0; }
}

void wl_map_qam16_blk(int b0, int b1, int b2, int b3, double *out)
{
    (void)b0; (void)b1; (void)b2; (void)b3;
    if (out) { out[0] = 0.0; out[1] = 0.0; }
}

void wl_map_qam64_blk(int b0, int b1, int b2, int b3, int b4, int b5,
                      double *out)
{
    (void)b0; (void)b1; (void)b2; (void)b3; (void)b4; (void)b5;
    if (out) { out[0] = 0.0; out[1] = 0.0; }
}

void wl_map_table_init(void) { }

void wl_map_run_blk(const uint8_t *bits, int nbits, int qm,
                    double *ore, double *oim)
{
    (void)bits; (void)nbits; (void)qm;
    if (ore) *ore = 0.0;
    if (oim) *oim = 0.0;
}

/* ---- CRC 块核（wl_crc.c）---- */
uint32_t crc24_parity(uint32_t x) { (void)x; return 0; }
uint32_t crc24_step(uint32_t crc, uint32_t word) { (void)crc; (void)word; return 0; }
uint32_t crc24_tail(uint32_t crc) { (void)crc; return 0; }
uint32_t crc24b_step(uint32_t crc, uint32_t word) { (void)crc; (void)word; return 0; }
uint32_t crc24b_tail(uint32_t crc) { (void)crc; return 0; }