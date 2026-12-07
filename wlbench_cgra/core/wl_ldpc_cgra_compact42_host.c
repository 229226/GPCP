/* wl_ldpc_cgra_compact42_host —— 42 层紧凑单层 ABI 的 host 视图重排包装
 * （契约 C-LAYER42-HOST@1）
 *
 * pack 只读 post/msg、写 data；unpack 只读 data、写 post/msg；中间无全局状态。
 * 定义 WL_LDPC_COMPACT_HOST_REF 时改走 host 黄金宏版（wl_ldpc_layer_L_cgra，
 * scale=49152），否则调用阵列微码叶核 wl_ldpc_layer_L_compact。
 *
 * 每层 DEG/LBASE/col/sh 与 wl_ldpc_cgra.c 的同层定义逐字一致。
 */
#include <stddef.h>
#include "wl_ldpc_cgra_compact42_host.h"

#ifdef WL_LDPC_COMPACT_HOST_REF
#include "wl_ldpc_cgra.h"
#endif

#define L42_ZC WL_LDPC_COMPACT42_HOST_ZC

#define L42_STRIDE WL_LDPC_COMPACT42_HOST_STRIDE

#define L42_MSG_OFF(d) WL_LDPC_COMPACT42_HOST_MSG_OFF(d)

/* 展开括号包裹的初值列表，便于宏调用中分别传入 col/sh 序列。 */
#define WL_L42_LIST(...) __VA_ARGS__

static void l42_pack(const int32_t *post, const int32_t *msg, int32_t *data,
                     int deg, int lbase, const int32_t *col, const int32_t *sh)
{
    int k, r;

    for (k = 0; k < deg; k++) {
        for (r = 0; r < L42_ZC; r++) {
            data[k * L42_STRIDE + r] =
                post[col[k] * L42_ZC + ((r + sh[k]) % L42_ZC)];
            data[L42_MSG_OFF(deg) + k * L42_STRIDE + r] =
                msg[lbase + r * deg + k];
        }
    }
}

static void l42_unpack(int32_t *post, int32_t *msg, const int32_t *data,
                       int deg, int lbase, const int32_t *col, const int32_t *sh)
{
    int k, r;

    for (k = 0; k < deg; k++) {
        for (r = 0; r < L42_ZC; r++) {
            post[col[k] * L42_ZC + ((r + sh[k]) % L42_ZC)] =
                data[k * L42_STRIDE + r];
            msg[lbase + r * deg + k] =
                data[L42_MSG_OFF(deg) + k * L42_STRIDE + r];
        }
    }
}

/* 异步叶核 begin/end（由 cgracc hostgen 生成）前向声明：
 * begin = upload_async + 非阻塞 run_row_page_bank_async(bank 0/1)；end = array_wait + dma_wait + download。
 * compact_host 在非 REF 构建下复用同一对桩，使单 CB 紧凑层也获得 DMA↔阵列重叠。 */
#define WL_L42_ASYNC_PROTO(L)                                                  \
    int wl_ldpc_layer_##L##_compact_async_begin(int32_t *data, int page);      \
    int wl_ldpc_layer_##L##_compact_async_end(int32_t *data, int page);
WL_L42_ASYNC_PROTO(0)  WL_L42_ASYNC_PROTO(1)  WL_L42_ASYNC_PROTO(2)
WL_L42_ASYNC_PROTO(3)  WL_L42_ASYNC_PROTO(4)  WL_L42_ASYNC_PROTO(5)
WL_L42_ASYNC_PROTO(6)  WL_L42_ASYNC_PROTO(7)  WL_L42_ASYNC_PROTO(8)
WL_L42_ASYNC_PROTO(9)  WL_L42_ASYNC_PROTO(10) WL_L42_ASYNC_PROTO(11)
WL_L42_ASYNC_PROTO(12) WL_L42_ASYNC_PROTO(13) WL_L42_ASYNC_PROTO(14)
WL_L42_ASYNC_PROTO(15) WL_L42_ASYNC_PROTO(16) WL_L42_ASYNC_PROTO(17)
WL_L42_ASYNC_PROTO(18) WL_L42_ASYNC_PROTO(19) WL_L42_ASYNC_PROTO(20)
WL_L42_ASYNC_PROTO(21) WL_L42_ASYNC_PROTO(22) WL_L42_ASYNC_PROTO(23)
WL_L42_ASYNC_PROTO(24) WL_L42_ASYNC_PROTO(25) WL_L42_ASYNC_PROTO(26)
WL_L42_ASYNC_PROTO(27) WL_L42_ASYNC_PROTO(28) WL_L42_ASYNC_PROTO(29)
WL_L42_ASYNC_PROTO(30) WL_L42_ASYNC_PROTO(31) WL_L42_ASYNC_PROTO(32)
WL_L42_ASYNC_PROTO(33) WL_L42_ASYNC_PROTO(34) WL_L42_ASYNC_PROTO(35)
WL_L42_ASYNC_PROTO(36) WL_L42_ASYNC_PROTO(37) WL_L42_ASYNC_PROTO(38)
WL_L42_ASYNC_PROTO(39) WL_L42_ASYNC_PROTO(40) WL_L42_ASYNC_PROTO(41)
#undef WL_L42_ASYNC_PROTO

#ifdef WL_LDPC_COMPACT_HOST_REF
/* 黄金版直接更新真实 post/msg；重新 pack 后走统一的 unpack 路径。 */
#define WL_L42_DISPATCH(L, D, LBASE, COLS, SHS)                                \
    do {                                                                       \
        wl_ldpc_layer_##L##_cgra(post, msg, WL_LDPC_COMPACT42_HOST_SCALE_Q16); \
        l42_pack(post, msg, data, (D), (LBASE), (COLS), (SHS));                \
    } while (0)
#else
/* 非 REF（VP/混合）构建：紧凑层经异步层桩执行——pack 后 async_begin(0) 发起
 * upload_async + 非阻塞 run_row_page_bank_async（按层取指 bank 0/1），再
 * async_end(0) 做 array_wait+dma_wait+download，实现 DMA↔阵列重叠。
 * HAL 失败则回退同步叶核，保证数值/健壮性。 */
#define WL_L42_DISPATCH(L, D, LBASE, COLS, SHS)                                \
    do {                                                                       \
        if (wl_ldpc_layer_##L##_compact_async_begin(data, 0) == 0) {           \
            if (wl_ldpc_layer_##L##_compact_async_end(data, 0) != 0)           \
                wl_ldpc_layer_##L##_compact(data);                             \
        } else {                                                               \
            wl_ldpc_layer_##L##_compact(data);                                 \
        }                                                                      \
    } while (0)
#endif

#define WL_L42_HOST(L, D, LBASE, COLS, SHS)                                    \
    void wl_ldpc_layer_##L##_compact_host(int32_t *post, int32_t *msg)         \
    {                                                                          \
        static const int32_t l42_col_[] = { WL_L42_LIST COLS };                \
        static const int32_t l42_sh_[] = { WL_L42_LIST SHS };                  \
        int32_t data[WL_LDPC_COMPACT42_HOST_DATA_WORDS(D)] = {0};              \
                                                                               \
        if (post == NULL || msg == NULL)                                       \
            return;                                                            \
                                                                               \
        l42_pack(post, msg, data, (D), (LBASE), l42_col_, l42_sh_);            \
        WL_L42_DISPATCH(L, D, LBASE, l42_col_, l42_sh_);                       \
        l42_unpack(post, msg, data, (D), (LBASE), l42_col_, l42_sh_);          \
    }

/* ------------------------------------------------------------- 42 层 */
WL_L42_HOST(0, 8, 0,
            (0, 1, 2, 3, 6, 9, 10, 11),
            (0, 0, 0, 0, 0, 0, 0, 0))
WL_L42_HOST(1, 10, 640,
            (0, 3, 4, 5, 6, 7, 8, 9, 11, 12),
            (57, 44, 0, 0, 8, 0, 0, 55, 0, 0))
WL_L42_HOST(2, 8, 1440,
            (0, 1, 3, 4, 8, 10, 12, 13),
            (20, 14, 19, 9, 28, 1, 0, 0))
WL_L42_HOST(3, 10, 2080,
            (1, 2, 4, 5, 6, 7, 8, 9, 10, 13),
            (38, 15, 22, 66, 12, 57, 53, 46, 0, 0))
WL_L42_HOST(4, 4, 2880,
            (0, 1, 11, 14),
            (0, 56, 77, 0))
WL_L42_HOST(5, 6, 3200,
            (0, 1, 5, 7, 11, 15),
            (0, 51, 62, 61, 64, 0))
WL_L42_HOST(6, 6, 3680,
            (0, 5, 7, 9, 11, 16),
            (0, 44, 19, 45, 68, 0))
WL_L42_HOST(7, 6, 4160,
            (1, 5, 7, 11, 13, 17),
            (0, 45, 68, 16, 78, 0))
WL_L42_HOST(8, 4, 4640,
            (0, 1, 12, 18),
            (0, 65, 7, 0))
WL_L42_HOST(9, 5, 4960,
            (1, 8, 10, 11, 19),
            (0, 17, 51, 5, 0))
WL_L42_HOST(10, 5, 5360,
            (0, 1, 6, 7, 20),
            (0, 17, 76, 20, 0))
WL_L42_HOST(11, 5, 5760,
            (0, 7, 9, 13, 21),
            (0, 7, 4, 2, 0))
WL_L42_HOST(12, 4, 6160,
            (1, 3, 11, 22),
            (0, 33, 48, 0))
WL_L42_HOST(13, 5, 6480,
            (0, 1, 8, 13, 23),
            (0, 32, 22, 26, 0))
WL_L42_HOST(14, 5, 6880,
            (1, 6, 11, 13, 24),
            (0, 58, 57, 27, 0))
WL_L42_HOST(15, 4, 7280,
            (0, 10, 11, 25),
            (0, 73, 19, 0))
WL_L42_HOST(16, 5, 7600,
            (1, 9, 11, 12, 26),
            (0, 79, 31, 63, 0))
WL_L42_HOST(17, 5, 8000,
            (1, 5, 11, 12, 27),
            (0, 24, 29, 18, 0))
WL_L42_HOST(18, 4, 8400,
            (0, 6, 7, 28),
            (0, 18, 6, 0))
WL_L42_HOST(19, 4, 8720,
            (0, 1, 10, 29),
            (0, 78, 74, 0))
WL_L42_HOST(20, 4, 9040,
            (1, 4, 11, 30),
            (0, 68, 24, 0))
WL_L42_HOST(21, 4, 9360,
            (0, 8, 13, 31),
            (0, 17, 33, 0))
WL_L42_HOST(22, 3, 9680,
            (1, 2, 32),
            (0, 4, 0))
WL_L42_HOST(23, 4, 9920,
            (0, 3, 5, 33),
            (0, 75, 78, 0))
WL_L42_HOST(24, 4, 10240,
            (1, 2, 9, 34),
            (0, 69, 7, 0))
WL_L42_HOST(25, 3, 10560,
            (0, 5, 35),
            (0, 65, 0))
WL_L42_HOST(26, 5, 10800,
            (2, 7, 12, 13, 36),
            (0, 20, 13, 7, 0))
WL_L42_HOST(27, 3, 11200,
            (0, 6, 37),
            (0, 32, 0))
WL_L42_HOST(28, 4, 11440,
            (1, 2, 5, 38),
            (0, 46, 30, 0))
WL_L42_HOST(29, 3, 11760,
            (0, 4, 39),
            (0, 74, 0))
WL_L42_HOST(30, 5, 12000,
            (2, 5, 7, 9, 40),
            (0, 35, 51, 54, 0))
WL_L42_HOST(31, 3, 12400,
            (1, 13, 41),
            (0, 20, 0))
WL_L42_HOST(32, 4, 12640,
            (0, 5, 12, 42),
            (0, 20, 42, 0))
WL_L42_HOST(33, 4, 12960,
            (2, 7, 10, 43),
            (0, 8, 13, 0))
WL_L42_HOST(34, 4, 13280,
            (0, 12, 13, 44),
            (0, 19, 78, 0))
WL_L42_HOST(35, 4, 13600,
            (1, 5, 11, 45),
            (0, 77, 6, 0))
WL_L42_HOST(36, 4, 13920,
            (0, 2, 7, 46),
            (0, 63, 2, 0))
WL_L42_HOST(37, 3, 14240,
            (10, 13, 47),
            (0, 64, 0))
WL_L42_HOST(38, 4, 14480,
            (1, 5, 11, 48),
            (0, 13, 19, 0))
WL_L42_HOST(39, 4, 14800,
            (0, 7, 12, 49),
            (0, 24, 58, 0))
WL_L42_HOST(40, 4, 15120,
            (2, 10, 13, 50),
            (0, 36, 63, 0))
WL_L42_HOST(41, 4, 15440,
            (1, 5, 11, 51),
            (0, 2, 55, 0))

#ifdef WL_LDPC_COMPACT_HOST_REF
/* REF 模式不生成异步叶核：run_sync 退回同步 host 包装，launch/join 不支持。 */
int wl_ldpc_layer_launch(int L, int32_t *post, int32_t *msg, int page)
{
    (void)L; (void)post; (void)msg; (void)page;
    return -1;
}
int wl_ldpc_layer_join(int L, int32_t *post, int32_t *msg)
{
    (void)L; (void)post; (void)msg;
    return -1;
}
int wl_ldpc_layer_run_sync(int L, int32_t *post, int32_t *msg, int page)
{
    (void)page;
    switch (L) {
    case 0: wl_ldpc_layer_0_compact_host(post, msg); return 0;
    case 1: wl_ldpc_layer_1_compact_host(post, msg); return 0;
    case 2: wl_ldpc_layer_2_compact_host(post, msg); return 0;
    case 3: wl_ldpc_layer_3_compact_host(post, msg); return 0;
    case 4: wl_ldpc_layer_4_compact_host(post, msg); return 0;
    case 5: wl_ldpc_layer_5_compact_host(post, msg); return 0;
    case 6: wl_ldpc_layer_6_compact_host(post, msg); return 0;
    case 7: wl_ldpc_layer_7_compact_host(post, msg); return 0;
    case 8: wl_ldpc_layer_8_compact_host(post, msg); return 0;
    case 9: wl_ldpc_layer_9_compact_host(post, msg); return 0;
    case 10: wl_ldpc_layer_10_compact_host(post, msg); return 0;
    case 11: wl_ldpc_layer_11_compact_host(post, msg); return 0;
    case 12: wl_ldpc_layer_12_compact_host(post, msg); return 0;
    case 13: wl_ldpc_layer_13_compact_host(post, msg); return 0;
    case 14: wl_ldpc_layer_14_compact_host(post, msg); return 0;
    case 15: wl_ldpc_layer_15_compact_host(post, msg); return 0;
    case 16: wl_ldpc_layer_16_compact_host(post, msg); return 0;
    case 17: wl_ldpc_layer_17_compact_host(post, msg); return 0;
    case 18: wl_ldpc_layer_18_compact_host(post, msg); return 0;
    case 19: wl_ldpc_layer_19_compact_host(post, msg); return 0;
    case 20: wl_ldpc_layer_20_compact_host(post, msg); return 0;
    case 21: wl_ldpc_layer_21_compact_host(post, msg); return 0;
    case 22: wl_ldpc_layer_22_compact_host(post, msg); return 0;
    case 23: wl_ldpc_layer_23_compact_host(post, msg); return 0;
    case 24: wl_ldpc_layer_24_compact_host(post, msg); return 0;
    case 25: wl_ldpc_layer_25_compact_host(post, msg); return 0;
    case 26: wl_ldpc_layer_26_compact_host(post, msg); return 0;
    case 27: wl_ldpc_layer_27_compact_host(post, msg); return 0;
    case 28: wl_ldpc_layer_28_compact_host(post, msg); return 0;
    case 29: wl_ldpc_layer_29_compact_host(post, msg); return 0;
    case 30: wl_ldpc_layer_30_compact_host(post, msg); return 0;
    case 31: wl_ldpc_layer_31_compact_host(post, msg); return 0;
    case 32: wl_ldpc_layer_32_compact_host(post, msg); return 0;
    case 33: wl_ldpc_layer_33_compact_host(post, msg); return 0;
    case 34: wl_ldpc_layer_34_compact_host(post, msg); return 0;
    case 35: wl_ldpc_layer_35_compact_host(post, msg); return 0;
    case 36: wl_ldpc_layer_36_compact_host(post, msg); return 0;
    case 37: wl_ldpc_layer_37_compact_host(post, msg); return 0;
    case 38: wl_ldpc_layer_38_compact_host(post, msg); return 0;
    case 39: wl_ldpc_layer_39_compact_host(post, msg); return 0;
    case 40: wl_ldpc_layer_40_compact_host(post, msg); return 0;
    case 41: wl_ldpc_layer_41_compact_host(post, msg); return 0;
    default: return -1;
    }
}
#else

/* 每层私有 data 缓冲：launch 时 pack 进来、join 时端出；pending 保护成对/去重。 */
#define WL_L42_ASYNC(L, D, LBASE, COLS, SHS)                                   \
    static int32_t l42_adata_##L[WL_LDPC_COMPACT42_HOST_DATA_WORDS(D)];        \
    static int l42_apage_##L;                                                  \
    static int l42_apend_##L;                                                  \
    static int l42_alaunch_##L(int32_t *post, int32_t *msg, int page)          \
    {                                                                          \
        static const int32_t l42_acol_[] = { WL_L42_LIST COLS };               \
        static const int32_t l42_ash_[] = { WL_L42_LIST SHS };                 \
        int rc;                                                                \
        if (post == NULL || msg == NULL) return -1;                            \
        if (page < 0 || page > 1) return -1;                                   \
        if (l42_apend_##L) return -1;                                          \
        l42_pack(post, msg, l42_adata_##L, (D), (LBASE), l42_acol_, l42_ash_); \
        rc = wl_ldpc_layer_##L##_compact_async_begin(l42_adata_##L, page);     \
        if (rc != 0) return rc;                                                \
        l42_apage_##L = page;                                                  \
        l42_apend_##L = 1;                                                     \
        return 0;                                                              \
    }                                                                          \
    static int l42_ajoin_##L(int32_t *post, int32_t *msg)                      \
    {                                                                          \
        static const int32_t l42_acol_[] = { WL_L42_LIST COLS };               \
        static const int32_t l42_ash_[] = { WL_L42_LIST SHS };                 \
        int rc;                                                                \
        if (post == NULL || msg == NULL) return -1;                            \
        if (!l42_apend_##L) return -1;                                         \
        rc = wl_ldpc_layer_##L##_compact_async_end(l42_adata_##L, l42_apage_##L); \
        l42_apend_##L = 0;                                                     \
        if (rc != 0) return rc;                                                \
        l42_unpack(post, msg, l42_adata_##L, (D), (LBASE), l42_acol_, l42_ash_); \
        return 0;                                                              \
    }

WL_L42_ASYNC(0, 8, 0,
             (0, 1, 2, 3, 6, 9, 10, 11),
             (0, 0, 0, 0, 0, 0, 0, 0))
WL_L42_ASYNC(1, 10, 640,
             (0, 3, 4, 5, 6, 7, 8, 9, 11, 12),
             (57, 44, 0, 0, 8, 0, 0, 55, 0, 0))
WL_L42_ASYNC(2, 8, 1440,
             (0, 1, 3, 4, 8, 10, 12, 13),
             (20, 14, 19, 9, 28, 1, 0, 0))
WL_L42_ASYNC(3, 10, 2080,
             (1, 2, 4, 5, 6, 7, 8, 9, 10, 13),
             (38, 15, 22, 66, 12, 57, 53, 46, 0, 0))
WL_L42_ASYNC(4, 4, 2880,
             (0, 1, 11, 14),
             (0, 56, 77, 0))
WL_L42_ASYNC(5, 6, 3200,
             (0, 1, 5, 7, 11, 15),
             (0, 51, 62, 61, 64, 0))
WL_L42_ASYNC(6, 6, 3680,
             (0, 5, 7, 9, 11, 16),
             (0, 44, 19, 45, 68, 0))
WL_L42_ASYNC(7, 6, 4160,
             (1, 5, 7, 11, 13, 17),
             (0, 45, 68, 16, 78, 0))
WL_L42_ASYNC(8, 4, 4640,
             (0, 1, 12, 18),
             (0, 65, 7, 0))
WL_L42_ASYNC(9, 5, 4960,
             (1, 8, 10, 11, 19),
             (0, 17, 51, 5, 0))
WL_L42_ASYNC(10, 5, 5360,
             (0, 1, 6, 7, 20),
             (0, 17, 76, 20, 0))
WL_L42_ASYNC(11, 5, 5760,
             (0, 7, 9, 13, 21),
             (0, 7, 4, 2, 0))
WL_L42_ASYNC(12, 4, 6160,
             (1, 3, 11, 22),
             (0, 33, 48, 0))
WL_L42_ASYNC(13, 5, 6480,
             (0, 1, 8, 13, 23),
             (0, 32, 22, 26, 0))
WL_L42_ASYNC(14, 5, 6880,
             (1, 6, 11, 13, 24),
             (0, 58, 57, 27, 0))
WL_L42_ASYNC(15, 4, 7280,
             (0, 10, 11, 25),
             (0, 73, 19, 0))
WL_L42_ASYNC(16, 5, 7600,
             (1, 9, 11, 12, 26),
             (0, 79, 31, 63, 0))
WL_L42_ASYNC(17, 5, 8000,
             (1, 5, 11, 12, 27),
             (0, 24, 29, 18, 0))
WL_L42_ASYNC(18, 4, 8400,
             (0, 6, 7, 28),
             (0, 18, 6, 0))
WL_L42_ASYNC(19, 4, 8720,
             (0, 1, 10, 29),
             (0, 78, 74, 0))
WL_L42_ASYNC(20, 4, 9040,
             (1, 4, 11, 30),
             (0, 68, 24, 0))
WL_L42_ASYNC(21, 4, 9360,
             (0, 8, 13, 31),
             (0, 17, 33, 0))
WL_L42_ASYNC(22, 3, 9680,
             (1, 2, 32),
             (0, 4, 0))
WL_L42_ASYNC(23, 4, 9920,
             (0, 3, 5, 33),
             (0, 75, 78, 0))
WL_L42_ASYNC(24, 4, 10240,
             (1, 2, 9, 34),
             (0, 69, 7, 0))
WL_L42_ASYNC(25, 3, 10560,
             (0, 5, 35),
             (0, 65, 0))
WL_L42_ASYNC(26, 5, 10800,
             (2, 7, 12, 13, 36),
             (0, 20, 13, 7, 0))
WL_L42_ASYNC(27, 3, 11200,
             (0, 6, 37),
             (0, 32, 0))
WL_L42_ASYNC(28, 4, 11440,
             (1, 2, 5, 38),
             (0, 46, 30, 0))
WL_L42_ASYNC(29, 3, 11760,
             (0, 4, 39),
             (0, 74, 0))
WL_L42_ASYNC(30, 5, 12000,
             (2, 5, 7, 9, 40),
             (0, 35, 51, 54, 0))
WL_L42_ASYNC(31, 3, 12400,
             (1, 13, 41),
             (0, 20, 0))
WL_L42_ASYNC(32, 4, 12640,
             (0, 5, 12, 42),
             (0, 20, 42, 0))
WL_L42_ASYNC(33, 4, 12960,
             (2, 7, 10, 43),
             (0, 8, 13, 0))
WL_L42_ASYNC(34, 4, 13280,
             (0, 12, 13, 44),
             (0, 19, 78, 0))
WL_L42_ASYNC(35, 4, 13600,
             (1, 5, 11, 45),
             (0, 77, 6, 0))
WL_L42_ASYNC(36, 4, 13920,
             (0, 2, 7, 46),
             (0, 63, 2, 0))
WL_L42_ASYNC(37, 3, 14240,
             (10, 13, 47),
             (0, 64, 0))
WL_L42_ASYNC(38, 4, 14480,
             (1, 5, 11, 48),
             (0, 13, 19, 0))
WL_L42_ASYNC(39, 4, 14800,
             (0, 7, 12, 49),
             (0, 24, 58, 0))
WL_L42_ASYNC(40, 4, 15120,
             (2, 10, 13, 50),
             (0, 36, 63, 0))
WL_L42_ASYNC(41, 4, 15440,
             (1, 5, 11, 51),
             (0, 2, 55, 0))
#undef WL_L42_ASYNC

int wl_ldpc_layer_launch(int L, int32_t *post, int32_t *msg, int page)
{
    switch (L) {
    case 0: return l42_alaunch_0(post, msg, page);
    case 1: return l42_alaunch_1(post, msg, page);
    case 2: return l42_alaunch_2(post, msg, page);
    case 3: return l42_alaunch_3(post, msg, page);
    case 4: return l42_alaunch_4(post, msg, page);
    case 5: return l42_alaunch_5(post, msg, page);
    case 6: return l42_alaunch_6(post, msg, page);
    case 7: return l42_alaunch_7(post, msg, page);
    case 8: return l42_alaunch_8(post, msg, page);
    case 9: return l42_alaunch_9(post, msg, page);
    case 10: return l42_alaunch_10(post, msg, page);
    case 11: return l42_alaunch_11(post, msg, page);
    case 12: return l42_alaunch_12(post, msg, page);
    case 13: return l42_alaunch_13(post, msg, page);
    case 14: return l42_alaunch_14(post, msg, page);
    case 15: return l42_alaunch_15(post, msg, page);
    case 16: return l42_alaunch_16(post, msg, page);
    case 17: return l42_alaunch_17(post, msg, page);
    case 18: return l42_alaunch_18(post, msg, page);
    case 19: return l42_alaunch_19(post, msg, page);
    case 20: return l42_alaunch_20(post, msg, page);
    case 21: return l42_alaunch_21(post, msg, page);
    case 22: return l42_alaunch_22(post, msg, page);
    case 23: return l42_alaunch_23(post, msg, page);
    case 24: return l42_alaunch_24(post, msg, page);
    case 25: return l42_alaunch_25(post, msg, page);
    case 26: return l42_alaunch_26(post, msg, page);
    case 27: return l42_alaunch_27(post, msg, page);
    case 28: return l42_alaunch_28(post, msg, page);
    case 29: return l42_alaunch_29(post, msg, page);
    case 30: return l42_alaunch_30(post, msg, page);
    case 31: return l42_alaunch_31(post, msg, page);
    case 32: return l42_alaunch_32(post, msg, page);
    case 33: return l42_alaunch_33(post, msg, page);
    case 34: return l42_alaunch_34(post, msg, page);
    case 35: return l42_alaunch_35(post, msg, page);
    case 36: return l42_alaunch_36(post, msg, page);
    case 37: return l42_alaunch_37(post, msg, page);
    case 38: return l42_alaunch_38(post, msg, page);
    case 39: return l42_alaunch_39(post, msg, page);
    case 40: return l42_alaunch_40(post, msg, page);
    case 41: return l42_alaunch_41(post, msg, page);
    default: (void)post; (void)msg; (void)page; return -1;
    }
}

int wl_ldpc_layer_join(int L, int32_t *post, int32_t *msg)
{
    switch (L) {
    case 0: return l42_ajoin_0(post, msg);
    case 1: return l42_ajoin_1(post, msg);
    case 2: return l42_ajoin_2(post, msg);
    case 3: return l42_ajoin_3(post, msg);
    case 4: return l42_ajoin_4(post, msg);
    case 5: return l42_ajoin_5(post, msg);
    case 6: return l42_ajoin_6(post, msg);
    case 7: return l42_ajoin_7(post, msg);
    case 8: return l42_ajoin_8(post, msg);
    case 9: return l42_ajoin_9(post, msg);
    case 10: return l42_ajoin_10(post, msg);
    case 11: return l42_ajoin_11(post, msg);
    case 12: return l42_ajoin_12(post, msg);
    case 13: return l42_ajoin_13(post, msg);
    case 14: return l42_ajoin_14(post, msg);
    case 15: return l42_ajoin_15(post, msg);
    case 16: return l42_ajoin_16(post, msg);
    case 17: return l42_ajoin_17(post, msg);
    case 18: return l42_ajoin_18(post, msg);
    case 19: return l42_ajoin_19(post, msg);
    case 20: return l42_ajoin_20(post, msg);
    case 21: return l42_ajoin_21(post, msg);
    case 22: return l42_ajoin_22(post, msg);
    case 23: return l42_ajoin_23(post, msg);
    case 24: return l42_ajoin_24(post, msg);
    case 25: return l42_ajoin_25(post, msg);
    case 26: return l42_ajoin_26(post, msg);
    case 27: return l42_ajoin_27(post, msg);
    case 28: return l42_ajoin_28(post, msg);
    case 29: return l42_ajoin_29(post, msg);
    case 30: return l42_ajoin_30(post, msg);
    case 31: return l42_ajoin_31(post, msg);
    case 32: return l42_ajoin_32(post, msg);
    case 33: return l42_ajoin_33(post, msg);
    case 34: return l42_ajoin_34(post, msg);
    case 35: return l42_ajoin_35(post, msg);
    case 36: return l42_ajoin_36(post, msg);
    case 37: return l42_ajoin_37(post, msg);
    case 38: return l42_ajoin_38(post, msg);
    case 39: return l42_ajoin_39(post, msg);
    case 40: return l42_ajoin_40(post, msg);
    case 41: return l42_ajoin_41(post, msg);
    default: (void)post; (void)msg; return -1;
    }
}

int wl_ldpc_layer_run_sync(int L, int32_t *post, int32_t *msg, int page)
{
    int rc = wl_ldpc_layer_launch(L, post, msg, page);
    if (rc != 0) return rc;
    return wl_ldpc_layer_join(L, post, msg);
}
#endif /* WL_LDPC_COMPACT_HOST_REF */

#undef WL_L42_HOST
#undef WL_L42_DISPATCH
#undef WL_L42_LIST
#undef L42_MSG_OFF
#undef L42_STRIDE
#undef L42_ZC