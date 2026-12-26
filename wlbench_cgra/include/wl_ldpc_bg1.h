/* wl_ldpc_bg1 —— NR BG1（46x68, Kb=22）CPU 参考译码器（P4.1 首步）。
 *
 * 只做算法参考：分层归一化 min-sum（scale=0.75），与
 * `GPCP_RTL/tools/models/nr_ldpc.py:layered_decode(bg=1)` 同口径。
 * 支持 38.212 两套提升集：i_LS=0（Zc 64/128）、i_LS=2（Zc 20/80）。
 *
 * 容量按 Zc<=128 固定（P4.1 抽样范围），无动态内存；后续 tiled 路径
 * 以此为 bit-exact 金版。
 */
#ifndef WLBENCH_LDPC_BG1_H
#define WLBENCH_LDPC_BG1_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WL_BG1_ROWS     46
#define WL_BG1_COLS     68
#define WL_BG1_KB       22
#define WL_BG1_MAX_ZC   128
#define WL_BG1_MAX_N    (WL_BG1_COLS * WL_BG1_MAX_ZC)   /* 8704 */
#define WL_BG1_MAX_E    316

/* 分层 min-sum 译码。llr 长度 WL_BG1_COLS*zc（前 2*zc 打孔位应为 0），
 * cw 输出长度 WL_BG1_COLS*zc（每字节 1 bit）。返回实际迭代次数；
 * zc 不在 {20,64,80,128} 时返回 -1。 */
int wl_ldpc_bg1_decode(int zc, const int32_t *llr, int max_iter, uint8_t *cw);

/* H·c^T == 0 检查（cw 每字节 1 bit）。返回 1 = 通过。 */
int wl_ldpc_bg1_syndrome_ok(int zc, const uint8_t *cw);

/* 生成确定性测试码字（编码器在 Python 模型侧；此处只做 LLR→译码验证）。 */

#ifdef __cplusplus
}
#endif

#endif /* WLBENCH_LDPC_BG1_H */
