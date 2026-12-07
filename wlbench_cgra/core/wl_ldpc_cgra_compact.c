/* wl_ldpc_cgra_compact —— layer_22 紧凑单层 ABI 的 host 视图重排包装
 * （契约 C-COMPACT-ABI@1）
 *
 * pack 只读 post/msg、写 data；unpack 只读 data、写 post/msg；中间无全局状态。
 * 定义 WL_LDPC_COMPACT_HOST_REF 时改走 host 黄金宏版（wl_ldpc_layer_22_cgra），
 * 否则调用阵列微码叶核 wl_ldpc_layer_22_compact。
 */
#include <stddef.h>
#include "wl_ldpc_cgra_compact.h"

#ifdef WL_LDPC_COMPACT_HOST_REF
#include "wl_ldpc_cgra.h"
#endif

#define COMPACT_ZC WL_LDPC_COMPACT_ZC
#define COMPACT_DEG WL_LDPC_COMPACT_DEG
#define COMPACT_LBASE WL_LDPC_COMPACT_LBASE
#define COMPACT_MSG_OFF WL_LDPC_COMPACT_MSG_OFF

/* layer_22 非零块列表：data 内第 k 组 80 字对应 post 的第 col 列、循环移位 sh。 */
static const int32_t k_col[COMPACT_DEG] = {1, 2, 32};
static const int32_t k_sh[COMPACT_DEG] = {0, 4, 0};

static void compact_pack(const int32_t *post, const int32_t *msg, int32_t *data)
{
    int k, r;

    for (k = 0; k < COMPACT_DEG; k++) {
        for (r = 0; r < COMPACT_ZC; r++) {
            data[k * COMPACT_ZC + r] =
                post[k_col[k] * COMPACT_ZC + ((r + k_sh[k]) % COMPACT_ZC)];
            data[COMPACT_MSG_OFF + k * COMPACT_ZC + r] =
                msg[COMPACT_LBASE + r * COMPACT_DEG + k];
        }
    }
}

static void compact_unpack(int32_t *post, int32_t *msg, const int32_t *data)
{
    int k, r;

    for (k = 0; k < COMPACT_DEG; k++) {
        for (r = 0; r < COMPACT_ZC; r++) {
            post[k_col[k] * COMPACT_ZC + ((r + k_sh[k]) % COMPACT_ZC)] =
                data[k * COMPACT_ZC + r];
            msg[COMPACT_LBASE + r * COMPACT_DEG + k] =
                data[COMPACT_MSG_OFF + k * COMPACT_ZC + r];
        }
    }
}

void wl_ldpc_layer_22_compact_host(int32_t *post, int32_t *msg)
{
    int32_t data[WL_LDPC_COMPACT_DATA_WORDS] = {0};

    if (post == NULL || msg == NULL) {
        return;
    }

    compact_pack(post, msg, data);

#ifdef WL_LDPC_COMPACT_HOST_REF
    /* 纯 C 参考直接更新真实 post/msg，重新 pack 后走统一的 unpack 路径。 */
    wl_ldpc_layer_22_cgra(post, msg, WL_LDPC_COMPACT_SCALE_Q16);
    compact_pack(post, msg, data);
#else
    wl_ldpc_layer_22_compact(data);
#endif

    compact_unpack(post, msg, data);
}