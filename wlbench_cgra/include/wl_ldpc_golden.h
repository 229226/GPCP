/* 自动生成：由 tools/ldpc_golden.c（make ldpc-golden）产出的对拍向量校验和。勿手改。 */
#ifndef WLBENCH_LDPC_GOLDEN_H
#define WLBENCH_LDPC_GOLDEN_H

/* 输入信息比特由与 C 相同的 LCG（seed=12345）生成，长度 KB*Zc。 */
#define WL_GOLDEN_INFO_SEED  12345u
#define WL_GOLDEN_DEC_ITERS  12

/* ---- 主链路工作点 BG2/Zc=80（K=800, N=4160, E=15760） ---- */
#define WL_GOLDEN_CW_FNV_Z80    0xD43ACC45u
#define WL_GOLDEN_DEC_FNV_Z80   0xD43ACC45u

/* ---- 重负载工作点 BG2/Zc=208（K=2080, N=10816, E=40976） ---- */
#define WL_GOLDEN_CW_FNV_Z208   0x80EA3045u
#define WL_GOLDEN_DEC_FNV_Z208  0x80EA3045u

#endif /* WLBENCH_LDPC_GOLDEN_H */
