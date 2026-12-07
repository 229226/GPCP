/* wl_cgra_blk.h —— 下沉形状叶核契约 C-BLK@1
 *
 * cgracc(gpcp_4x4) 可下沉叶核的硬性形状：参数为 double/裸指针、禁止 restrict、
 * 数组索引全部展开为编译期常量、无 i32/i16 load/store、无不可展开的循环。
 *
 * 本头集中声明 C-BLK@1 全部入口：T11 提供 FFT 侧叶核与 host 编排，
 * T12 提供 MMSE/demap 标量叶核及 host 侧按 SC/符号循环的调度函数。
 */
#ifndef WL_CGRA_BLK_H
#define WL_CGRA_BLK_H

#include <stdint.h>

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

/* 8 点 radix-2 DIF 蝶形块：re/im 各 8 个字，常量索引 0..7，原地。
 * 输出为 3 位反转序，由 wl_fft4096_blk 的全局位反转统一还原自然序。 */
__attribute__((noipa)) void wl_fft8_blk(double *re, double *im);

/* 2×8 点 DIF 块（16 点）：一次 run 处理 2 块，每级输出 ×0.5（整体 ÷8），
 * 由 host 侧每块 BFP 归一化并在调用后乘回。仅 FFT_SINK 混合构建使用。 */
__attribute__((noipa)) void wl_fft8x2_blk(double *re, double *im);

/* host 侧 4096 点编排（不参与下沉）：9 级大跨距蝶形（含级间 twiddle）
 * + 512 个 8 点块 + 位反转。 */
void wl_fft4096_blk(double *re, double *im);
void wl_ifft4096_blk(double *re, double *im);

/* 单 SC 单抽头 MMSE：out[0]=re, out[1]=im（常量索引）。 */
void wl_mmse_sc_blk(double yr, double yi, double hr, double hi,
                    double sigma2, double *out);

/* 单符号 demap：固定 2/4/6 个输出 LLR（常量索引）。 */
void wl_demap_qpsk_blk(double yr, double yi, double sigma2, double *out);
void wl_demap_qam16_blk(double yr, double yi, double sigma2, double *out);
void wl_demap_qam64_blk(double yr, double yi, double sigma2, double *out);

/* 单符号 QAM 映射（间接查表，imm[13]）：bits 为 0/1，out[0]=re, out[1]=im。
 * 星座电平表由 wl_map_table_init 预置、主机桩每次调用前上传到 spad。 */
void wl_map_table_init(void);
__attribute__((noipa)) void wl_map_qpsk_blk(int b0, int b1, double *out);
__attribute__((noipa)) void wl_map_qam16_blk(int b0, int b1, int b2, int b3,
                                             double *out);
__attribute__((noipa)) void wl_map_qam64_blk(int b0, int b1, int b2,
                                             int b3, int b4, int b5, double *out);

/* host 侧调度（T12 实现）：按 SC/符号循环调用上述单点叶核。 */
void wl_mmse_run_blk(const double *yr, const double *yi,
                     const double *hr, const double *hi,
                     double sigma2, double *or_, double *oi, int n_sc);
void wl_demap_run_blk(const double *yr, const double *yi, double sigma2,
                      int16_t *llr, int nsym, int qm);
void wl_map_run_blk(const uint8_t *bits, int nbits, int qm,
                    double *ore, double *oim);

WL_EXTERN_C_END

#endif /* WL_CGRA_BLK_H */