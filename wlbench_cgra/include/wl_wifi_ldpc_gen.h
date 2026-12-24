#ifndef WL_WIFI_LDPC_GEN_H
#define WL_WIFI_LDPC_GEN_H

/* wl_wifi_ldpc_gen.h —— 通用 WiFi LDPC（12x24 基图族）golden 解码器接口。
 *
 * 逐位语义与宏版 wl_wifi_ldpc.c 相同（分层归一化 min-sum、scale=(a*3)/4
 * 整数截断、x 与 post 钳 ±32000、msg 自然序 [layer][row][k]），但由基图表
 * + Z 驱动，不针对具体码长写死；用于新码长（N1296 等）的差分基线。
 */
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int zc;              /* 提升因子 Z */
    int mb;              /* 基图行块数 */
    int nb;              /* 基图列块数 */
    int n;               /* 码长 = nb*zc */
    int e;               /* 边数 = 非零块数*zc */
    const int8_t *base;  /* [mb][nb] 行主序，-1 = 全零块 */
} wl_wifi_code_t;

/* 分层 min-sum 解码：llr 就地作 post；msg 是 [e] 字工作区（入口清零）；
 * 返回实际迭代次数（最后一轮不判伴随式）。 */
int wl_wifi_gen_decode(const wl_wifi_code_t *c, int32_t *llr, int32_t *msg,
                       int max_iter, uint8_t *cw);

/* 伴随式校验（按基图移位表逐校验行异或）。 */
int wl_wifi_gen_syndrome_ok(const wl_wifi_code_t *c, const uint8_t *cw);

#ifdef __cplusplus
}
#endif

#endif /* WL_WIFI_LDPC_GEN_H */
