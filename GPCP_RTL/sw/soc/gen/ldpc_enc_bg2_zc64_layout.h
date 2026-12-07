/* 由 cgra/tools/layout_contract.py 生成，勿手改。
 * kernel: ldpc_enc_bg2_zc64；target: gpcp-cgra-4x4-v1。
 * 每个叶子/汇的 flat spad 下标 = BASE + STRIDE*实例号；
 * 字位/区域由 cgra/target.yaml 决定，C 侧不要写死坐标。
 * kind: ldpc_enc，码字块 = 1~2 字（Zc<=31 / Zc=64）
 */
#ifndef LDPC_ENC_BG2_ZC64_LAYOUT_H
#define LDPC_ENC_BG2_ZC64_LAYOUT_H

#define LDPC_ENC_BG2_ZC64_LAYOUT_TARGET      "gpcp-cgra-4x4-v1"
#define LDPC_ENC_BG2_ZC64_LAYOUT_NPES        16u
#define LDPC_ENC_BG2_ZC64_LAYOUT_WORDS       32u
#define LDPC_ENC_BG2_ZC64_LAYOUT_BANKS       32u

#define LDPC_ENC_BG2_ZC64_SPAD_CW_BASE   512u
#define LDPC_ENC_BG2_ZC64_SPAD_CW_STRIDE 2u
#define LDPC_ENC_BG2_ZC64_SPAD_CW(i)     (512u + 2u * (i))
#define LDPC_ENC_BG2_ZC64_SPAD_IN_BASE   480u
#define LDPC_ENC_BG2_ZC64_SPAD_IN_STRIDE 1u
#define LDPC_ENC_BG2_ZC64_SPAD_IN(i)     (480u + 1u * (i))
#define LDPC_ENC_BG2_ZC64_SPAD_SYN_BASE   616u
#define LDPC_ENC_BG2_ZC64_SPAD_SYN_STRIDE 1u
#define LDPC_ENC_BG2_ZC64_SPAD_SYN(i)     (616u + 1u * (i))

#endif /* LDPC_ENC_BG2_ZC64_LAYOUT_H */
