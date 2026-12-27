/* wl_ldpc_bg1_cgra.h —— NR BG1/Zc=80 hybrid tiled decode (P4.1b)。 */
#ifndef WL_LDPC_BG1_CGRA_H
#define WL_LDPC_BG1_CGRA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WL_BG1_CGRA_ZC 80
#define WL_BG1_CGRA_COLS 68
#define WL_BG1_CGRA_N  5440     /* 68 * 80 */
#define WL_BG1_CGRA_MB 46
#define WL_BG1_CGRA_E  25840    /* (316 + 7 padding edges) * 80 */

/* post[5440] / msg[25280] 由调用方提供（aligned(8)）。
 * 返回实际迭代次数（早停成功时 < max_iter），-1 表示参数错误。 */
int wl_ldpc_bg1_decode_tiled_hybrid(const int32_t *llr, int max_iter,
                                    int32_t *post, int32_t *msg, uint8_t *cw);

#ifdef __cplusplus
}
#endif

#endif /* WL_LDPC_BG1_CGRA_H */
