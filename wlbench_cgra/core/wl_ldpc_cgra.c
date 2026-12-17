/* wl_ldpc_cgra —— BG2/Zc=80 归一化 min-sum 分层译码叶核（C-LDPC@1）
 *
 * 42 个逐层叶核由宏生成：每层把该 BG2 校验行块内 Zc=80 个校验节点一次性
 * 更新（CN min-sum + VN 后验回写），层内 r=0..79 顺序处理，度数由
 * include/wl_ldpc_bg2.h 的编译期表固化为字面量，无运行期 layer 下标、无
 * 不定长循环。主机侧 wl_ldpc_decode_cgra 按 rb=0..41 顺序调用，等价于
 * wl_ldpc_decode(zc=80, layered=1) 的 c=0..3359 扫描顺序，逐位一致（R4）。
 *
 * 边消息 msg[15760] 布局：第 rb 层占据 [LBASE, LBASE + 80*DEG)，层内下标
 * = LBASE + r*DEG + k（k 为该行非零块按列升序的序号），与 wl_ldpc_build
 * 的边枚举顺序一致。
 */
#include "wl_ldpc_cgra.h"
#include "wl_ldpc.h"
#if defined(WL_CGRA_TILED)
#include "cgracc_target.h"
#include "gpcp_cgra_rt.h"
#endif
#include "wl_ldpc_bg2.h"

WL_STATIC_ASSERT(WL_LDPC_CGRA_MB == WL_BG2_ROWS, "BG2 行块数不一致");
WL_STATIC_ASSERT(WL_LDPC_CGRA_ZC == WL_BG2_Z, "提升因子不一致");
WL_STATIC_ASSERT(WL_LDPC_CGRA_N == WL_LDPC_N_HOST, "码字比特不一致");
WL_STATIC_ASSERT(WL_LDPC_CGRA_E == WL_LDPC_E_HOST, "边数不一致");
WL_STATIC_ASSERT(WL_LDPC_CGRA_E == WL_LDPC_NONZERO * WL_LDPC_CGRA_ZC,
                 "边数 = 非零块数 * Zc");

/* ---------------------------------------------------------------- 叶核宏
 * WL_LDEG / WL_LBASE / WL_LEDGES 在每层生成前用 #define 给出：度数、该层
 * 边消息基址、以及非零块列表 EDGE(col, shift, k)。
 */

/* 计算一条边的 v2c 并参与 min1/min2/sign 统计。 */
#define WL_PASS1(col, sh, k)                                                  \
    do {                                                                      \
        int32_t x_ = post[(col) * WL_LDPC_CGRA_ZC +                          \
                          (((r) + (sh)) % WL_LDPC_CGRA_ZC)] -                 \
                     msg[(WL_LBASE) + (r) * (WL_LDEG) + (k)];                 \
        int32_t a_;                                                           \
        if (x_ > 32000) x_ = 32000;                                           \
        if (x_ < -32000) x_ = -32000;                                         \
        v2c[k] = x_;                                                          \
        a_ = x_ < 0 ? -x_ : x_;                                               \
        if (x_ < 0) sign = -sign;                                             \
        if (a_ < min1) { min2 = min1; min1 = a_; idx1 = (k); }                \
        else if (a_ < min2) { min2 = a_; }                                    \
    } while (0);

/* 用 min-sum 结果回写边消息与后验。 */
#define WL_PASS2(col, sh, k)                                                  \
    do {                                                                      \
        int32_t a_ = ((k) == idx1) ? min2 : min1;                             \
        int32_t sg_ = (v2c[k] < 0) ? -1 : 1;                                  \
        int32_t m_ = (int32_t)((int64_t)(sign * sg_) *                        \
                               (int64_t)wl_q16_mul(a_, scale));               \
        int var_ = (col) * WL_LDPC_CGRA_ZC +                                  \
                   (((r) + (sh)) % WL_LDPC_CGRA_ZC);                         \
        post[var_] += m_ - msg[(WL_LBASE) + (r) * (WL_LDEG) + (k)];           \
        msg[(WL_LBASE) + (r) * (WL_LDEG) + (k)] = m_;                         \
    } while (0);

#define WL_DEFINE_LAYER(L)                                                    \
    void wl_ldpc_layer_##L##_cgra(int32_t *post, int32_t *msg, wl_q16 scale)  \
    {                                                                         \
        int r;                                                                \
        for (r = 0; r < WL_LDPC_CGRA_ZC; r++) {                               \
            int32_t v2c[WL_LDEG];                                             \
            int32_t min1 = 0x7fffffff, min2 = 0x7fffffff;                     \
            int idx1 = -1, sign = 1;                                          \
            WL_LEDGES(WL_PASS1)                                               \
            WL_LEDGES(WL_PASS2)                                               \
        }                                                                     \
    }

/* ---------------------------------------------------------------- 42 层 */
#define WL_LDEG 8
#define WL_LBASE 0
#define WL_LEDGES(X) X(0,0,0) X(1,0,1) X(2,0,2) X(3,0,3) X(6,0,4) X(9,0,5) X(10,0,6) X(11,0,7)
WL_DEFINE_LAYER(0)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 10
#define WL_LBASE 640
#define WL_LEDGES(X) X(0,57,0) X(3,44,1) X(4,0,2) X(5,0,3) X(6,8,4) X(7,0,5) X(8,0,6) X(9,55,7) X(11,0,8) X(12,0,9)
WL_DEFINE_LAYER(1)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 8
#define WL_LBASE 1440
#define WL_LEDGES(X) X(0,20,0) X(1,14,1) X(3,19,2) X(4,9,3) X(8,28,4) X(10,1,5) X(12,0,6) X(13,0,7)
WL_DEFINE_LAYER(2)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 10
#define WL_LBASE 2080
#define WL_LEDGES(X) X(1,38,0) X(2,15,1) X(4,22,2) X(5,66,3) X(6,12,4) X(7,57,5) X(8,53,6) X(9,46,7) X(10,0,8) X(13,0,9)
WL_DEFINE_LAYER(3)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 2880
#define WL_LEDGES(X) X(0,0,0) X(1,56,1) X(11,77,2) X(14,0,3)
WL_DEFINE_LAYER(4)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 6
#define WL_LBASE 3200
#define WL_LEDGES(X) X(0,0,0) X(1,51,1) X(5,62,2) X(7,61,3) X(11,64,4) X(15,0,5)
WL_DEFINE_LAYER(5)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 6
#define WL_LBASE 3680
#define WL_LEDGES(X) X(0,0,0) X(5,44,1) X(7,19,2) X(9,45,3) X(11,68,4) X(16,0,5)
WL_DEFINE_LAYER(6)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 6
#define WL_LBASE 4160
#define WL_LEDGES(X) X(1,0,0) X(5,45,1) X(7,68,2) X(11,16,3) X(13,78,4) X(17,0,5)
WL_DEFINE_LAYER(7)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 4640
#define WL_LEDGES(X) X(0,0,0) X(1,65,1) X(12,7,2) X(18,0,3)
WL_DEFINE_LAYER(8)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 5
#define WL_LBASE 4960
#define WL_LEDGES(X) X(1,0,0) X(8,17,1) X(10,51,2) X(11,5,3) X(19,0,4)
WL_DEFINE_LAYER(9)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 5
#define WL_LBASE 5360
#define WL_LEDGES(X) X(0,0,0) X(1,17,1) X(6,76,2) X(7,20,3) X(20,0,4)
WL_DEFINE_LAYER(10)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 5
#define WL_LBASE 5760
#define WL_LEDGES(X) X(0,0,0) X(7,7,1) X(9,4,2) X(13,2,3) X(21,0,4)
WL_DEFINE_LAYER(11)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 6160
#define WL_LEDGES(X) X(1,0,0) X(3,33,1) X(11,48,2) X(22,0,3)
WL_DEFINE_LAYER(12)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 5
#define WL_LBASE 6480
#define WL_LEDGES(X) X(0,0,0) X(1,32,1) X(8,22,2) X(13,26,3) X(23,0,4)
WL_DEFINE_LAYER(13)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 5
#define WL_LBASE 6880
#define WL_LEDGES(X) X(1,0,0) X(6,58,1) X(11,57,2) X(13,27,3) X(24,0,4)
WL_DEFINE_LAYER(14)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 7280
#define WL_LEDGES(X) X(0,0,0) X(10,73,1) X(11,19,2) X(25,0,3)
WL_DEFINE_LAYER(15)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 5
#define WL_LBASE 7600
#define WL_LEDGES(X) X(1,0,0) X(9,79,1) X(11,31,2) X(12,63,3) X(26,0,4)
WL_DEFINE_LAYER(16)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 5
#define WL_LBASE 8000
#define WL_LEDGES(X) X(1,0,0) X(5,24,1) X(11,29,2) X(12,18,3) X(27,0,4)
WL_DEFINE_LAYER(17)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 8400
#define WL_LEDGES(X) X(0,0,0) X(6,18,1) X(7,6,2) X(28,0,3)
WL_DEFINE_LAYER(18)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 8720
#define WL_LEDGES(X) X(0,0,0) X(1,78,1) X(10,74,2) X(29,0,3)
WL_DEFINE_LAYER(19)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 9040
#define WL_LEDGES(X) X(1,0,0) X(4,68,1) X(11,24,2) X(30,0,3)
WL_DEFINE_LAYER(20)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 9360
#define WL_LEDGES(X) X(0,0,0) X(8,17,1) X(13,33,2) X(31,0,3)
WL_DEFINE_LAYER(21)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 3
#define WL_LBASE 9680
#define WL_LEDGES(X) X(1,0,0) X(2,4,1) X(32,0,2)
WL_DEFINE_LAYER(22)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 9920
#define WL_LEDGES(X) X(0,0,0) X(3,75,1) X(5,78,2) X(33,0,3)
WL_DEFINE_LAYER(23)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 10240
#define WL_LEDGES(X) X(1,0,0) X(2,69,1) X(9,7,2) X(34,0,3)
WL_DEFINE_LAYER(24)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 3
#define WL_LBASE 10560
#define WL_LEDGES(X) X(0,0,0) X(5,65,1) X(35,0,2)
WL_DEFINE_LAYER(25)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 5
#define WL_LBASE 10800
#define WL_LEDGES(X) X(2,0,0) X(7,20,1) X(12,13,2) X(13,7,3) X(36,0,4)
WL_DEFINE_LAYER(26)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 3
#define WL_LBASE 11200
#define WL_LEDGES(X) X(0,0,0) X(6,32,1) X(37,0,2)
WL_DEFINE_LAYER(27)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 11440
#define WL_LEDGES(X) X(1,0,0) X(2,46,1) X(5,30,2) X(38,0,3)
WL_DEFINE_LAYER(28)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 3
#define WL_LBASE 11760
#define WL_LEDGES(X) X(0,0,0) X(4,74,1) X(39,0,2)
WL_DEFINE_LAYER(29)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 5
#define WL_LBASE 12000
#define WL_LEDGES(X) X(2,0,0) X(5,35,1) X(7,51,2) X(9,54,3) X(40,0,4)
WL_DEFINE_LAYER(30)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 3
#define WL_LBASE 12400
#define WL_LEDGES(X) X(1,0,0) X(13,20,1) X(41,0,2)
WL_DEFINE_LAYER(31)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 12640
#define WL_LEDGES(X) X(0,0,0) X(5,20,1) X(12,42,2) X(42,0,3)
WL_DEFINE_LAYER(32)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 12960
#define WL_LEDGES(X) X(2,0,0) X(7,8,1) X(10,13,2) X(43,0,3)
WL_DEFINE_LAYER(33)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 13280
#define WL_LEDGES(X) X(0,0,0) X(12,19,1) X(13,78,2) X(44,0,3)
WL_DEFINE_LAYER(34)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 13600
#define WL_LEDGES(X) X(1,0,0) X(5,77,1) X(11,6,2) X(45,0,3)
WL_DEFINE_LAYER(35)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 13920
#define WL_LEDGES(X) X(0,0,0) X(2,63,1) X(7,2,2) X(46,0,3)
WL_DEFINE_LAYER(36)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 3
#define WL_LBASE 14240
#define WL_LEDGES(X) X(10,0,0) X(13,64,1) X(47,0,2)
WL_DEFINE_LAYER(37)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 14480
#define WL_LEDGES(X) X(1,0,0) X(5,13,1) X(11,19,2) X(48,0,3)
WL_DEFINE_LAYER(38)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 14800
#define WL_LEDGES(X) X(0,0,0) X(7,24,1) X(12,58,2) X(49,0,3)
WL_DEFINE_LAYER(39)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 15120
#define WL_LEDGES(X) X(2,0,0) X(10,36,1) X(13,63,2) X(50,0,3)
WL_DEFINE_LAYER(40)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 4
#define WL_LBASE 15440
#define WL_LEDGES(X) X(1,0,0) X(5,2,1) X(11,55,2) X(51,0,3)
WL_DEFINE_LAYER(41)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG

#undef WL_DEFINE_LAYER
#undef WL_PASS2
#undef WL_PASS1

/* ---------------------------------------------------------------- 主机调度 */
#define WL_LDPC_CALL_ALL_LAYERS(P, M, S)                                      \
    do {                                                                      \
        wl_ldpc_layer_0_cgra(P, M, S);                                        \
        wl_ldpc_layer_1_cgra(P, M, S);                                        \
        wl_ldpc_layer_2_cgra(P, M, S);                                        \
        wl_ldpc_layer_3_cgra(P, M, S);                                        \
        wl_ldpc_layer_4_cgra(P, M, S);                                        \
        wl_ldpc_layer_5_cgra(P, M, S);                                        \
        wl_ldpc_layer_6_cgra(P, M, S);                                        \
        wl_ldpc_layer_7_cgra(P, M, S);                                        \
        wl_ldpc_layer_8_cgra(P, M, S);                                        \
        wl_ldpc_layer_9_cgra(P, M, S);                                        \
        wl_ldpc_layer_10_cgra(P, M, S);                                       \
        wl_ldpc_layer_11_cgra(P, M, S);                                       \
        wl_ldpc_layer_12_cgra(P, M, S);                                       \
        wl_ldpc_layer_13_cgra(P, M, S);                                       \
        wl_ldpc_layer_14_cgra(P, M, S);                                       \
        wl_ldpc_layer_15_cgra(P, M, S);                                       \
        wl_ldpc_layer_16_cgra(P, M, S);                                       \
        wl_ldpc_layer_17_cgra(P, M, S);                                       \
        wl_ldpc_layer_18_cgra(P, M, S);                                       \
        wl_ldpc_layer_19_cgra(P, M, S);                                       \
        wl_ldpc_layer_20_cgra(P, M, S);                                       \
        wl_ldpc_layer_21_cgra(P, M, S);                                       \
        wl_ldpc_layer_22_cgra(P, M, S);                                       \
        wl_ldpc_layer_23_cgra(P, M, S);                                       \
        wl_ldpc_layer_24_cgra(P, M, S);                                       \
        wl_ldpc_layer_25_cgra(P, M, S);                                       \
        wl_ldpc_layer_26_cgra(P, M, S);                                       \
        wl_ldpc_layer_27_cgra(P, M, S);                                       \
        wl_ldpc_layer_28_cgra(P, M, S);                                       \
        wl_ldpc_layer_29_cgra(P, M, S);                                       \
        wl_ldpc_layer_30_cgra(P, M, S);                                       \
        wl_ldpc_layer_31_cgra(P, M, S);                                       \
        wl_ldpc_layer_32_cgra(P, M, S);                                       \
        wl_ldpc_layer_33_cgra(P, M, S);                                       \
        wl_ldpc_layer_34_cgra(P, M, S);                                       \
        wl_ldpc_layer_35_cgra(P, M, S);                                       \
        wl_ldpc_layer_36_cgra(P, M, S);                                       \
        wl_ldpc_layer_37_cgra(P, M, S);                                       \
        wl_ldpc_layer_38_cgra(P, M, S);                                       \
        wl_ldpc_layer_39_cgra(P, M, S);                                       \
        wl_ldpc_layer_40_cgra(P, M, S);                                       \
        wl_ldpc_layer_41_cgra(P, M, S);                                       \
    } while (0)


/* ---------------------------------------------------------------- tiled
 * gpcp_4x4_tiled 的私有 SPAD 每 tile 只有 128 字，整层 compact 数据区（496..1616
 * 字）装不下。分层 min-sum 的 80 个校验列彼此独立，所以按列切片：16 个 tile
 * 各算 5 列（每 tile 12 字 = 6 条边的 post + 6 条 msg，DEG<6 的层把多余边
 * 填成 x=+32000 不改变 min1/min2/符号），一次调用 16×5=80 列 = 整层。
 * 数据布局（host 侧 pack/unpack）：
 *   buf[c*12 + k]     = post[col_k*80 + (r+sh_k)%80]   （r = c*16 + tile）
 *   buf[c*12 + 6 + k] = msg[lbase + r*deg + k]
 * 即 host 缓冲按 tile 连续：[tile][5 列][12 字] = 16×60 字，每 tile 60 字
 * 上传/下载到自己的 128 字私有 SPAD（stride=60 对齐到 60 偶数字，DMA 可用）。
 */
#if defined(WL_CGRA_TILED)
extern void wl_tslice_ldpc6(int32_t *data);

extern void wl_tslice_ldpc6_spad(void);

typedef struct {
    int deg, lbase;
    int col[10], sh[10];
} wl_tiled_layer_t;

static const wl_tiled_layer_t g_tiled_layers[WL_LDPC_CGRA_MB] = {
    {8, 0, {0,1,2,3,6,9,10,11}, {0,0,0,0,0,0,0,0}},
    {10, 640, {0,3,4,5,6,7,8,9,11,12}, {57,44,0,0,8,0,0,55,0,0}},
    {8, 1440, {0,1,3,4,8,10,12,13}, {20,14,19,9,28,1,0,0}},
    {10, 2080, {1,2,4,5,6,7,8,9,10,13}, {38,15,22,66,12,57,53,46,0,0}},
    {4, 2880, {0,1,11,14}, {0,56,77,0}},
    {6, 3200, {0,1,5,7,11,15}, {0,51,62,61,64,0}},
    {6, 3680, {0,5,7,9,11,16}, {0,44,19,45,68,0}},
    {6, 4160, {1,5,7,11,13,17}, {0,45,68,16,78,0}},
    {4, 4640, {0,1,12,18}, {0,65,7,0}},
    {5, 4960, {1,8,10,11,19}, {0,17,51,5,0}},
    {5, 5360, {0,1,6,7,20}, {0,17,76,20,0}},
    {5, 5760, {0,7,9,13,21}, {0,7,4,2,0}},
    {4, 6160, {1,3,11,22}, {0,33,48,0}},
    {5, 6480, {0,1,8,13,23}, {0,32,22,26,0}},
    {5, 6880, {1,6,11,13,24}, {0,58,57,27,0}},
    {4, 7280, {0,10,11,25}, {0,73,19,0}},
    {5, 7600, {1,9,11,12,26}, {0,79,31,63,0}},
    {5, 8000, {1,5,11,12,27}, {0,24,29,18,0}},
    {4, 8400, {0,6,7,28}, {0,18,6,0}},
    {4, 8720, {0,1,10,29}, {0,78,74,0}},
    {4, 9040, {1,4,11,30}, {0,68,24,0}},
    {4, 9360, {0,8,13,31}, {0,17,33,0}},
    {3, 9680, {1,2,32}, {0,4,0}},
    {4, 9920, {0,3,5,33}, {0,75,78,0}},
    {4, 10240, {1,2,9,34}, {0,69,7,0}},
    {3, 10560, {0,5,35}, {0,65,0}},
    {5, 10800, {2,7,12,13,36}, {0,20,13,7,0}},
    {3, 11200, {0,6,37}, {0,32,0}},
    {4, 11440, {1,2,5,38}, {0,46,30,0}},
    {3, 11760, {0,4,39}, {0,74,0}},
    {5, 12000, {2,5,7,9,40}, {0,35,51,54,0}},
    {3, 12400, {1,13,41}, {0,20,0}},
    {4, 12640, {0,5,12,42}, {0,20,42,0}},
    {4, 12960, {2,7,10,43}, {0,8,13,0}},
    {4, 13280, {0,12,13,44}, {0,19,78,0}},
    {4, 13600, {1,5,11,45}, {0,77,6,0}},
    {4, 13920, {0,2,7,46}, {0,63,2,0}},
    {3, 14240, {10,13,47}, {0,64,0}},
    {4, 14480, {1,5,11,48}, {0,13,19,0}},
    {4, 14800, {0,7,12,49}, {0,24,58,0}},
    {4, 15120, {2,10,13,50}, {0,36,63,0}},
    {4, 15440, {1,5,11,51}, {0,2,55,0}},
};

/* pack/scatter：把一组边（k0..k0+n-1）从 post/msg 搬进/搬出切片缓冲。
 * buf 布局 [tile][stride]，每个 tile 内：post 在 0..n-1、msg 在 n..2n-1。
 *
 * 循环顺序 k 外层、t 内层：同一列 col[k] 的 16 个值（t=0..15）在 post 里是
 * 连续的一段（只在 80 边界处折返一次），一次读进 1~2 条 cache line；旧写法
 * t 外层、k 内层，每个 tile 要摸 6 个不同列（6 条 line），16 个 tile 就是
 * 96 次 line 访问。实测 post 工作集 16.6 KB + msg 63 KB 超过 32 KB D$，
 * 换序后 pack/unpack 的 cache 缺失大幅下降。 */
static void wl_pack_edges(const wl_tiled_layer_t *L, const int32_t *post,
                          const int32_t *msg, int32_t *buf, int stride,
                          int k0, int n, int moff, int deg, int c)
{
    int k, t, tt;
    for (k = 0; k < n; k++) {
        const int32_t *src = post + L->col[k0 + k] * 80;
        int r0 = c * 16 + L->sh[k0 + k];
        int n1;
        if (r0 >= 80)
            r0 -= 80;
        n1 = 80 - r0;
        if (n1 > 16)
            n1 = 16;
        for (tt = 0; tt < n1; tt++)
            buf[tt * stride + k] = src[r0 + tt];
        for (; tt < 16; tt++)
            buf[tt * stride + k] = src[tt - n1];
    }
    for (t = 0; t < 16; t++) {
        const int32_t *m = msg + L->lbase + (t + c * 16) * deg + k0;
        int32_t *p = buf + t * stride;
        for (k = 0; k < n; k++)
            p[moff + k] = m[k];
    }
}

static void wl_scatter_edges(const wl_tiled_layer_t *L, int32_t *post,
                             int32_t *msg, const int32_t *buf, int stride,
                             int k0, int n, int moff, int deg, int c)
{
    int k, t, tt;
    for (k = 0; k < n; k++) {
        int32_t *dst = post + L->col[k0 + k] * 80;
        int r0 = c * 16 + L->sh[k0 + k];
        int n1;
        if (r0 >= 80)
            r0 -= 80;
        n1 = 80 - r0;
        if (n1 > 16)
            n1 = 16;
        for (tt = 0; tt < n1; tt++)
            dst[r0 + tt] = buf[tt * stride + k];
        for (; tt < 16; tt++)
            dst[tt - n1] = buf[tt * stride + k];
    }
    for (t = 0; t < 16; t++) {
        int32_t *m = msg + L->lbase + (t + c * 16) * deg + k0;
        const int32_t *p = buf + t * stride;
        for (k = 0; k < n; k++)
            m[k] = p[moff + k];
    }
}

/* 地址生成引擎装/卸一层的一个数组（post 或 msg）。
 *
 * 每个 tile 只处理 5 个列块 c 中的一个“行切片”：tile t 需要
 *   post: idx = col_k*80 + (c*16 + sh_k + t) % 80
 *   msg : idx = lbase + k + (c*16 + t)*deg
 * 过去这两个式子由 CPU 逐字算并搬（pack/unpack，一次译码约 0.8M 拍），
 * 还要把 16 份切片逐 tile 上传/下载。现在把式子折成 lane 表：源偏移/
 * 移位/目标偏移由 CPU 填，地址由 CGRA 的地址生成引擎自己算，gather 直接
 * 写进每个 tile 的私有 SPAD、scatter 直接写回 RAM，CPU 不再碰数据。
 *
 * c = 列块（每层 5 次调用，每次每 tile 一列 = 12 字）；
 * dir = 0 gather（RAM→SPAD）/ 1 scatter（SPAD→RAM）。 */
static void wl_tiled_gather(const wl_tiled_layer_t *L, int32_t *arr,
                            int is_msg, int c, int dir)
{
    int k;

    cgracc_target_gather_cfg(CGRA_TARGET_BASE, (uint32_t)(uintptr_t)arr,
                             16u, 6u,
                             is_msg ? (uint32_t)L->deg : 1u,
                             is_msg ? 0u : 80u,
                             128u, is_msg ? 6u : 0u);
    for (k = 0; k < 6; k++) {
        if (k < L->deg) {
            if (is_msg)
                cgracc_target_gather_lane(CGRA_TARGET_BASE, (uint32_t)k,
                                          (uint32_t)(L->lbase + k),
                                          (uint32_t)(c * 16 * L->deg),
                                          (uint32_t)k, 0, 0u);
            else
                cgracc_target_gather_lane(
                    CGRA_TARGET_BASE, (uint32_t)k,
                    (uint32_t)(L->col[k] * 80),
                    (uint32_t)((c * 16 + L->sh[k]) % 80),
                    (uint32_t)k, 0, 0u);
        } else {
            /* DEG<6 的缺边：填充 x=+32000（post 32000、msg 0），阵列照常算，
             * 结果丢弃；scatter 时 const lane 直接跳过。 */
            cgracc_target_gather_lane(CGRA_TARGET_BASE, (uint32_t)k,
                                      0u, 0u, (uint32_t)k, 1,
                                      is_msg ? 0u : 32000u);
        }
    }
    /* 引擎直接读写 RAM（绕过 D$）：CVA6 的 D$ 是写穿但 fence 不排写缓冲、
     * 也不失效，只有 0x7C1 的 FLUSH 流程同时做这两件事。
     *   gather（读 RAM）前：把 CPU 刚写进写缓冲的 post/msg 落到 RAM；
     *   scatter（写 RAM）后：失效 D$，CPU 之后读到的是引擎写的新值。 */
    if (dir == 0)
        rt_dcache_flush();
    (void)cgracc_target_gather_run(CGRA_TARGET_BASE, dir);
    if (dir != 0)
        rt_dcache_flush();
}

/* 层 L 的 80 列：16 tile × 5 次调用，每次每 tile 1 列（12 字）。
 * 数据由地址生成引擎摆进 SPAD（gather），阵列算完再 scatter 回 post/msg；
 * 不再有 CPU pack/unpack，也没有 16-tile 的上传/下载 DMA。 */
static void wl_tiled_layer(const wl_tiled_layer_t *L, int32_t *post,
                           int32_t *msg)
{
    int c;
    for (c = 0; c < 5; c++) {
        wl_tiled_gather(L, post, 0, c, 0);
        wl_tiled_gather(L, msg, 1, c, 0);
        wl_tslice_ldpc6_spad();
        wl_tiled_gather(L, post, 0, c, 1);
        wl_tiled_gather(L, msg, 1, c, 1);
    }
}

extern void wl_tslice_ldpcst4(int32_t *data);
extern void wl_tslice_ldpcst2(int32_t *data);
extern void wl_tslice_ldpcap4(int32_t *data);
extern void wl_tslice_ldpcap2(int32_t *data);
extern void wl_tslice_ldpcmerge(int32_t *data);

/* DEG 8/10 层：每列拆成 4+4(+2) 条边的 stats/apply 分块核。
 * 单核最多 4 条边，避免 slice 单 PE 的 16 寄存器上限。
 * 缓冲布局 [tile][stride]，stride 与各核 span 对齐（11→12、7→8、9→10）。 */
/* DEG 8/10 层：按核分批，减少换核（IMEM 重装）。
 * 旧做法每个列组 c 依次调 st4/st2/merge/ap4/ap2，5 个核交替 -> 每层约 20 次
 * 换核（81 次/次 decode，微码重装 599 KB）。改成先把 5 个列组都 pack 好，
 * 再依次只调一种核（同核连续调用不换核），最后统一 scatter：
 * 每层换核从约 20 次降到 5 次（st4/st2/merge/ap4/ap2 各一次）。
 * 缓冲：5 组 × (ba, bb, bc)，共 5*(192+192+128)=2560 字 = 10 KB（.bss 余量 17 MB）。 */
static void wl_tiled_layer_big(const wl_tiled_layer_t *L, int32_t *post,
                               int32_t *msg)
{
    static int32_t ba[5][16 * 12] __attribute__((aligned(8)));
    static int32_t bb[5][16 * 12] __attribute__((aligned(8)));
    static int32_t bc[5][16 * 8] __attribute__((aligned(8)));
    static int32_t bm[5][16 * 10] __attribute__((aligned(8)));
    int t, c, k, deg = L->deg;

    /* 1) pack 全部 5 组 */
    for (c = 0; c < 5; c++) {
        wl_pack_edges(L, post, msg, ba[c], 12, 0, 4, 4, deg, c);
        wl_pack_edges(L, post, msg, bb[c], 12, 4, 4, 4, deg, c);
        if (deg > 8)
            wl_pack_edges(L, post, msg, bc[c], 8, 8, 2, 2, deg, c);
    }
    /* 2) st4：连续 10 次调用，只换核一次 */
    for (c = 0; c < 5; c++) {
        wl_tslice_ldpcst4(ba[c]);
        wl_tslice_ldpcst4(bb[c]);
    }
    /* 3) st2（仅 DEG10） */
    if (deg > 8) {
        for (c = 0; c < 5; c++)
            wl_tslice_ldpcst2(bc[c]);
    }
    /* 4) merge：先合并 ba/bb，DEG10 再与 bc 合并 */
    for (c = 0; c < 5; c++) {
        for (t = 0; t < 16; t++) {
            int32_t *pm = bm[c] + t * 10;
            pm[0] = ba[c][t * 12 + 8]; pm[1] = ba[c][t * 12 + 9]; pm[2] = ba[c][t * 12 + 10];
            pm[3] = bb[c][t * 12 + 8]; pm[4] = bb[c][t * 12 + 9]; pm[5] = bb[c][t * 12 + 10];
        }
    }
    for (c = 0; c < 5; c++)
        wl_tslice_ldpcmerge(bm[c]);
    if (deg > 8) {
        for (c = 0; c < 5; c++) {
            for (t = 0; t < 16; t++) {
                int32_t *pm = bm[c] + t * 10;
                pm[0] = pm[6]; pm[1] = pm[7]; pm[2] = pm[8];
                pm[3] = bc[c][t * 8 + 4]; pm[4] = bc[c][t * 8 + 5]; pm[5] = bc[c][t * 8 + 6];
            }
        }
        for (c = 0; c < 5; c++)
            wl_tslice_ldpcmerge(bm[c]);
    }
    for (c = 0; c < 5; c++) {
        for (t = 0; t < 16; t++) {
            int32_t *pm = bm[c] + t * 10;
            ba[c][t * 12 + 8] = pm[6]; ba[c][t * 12 + 9] = pm[7]; ba[c][t * 12 + 10] = pm[8];
            bb[c][t * 12 + 8] = pm[6]; bb[c][t * 12 + 9] = pm[7]; bb[c][t * 12 + 10] = pm[8];
            if (deg > 8) {
                bc[c][t * 8 + 4] = pm[6]; bc[c][t * 8 + 5] = pm[7]; bc[c][t * 8 + 6] = pm[8];
            }
        }
    }
    /* 5) ap4 / ap2：同核连续 */
    for (c = 0; c < 5; c++) {
        wl_tslice_ldpcap4(ba[c]);
        wl_tslice_ldpcap4(bb[c]);
    }
    if (deg > 8) {
        for (c = 0; c < 5; c++)
            wl_tslice_ldpcap2(bc[c]);
    }
    /* 6) scatter 全部 5 组 */
    for (c = 0; c < 5; c++) {
        wl_scatter_edges(L, post, msg, ba[c], 12, 0, 4, 4, deg, c);
        wl_scatter_edges(L, post, msg, bb[c], 12, 4, 4, 4, deg, c);
        if (deg > 8)
            wl_scatter_edges(L, post, msg, bc[c], 8, 8, 2, 2, deg, c);
    }
}


/* 调试/验证入口：在 RTL 上跑一个 tiled 层的切片核路径（与宏版逐位对比用）。 */
void wl_tiled_test_layer(int L, int32_t *post, int32_t *msg)
{
    if (g_tiled_layers[L].deg <= 6)
        wl_tiled_layer(&g_tiled_layers[L], post, msg);
    else
        wl_tiled_layer_big(&g_tiled_layers[L], post, msg);
}
#endif /* WL_CGRA_TILED */

static int32_t g_post_cgra[WL_LDPC_CGRA_N];
static int32_t g_msg_cgra[WL_LDPC_CGRA_E];

int wl_ldpc_decode_cgra(const int32_t *llr, int max_iter, uint8_t *cw)
{
    const wl_q16 scale = (wl_q16)WL_LDPC_CGRA_SCALE_Q16;
    int iter, v, ok = 0;
    (void)scale;    /* 共享构建走宏版用 scale；tiled 切片核自带归一化 */

    if (max_iter < 1)
        max_iter = 1;

    for (v = 0; v < WL_LDPC_CGRA_N; v++)
        g_post_cgra[v] = llr[v];
    for (v = 0; v < WL_LDPC_CGRA_E; v++)
        g_msg_cgra[v] = 0;

    for (iter = 0; iter < max_iter; iter++) {
/* tiled：42 层全部走切片核（DEG<=6 用 wl_tslice_ldpc6，DEG8/10 用分块
 * stats/apply 核）。定义 WL_CGRA_TILED_NO_LDPC 可回退到宏版。 */
#if defined(WL_CGRA_TILED) && !defined(WL_CGRA_TILED_NO_LDPC)
        {
            int L;
            for (L = 0; L < WL_LDPC_CGRA_MB; L++) {
                if (g_tiled_layers[L].deg <= 6)
                    wl_tiled_layer(&g_tiled_layers[L], g_post_cgra, g_msg_cgra);
                else
                    wl_tiled_layer_big(&g_tiled_layers[L], g_post_cgra, g_msg_cgra);
            }
        }
#else
        WL_LDPC_CALL_ALL_LAYERS(g_post_cgra, g_msg_cgra, scale);
#endif
#if defined(WL_CGRA_TILED) && !defined(WL_CGRA_TILED_NO_LDPC)
        /* 小层的 post 由地址生成引擎直接写 RAM（绕过 D$）：CPU 读硬判决前
         * 必须整片失效，否则命中的是初始化时的旧行。CVA6 的 D$ 是写穿，
         * 反方向（CPU 写→引擎读）天然一致，不需要额外维护。 */
#endif
        for (v = 0; v < WL_LDPC_CGRA_N; v++)
            cw[v] = (uint8_t)(g_post_cgra[v] < 0);
        if (wl_ldpc_syndrome_ok(WL_LDPC_CGRA_ZC, cw)) {
            ok = 1;
            iter++;
            break;
        }
    }
    return ok ? iter : max_iter;
}

#undef WL_LDPC_CALL_ALL_LAYERS