/* wl_ldpc —— 3GPP NR LDPC 唯一内核（TS 38.212 BG2，Zc 参数化）
 *
 * 主链路（wl_phy.c）与重负载算子（wl_heavy.c）都只能调用本模块：
 * 一份 Tanner 图构建、编码、信道 LLR、校验与译码实现，两个工作点：
 *   - 主链路：Zc = WL_LDPC_Z_HOST  = 80  （K=800, N=4160, E=15760）
 *   - 重负载：Zc = WL_LDPC_Z_HEAVY = 208 （K=2080, N=10816, E=40976）
 * 工作区数组按 Zc=208 定容（编译期固定），wl_ldpc_build(Zc) 只填充前
 * Zc 对应部分，因此"一份内存、两个工作点"。
 *
 * 约束：纯 C11、固定容量、无动态内存、无 libc/libm；同一 seed 逐位可复现。
 */
#ifndef WLBENCH_LDPC_H
#define WLBENCH_LDPC_H

#include <stdint.h>

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

/* ---------------------------------------------------------------- 基矩阵尺寸
 * 与 Zc 无关，来自 TS 38.212 Table 5.3.2-2（BG2, i_LS=2）。
 * 基矩阵数据由 tools/gen_ldpc_bg2.py 生成到 wl_ldpc_bg2.h。
 */
#define WL_LDPC_KB      10      /* 系统列数 */
#define WL_LDPC_MB      42      /* 校验行数 */
#define WL_LDPC_NB      52      /* 总列数 */
#define WL_LDPC_NONZERO 197     /* 非零块数（= 边数 / Zc） */

/* ---------------------------------------------------------------- 两个工作点 */
#define WL_LDPC_Z_HOST   80     /* 主链路 BG2/Zc=80 */
#define WL_LDPC_Z_HEAVY  208    /* 重负载 BG2/Zc=208（与主链路不重复） */
#define WL_LDPC_Z_MAX    WL_LDPC_Z_HEAVY

/* 主链路工作点派生长度 */
#define WL_LDPC_K_HOST       (WL_LDPC_KB * WL_LDPC_Z_HOST)          /* 800  */
#define WL_LDPC_N_HOST       (WL_LDPC_NB * WL_LDPC_Z_HOST)          /* 4160 */
#define WL_LDPC_M_HOST       (WL_LDPC_MB * WL_LDPC_Z_HOST)          /* 3360 */
#define WL_LDPC_E_HOST       (WL_LDPC_NONZERO * WL_LDPC_Z_HOST)     /* 15760 */
#define WL_LDPC_PUNCT_HOST   (2 * WL_LDPC_Z_HOST)                   /* 160  */
/* 打孔后进入信道/速率匹配的比特数 */
#define WL_LDPC_TX_HOST      (WL_LDPC_N_HOST - WL_LDPC_PUNCT_HOST)  /* 4000 */

/* 重负载工作点派生长度 */
#define WL_LDPC_K_HEAVY      (WL_LDPC_KB * WL_LDPC_Z_HEAVY)         /* 2080  */
#define WL_LDPC_N_HEAVY      (WL_LDPC_NB * WL_LDPC_Z_HEAVY)         /* 10816 */
#define WL_LDPC_M_HEAVY      (WL_LDPC_MB * WL_LDPC_Z_HEAVY)         /* 8736  */
#define WL_LDPC_E_HEAVY      (WL_LDPC_NONZERO * WL_LDPC_Z_HEAVY)    /* 40976 */
#define WL_LDPC_PUNCT_HEAVY  (2 * WL_LDPC_Z_HEAVY)                  /* 416   */

/* 工作区容量上限（按 Zc=208 定容） */
#define WL_LDPC_K_MAX  (WL_LDPC_KB * WL_LDPC_Z_MAX)                 /* 2080  */
#define WL_LDPC_N_MAX  (WL_LDPC_NB * WL_LDPC_Z_MAX)                 /* 10816 */
#define WL_LDPC_M_MAX  (WL_LDPC_MB * WL_LDPC_Z_MAX)                 /* 8736  */
#define WL_LDPC_E_MAX  (WL_LDPC_NONZERO * WL_LDPC_Z_MAX)            /* 40976 */

/* 单 CB 信息比特上限（系统比特 K 减去 CB 级 CRC24B）。
 * 主链路按 C ≤ WL_MAX_CB 个 CB 分割，TB 信息上限 62056 bits 由
 * wl_phy.h 用 WL_MAX_CB 推出（见 WL_LDPC_TB_INFO_MAX）；
 * 该上限在 wl_config.c 与 wl_phy.c 双重校验，超限显式拒绝，禁止静默截断。 */
#define WL_LDPC_CB_INFO_MAX  (WL_LDPC_K_HOST - 24)                  /* 776 */

/* ---------------------------------------------------------------- 长度查询 */
int wl_ldpc_k(int zc);       /* 系统比特数  KB*Zc */
int wl_ldpc_n(int zc);       /* 码字比特数  NB*Zc */
int wl_ldpc_m(int zc);       /* 校验比特数  MB*Zc */
int wl_ldpc_e(int zc);       /* 边数        NONZERO*Zc */
int wl_ldpc_punct(int zc);   /* 打孔比特数  2*Zc */

/* ---------------------------------------------------------------- 内核 API
 * 全部函数内部会按需调用 wl_ldpc_build(zc)（幂等，仅在 zc 变化时重建），
 * 调用方只需保证 zc ∈ {WL_LDPC_Z_HOST, WL_LDPC_Z_HEAVY} 之类的合法提升因子。
 */

/* 构建 zc 对应的 Tanner 图（不合法 zc 返回 -1，成功返回 0）。 */
int wl_ldpc_build(int zc);

/* 编码：info 长度 KB*Zc，输出 cw 长度 NB*Zc（系统位在前，含 2*Zc 待打孔位）。 */
void wl_ldpc_encode(int zc, const uint8_t *info, uint8_t *cw);
/* Zc=80 专用紧凑输出（52×10 字节，每字节 8 bit、bit0 在前）。 */
void wl_ldpc_encode_packed(int zc, const uint8_t *info, uint8_t *cw);

/* AWGN 信道：把码字转成整数 LLR（前 2*Zc 个打孔位置写 0 = 擦除）。
 * 供重负载算子与自检使用；主链路的 LLR 来自 OFDM 解调。 */
void wl_ldpc_channel(int zc, const uint8_t *cw, double snr_db,
                     uint32_t seed, int32_t *llr);

/* 校验 H·c^T == 0。返回 1 = 通过。 */
int wl_ldpc_syndrome_ok(int zc, const uint8_t *cw);

/* 归一化 min-sum 译码（3/4 归一化因子）。
 * llr 长度 NB*Zc（由调用方给，前 2*Zc 一般为 0）；layered != 0 用分层调度。
 * 返回实际迭代次数；码字写入 cw（长度 NB*Zc）。 */
int wl_ldpc_decode(int zc, const int32_t *llr, int max_iter, int layered,
                   uint8_t *cw);

/* ---------------------------------------------------------------- 确定性 RNG
 * 32 位 LCG + Box-Muller，供 LDPC 信道模型与各算子自检共用；
 * 与 wl_rng.c 的 PCG32 彼此独立，互不干扰随机流。
 */
typedef struct {
    uint32_t s;
} wl_hrng;

void     wl_hrng_seed(wl_hrng *r, uint32_t seed);
uint32_t wl_hrng_u32(wl_hrng *r);
double   wl_hrng_uni(wl_hrng *r);
double   wl_hrng_gauss(wl_hrng *r);

/* FNV-1a 32 位校验和（golden 对拍用）。 */
uint32_t wl_fnv_bits(const uint8_t *p, int n);

WL_EXTERN_C_END

#endif /* WLBENCH_LDPC_H */
