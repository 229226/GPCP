/* wl_heavy —— 代表真实基带算力密度的独立 workload
 *
 * 三个算子：宽子载波 FFT（默认 8192 点）、3GPP NR LDPC（BG2/Zc=208）、
 * MMSE MIMO 合并。运行期由 --heavy on 开启；不依赖任何硬件后端，
 * 不内置周期计数。
 *
 * 与主链路的分工（去重后不重复）：
 *   - FFT：主链路最大 4096 点（273 PRB），heavy 默认 8192 点 + mixed-radix；
 *   - LDPC：主链路 Zc=80（K=800），heavy Zc=208（K=2080），
 *     内核是同一份 include/wl_ldpc.h，只有提升因子不同；
 *   - MIMO：主链路是逐 RE 单抽头 MMSE 合并，heavy 是复数矩阵求逆。
 *
 * 纯 C11、无 libm、无动态内存、同一 seed 逐值可复现；
 * 结果字为自描述布局，常量与 enum 定义在下方，由契约生成器镜像到 Python。
 */
#ifndef WLBENCH_HEAVY_H
#define WLBENCH_HEAVY_H

#include <stdint.h>

#include "wl_compat.h"
#include "wl_ldpc.h"

WL_EXTERN_C_BEGIN

#define WL_HEAVY_MAX_FFT 8192

/* only_mask：0 = 全跑；按位选择单个算子，便于分项计时 */
#define WL_HEAVY_FFT  1
#define WL_HEAVY_LDPC 2
#define WL_HEAVY_MIMO 4

#define WL_HEAVY_MAGIC        0x574C4856u     /* "WLHV" */
#define WL_HEAVY_VERSION      2u
#define WL_HEAVY_RESULT_WORDS 32u

/* 自描述重负载结果字：头部 + 三段算子统计，尾部保留字清零。 */
enum {
    WL_H_MAGIC = 0,             /* @unit:raw @cat:exact @sign:u */
    WL_H_VERSION,               /* @unit:raw @cat:exact @sign:u */
    WL_H_LENGTH,                /* @unit:raw @cat:exact @sign:u */
    WL_H_FIELD_COUNT,           /* @unit:raw @cat:exact @sign:u */
    WL_H_CONFIG_HASH,           /* @unit:raw @cat:exact @sign:u */
    WL_H_SEED,                  /* @unit:raw @cat:exact @sign:u */
    WL_H_FFT_N,                 /* @unit:count @cat:count @sign:u */
    WL_H_FFT_OPS,               /* @unit:count @cat:count @sign:u */
    WL_H_FFT_CHECKSUM,          /* @unit:raw @cat:exact @sign:u */
    WL_H_LDPC_BLOCKS,           /* @unit:count @cat:count @sign:u */
    WL_H_LDPC_ITERS_LO,         /* @unit:bits @cat:bits @sign:u */
    WL_H_LDPC_ITERS_HI,         /* @unit:bits @cat:bits @sign:u */
    WL_H_LDPC_EDGES_LO,         /* @unit:bits @cat:bits @sign:u */
    WL_H_LDPC_EDGES_HI,         /* @unit:bits @cat:bits @sign:u */
    WL_H_LDPC_BITS_LO,          /* @unit:bits @cat:bits @sign:u */
    WL_H_LDPC_BITS_HI,          /* @unit:bits @cat:bits @sign:u */
    WL_H_LDPC_CHECKSUM,         /* @unit:raw @cat:exact @sign:u */
    WL_H_LDPC_ERRORS,           /* @unit:count @cat:count @sign:u */
    WL_H_LDPC_UNCORRECTED,      /* @unit:count @cat:count @sign:u */
    WL_H_MIMO_NRX,              /* @unit:count @cat:exact @sign:u */
    WL_H_MIMO_NTX,              /* @unit:count @cat:exact @sign:u */
    WL_H_MIMO_TRIALS,           /* @unit:count @cat:count @sign:u */
    WL_H_MIMO_OPS,              /* @unit:count @cat:count @sign:u */
    WL_H_MIMO_CHECKSUM,         /* @unit:raw @cat:exact @sign:u */
    WL_H_MIMO_ERRORS,           /* @unit:count @cat:count @sign:u */
    WL_H_MIMO_SYMS,             /* @unit:count @cat:count @sign:u */
    WL_H_SCHEDULE,              /* @unit:raw @cat:exact @sign:u */
    WL_H_END
};

typedef struct {
    int only_mask;
    int fft_n;
    int ldpc_blocks;
    int ldpc_iter;
    int ldpc_layered;
    double ldpc_snr_db;
    int mimo_nrx;
    int mimo_ntx;
    int mimo_trials;
    double mimo_snr_db;
    int seed;
} wl_heavy_cfg;

typedef struct {
    uint64_t fft_ops;
    uint64_t ldpc_edges;
    uint64_t ldpc_iters;
    uint64_t mimo_ops;
    uint32_t fft_checksum;
    uint32_t ldpc_checksum;
    uint32_t mimo_checksum;
    int64_t  ldpc_bits;
    int64_t  ldpc_errors;
    int64_t  ldpc_uncorrected;
    int64_t  mimo_syms;
    int64_t  mimo_errors;
} wl_heavy_stats;

void wl_heavy_default_config(wl_heavy_cfg *c);
void wl_heavy_init(void);

/* 跑一轮重负载；返回 0 成功，负值表示配置非法。 */
int wl_heavy_run(const wl_heavy_cfg *c, wl_heavy_stats *st);

/* 把自描述结果字写入 out；不足 WL_HEAVY_RESULT_WORDS 时返回负值。 */
int wl_heavy_result_pack(const wl_heavy_cfg *c, const wl_heavy_stats *st,
                         uint32_t *out, int out_cap);

/* 数值自检：FFT 对拍、LDPC 编解码回环（Zc=80 与 Zc=208）、MIMO 无噪恢复。
 * 返回 0 = 通过，否则为失败项的位掩码。 */
int wl_heavy_selftest(void);

WL_EXTERN_C_END

#endif /* WLBENCH_HEAVY_H */
