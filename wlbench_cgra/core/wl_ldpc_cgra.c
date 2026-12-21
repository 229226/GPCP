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
extern uint32_t cgracc_stub_err;   /* hostgen 生成的桩里定义（层内快路径用） */
#endif
#include "wl_ldpc_bg2.h"
#include "wl_ldpc_lanes.h"

/* -fno-inline 是弱符号替换要求，本文件内热点 helper 需显式强制内联。 */
#define WL_AI __attribute__((always_inline))

#ifdef WL_LDPC_PROFILE
/* 分阶段 rdcycle 打点（仅 profile 构建；正式构建无任何额外指令）。
 * 桶：0=层内 host（地址计算/循环/表索引）
 *     1=AGU lane 表装载  2=gather 等待  3=阵列 kernel 等待  4=scatter 等待
 *     5=decode 层外 host（LLR 拷贝/硬判决/dcache flush） */
static inline WL_AI uint32_t wl_prof_rd(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}
#define WL_PROF_N 8
static uint32_t wl_prof[WL_PROF_N];
void wl_ldpc_cgra_prof_reset(void)
{
    int i;
    for (i = 0; i < WL_PROF_N; i++) wl_prof[i] = 0u;
}
uint32_t wl_ldpc_cgra_prof_get(unsigned i)
{
    return i < WL_PROF_N ? wl_prof[i] : 0u;
}
#define WL_PROF_START() \
    uint32_t _t_all = wl_prof_rd(), _t0; \
    uint32_t _t_load = 0u, _t_gath = 0u, _t_kern = 0u, _t_scat = 0u
#define WL_PROF_BEG()   (_t0 = wl_prof_rd())
#define WL_PROF_ADD(v)  ((v) += (wl_prof_rd() - _t0))
#define WL_PROF_END() \
    do { \
        uint32_t _tot = wl_prof_rd() - _t_all; \
        wl_prof[0] += _tot - (_t_load + _t_gath + _t_kern + _t_scat); \
        wl_prof[1] += _t_load; \
        wl_prof[2] += _t_gath; \
        wl_prof[3] += _t_kern; \
        wl_prof[4] += _t_scat; \
    } while (0)
#else
#define WL_PROF_START() do { } while (0)
#define WL_PROF_BEG()   do { } while (0)
#define WL_PROF_ADD(v)  do { } while (0)
#define WL_PROF_END()   do { } while (0)
#endif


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

/* ---------------------------------------------------------------- AGU 调度
 * 地址生成引擎装/卸一层的数据：
 *   post: idx = col_k*80 + (c*16 + sh_k + t) % 80
 *   msg : idx = lbase + k + (c*16 + t)*deg
 * 寄存器分两块写：形状（tiles/lanes/tdst/dstbase）每层一次；每次搬运只切
 * TSTEP 并用 run_lb 一笔 64 位写带 SRC + lane 基址启动。
 *
 * lane 表只有 32 项：
 *   小层：0..5 msg 表（c 的偏移折进 src_byte，全层共用；padding 为 const 0），
 *         6..11 post gather 表、12..17 post scatter 表（都装 c=0 那一张；
 *         run 时 lane_base bit8 置 CTRL[14]，RTL 在 run 完成后把所用 6 条
 *         lane 的 shift 自动 +16 mod 80，5 次 gather/scatter 各自步进用
 *         c=0..4，不再重载 c=4 表）。
 *   大层：0..deg-1 每 c 写入 post 表（shift 依 c），16..16+deg-1 常驻 msg 表。
 * 这样小层每层从 36 条 lane 写降到 18 条（post 12 条 + msg 复用）+ 5 次
 * TSTEP 切换；大层每 c 从 6~9 次 setup 降到 1 次 8/10 条 lane 写 +
 * 2 次 TSTEP 切换。
 */
/* 直接内联 MMIO 访问（绕过 HAL 跨 TU 调用）：地址生成引擎寄存器块在 tiled
 * top 的 0x400 段。原来每次 run/tstep/load 都是一次外部函数调用，几百次
 * 搬运累计约 1.3 万拍的调用开销；这里改成本编译单元内的 static inline。 */
#define WL_G_CTRL   0x0400u
#define WL_G_TILES  0x0408u
#define WL_G_TSTEP  0x0410u
#define WL_G_TDST   0x0418u
#define WL_G_LANE   0x0420u
/* 0x0438：TSTEP/MOD 与 start 合并成一次 64 位写。
 *   [63:32] SRC 字节地址  [31:16] TSTEP  [15]=1 表示 MOD=80（否则 0）
 *   [13] burst  [12] bcast  [11:6] lane 基址  [1] dir  [0] start
 * 这样"改 TSTEP → 启动"只剩一笔 MMIO 写，主机不再需要每次 run 前
 * 排空 store buffer（fence），只需在 lane 表装载后 fence 一次。 */
#define WL_G_RUN    0x0520u
/* 0x0528：PE 侧 SPAD bank 翻转（bit0）。只影响 PE 的 ld/st 地址 bit6（bank
 * 选择），host/AGU/DMA 端口仍用物理地址（DSTB bit6）。小层 c 迭代用它在
 * 两个 bank 之间交替，让 gather/scatter 与内核并行。 */
#define WL_G_BANK   0x0528u

/* 这些热点 helper 每次 run/tstep/load 都会被调用（若被 -fno-inline 当
 * 普通函数调用，几百次搬运累计上万拍），所以显式 always_inline。 */
static int g_agu_lanes = -1;
static int g_agu_bank = 0;    /* 0x418 高半 DSTB 当前 bank 位（仅 0/1） */
static int g_pe_bank = -1;    /* 0x0528 当前值缓存（-1=未知，强制写） */

/* AGU 侧 bank 选择：写 0x418 的 DSTB = bank<<6（DSTB 低 6 位 0..63 作
 * bank 内偏移，bit6 选 bank）。仅当 bank 位变化时写一次。 */
static inline WL_AI void wl_agu_set_bank(uint32_t b)
{
    b &= 1u;
    if ((uint32_t)g_agu_bank == b)
        return;
    g_agu_bank = (int)b;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_TDST) =
        ((uint64_t)(b << 6) << 32) | 128u;
}

/* PE 侧 bank 翻转：必须在内核启动前、数组空闲时写（缓存避免重复写）。 */
static inline WL_AI void wl_pe_set_bank(uint32_t b)
{
    b &= 1u;
    if ((uint32_t)g_pe_bank == b)
        return;
    g_pe_bank = (int)b;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_BANK) =
        (uint64_t)b;
}

/* 异步启动内核 / 等待完成：0x0004 写打包 start（[31]=1、[30:17]=行号、
 * [15:0]=拍数）；读回 {done,busy}（bit1=done、bit0=busy）。写后读同地址，
 * CVA6 同地址 store→load 保序（不同地址的 load 可越过写缓冲里的 store）。 */
static inline WL_AI void wl_row_start(uint32_t row, uint32_t cycles)
{
    *(volatile uint32_t *)(uintptr_t)(CGRA_TARGET_BASE + 0x0004u) =
        (cycles & 0xFFFFu) | 0x80000000u | ((row & 0x3FFu) << 17);
}

static inline WL_AI void wl_row_wait(void)
{
    uint32_t i;
    for (i = 0; i < 400000u; i++) {
        uint32_t st = *(volatile uint32_t *)(uintptr_t)
            (CGRA_TARGET_BASE + 0x0004u);
        if ((st & 2u) && !(st & 1u))
            return;
    }
}

static inline WL_AI void wl_agu_shape(uint32_t lanes)
{
    /* tiles=16、tdst=128 全译码不变，只在 lanes 变化时写；DSTB 带当前 bank。 */
    if (g_agu_lanes == (int)lanes)
        return;
    g_agu_lanes = (int)lanes;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_TILES) =
        ((uint64_t)lanes << 32) | 16u;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_TDST) =
        ((uint64_t)(((uint32_t)g_agu_bank & 1u) << 6) << 32) | 128u;
}

static inline WL_AI void wl_agu_tstep(uint32_t tstep, uint32_t mod)
{
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_TSTEP) =
        ((uint64_t)(mod & 0xFFFFu) << 32) | (tstep & 0xFFFFu);
}

static inline WL_AI void wl_agu_load(uint32_t lane_base, const uint64_t *tab,
                               uint32_t n)
{
    volatile uint64_t *dst = (volatile uint64_t *)(uintptr_t)
        (CGRA_TARGET_BASE + WL_G_LANE + (lane_base << 3));
    uint32_t i;
    /* n 只会是 6（小层）/ 8 / 10（大层）：展开成连续 MMIO 写，去掉循环
     * 分支与索引计算（每次表装载 ~1500 条 64-bit 写，循环开销可观）。 */
    switch (n) {
    case 6:
        dst[0] = tab[0]; dst[1] = tab[1]; dst[2] = tab[2];
        dst[3] = tab[3]; dst[4] = tab[4]; dst[5] = tab[5];
        break;
    case 8:
        dst[0] = tab[0]; dst[1] = tab[1]; dst[2] = tab[2];
        dst[3] = tab[3]; dst[4] = tab[4]; dst[5] = tab[5];
        dst[6] = tab[6]; dst[7] = tab[7];
        break;
    case 10:
        dst[0] = tab[0]; dst[1] = tab[1]; dst[2] = tab[2];
        dst[3] = tab[3]; dst[4] = tab[4]; dst[5] = tab[5];
        dst[6] = tab[6]; dst[7] = tab[7]; dst[8] = tab[8];
        dst[9] = tab[9];
        break;
    default:
        for (i = 0; i < n; i++)
            dst[i] = tab[i];
        break;
    }
}

/* lane_base 参数的低 6 位是 CTRL[11:6] 起始 lane（实际只用 0..29，<32）；
 * 高位的空闲 bit6/bit7 直接映射 CTRL[12]/CTRL[13]，随 <<6 一起进入 CTRL：
 *   0x40 = CTRL[12] const gather 16-tile 广播
 *   0x80 = CTRL[13] post gather lane-major burst
 * 这样 run 路径不需要额外的 flags 参数/移位掩码（每次 run 少几条指令，
 * 840 次调用上就是几千拍）。 */
static inline WL_AI void wl_agu_run_flags(int dir, uint32_t lane_base,
                                    uint32_t src_byte)
{
    uint32_t i;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_CTRL) =
        ((uint64_t)src_byte << 32) | 1u |
        ((uint32_t)(dir != 0) << 1) |
        ((uint64_t)lane_base << 6);
    for (i = 0; i < 400000u; i++) {
        /* 同 wl_agu_run_tm：轮询必须读 start 的同一地址（0x0400），不同
         * 地址的 load 会越过写缓冲里的 store 提前返回。 */
        uint32_t st = *(volatile uint32_t *)(uintptr_t)
            (CGRA_TARGET_BASE + WL_G_CTRL);
        if ((st & 2u) && !(st & 1u))
            return;
    }
}

/* lane 表装载之后排空一次 store buffer：表写必须先于后续任何 start 到达
 * AGU。run 本身用 0x0438（TSTEP 与 start 同一笔写），不再逐次 fence。 */
static inline WL_AI void wl_agu_fence(void)
{
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
}

/* 一笔 64 位写同时给定 TSTEP/MOD 并启动，然后轮询完成。 */
static inline WL_AI void wl_agu_run_tm(int dir, uint32_t lane_base,
                                       uint32_t src_byte, uint32_t tstep,
                                       uint32_t mod)
{
    uint32_t i;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_RUN) =
        ((uint64_t)src_byte << 32)
        | ((uint64_t)(tstep & 0xFFFFu) << 16)
        | (mod ? (1ull << 15) : 0ull)
        | 1u
        | ((uint32_t)(dir != 0) << 1)
        | ((uint64_t)lane_base << 6);
    for (i = 0; i < 400000u; i++) {
        /* 轮询必须读“写 start 的同一个地址”。CVA6 的 NR_NI 规则为空，
         * 不同地址的 load 可以越过还在写缓冲里的 store——写 0x0520 后读
         * 0x0400 会读到上一轮的 done=1 直接返回（实测 190 次里 129 次
         * 在 AGU 仍 busy 时就返回，靠后续访问顺序侥幸没出错）。同地址
         * store→load 保序，读到的一定是本轮 start 之后的状态。 */
        uint32_t st = *(volatile uint32_t *)(uintptr_t)
            (CGRA_TARGET_BASE + WL_G_RUN);
        if ((st & 2u) && !(st & 1u))
            return;
    }
}

/* 大层 msg 的合并写版本：0x0520 写后**读同一个地址**轮询状态。CVA6 的
 * NR_NI 规则为空，不同地址的 load 可以越过 pending store——0x0520 写后读
 * 0x0400 会读到上一轮的 done=1 提前返回，导致 start 还在写缓冲里、下一笔
 * run 就被当成已完成（这正是“大层 msg 合并写差 1 个字”的根因）。
 * 读 0x0520 走同地址 store→load 保序，多花约 13 拍/次但正确。 */
static inline WL_AI void wl_agu_run_tm_same(int dir, uint32_t lane_base,
                                            uint32_t src_byte, uint32_t tstep,
                                            uint32_t mod)
{
    uint32_t i;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_RUN) =
        ((uint64_t)src_byte << 32)
        | ((uint64_t)(tstep & 0xFFFFu) << 16)
        | (mod ? (1ull << 15) : 0ull)
        | 1u
        | ((uint32_t)(dir != 0) << 1)
        | ((uint64_t)lane_base << 6);
    for (i = 0; i < 400000u; i++) {
        uint32_t st = *(volatile uint32_t *)(uintptr_t)
            (CGRA_TARGET_BASE + WL_G_RUN);
        if ((st & 2u) && !(st & 1u))
            return;
    }
}

static inline WL_AI void wl_agu_run(int dir, uint32_t lane_base, uint32_t src_byte)
{
    wl_agu_run_flags(dir, lane_base, src_byte);
}

static inline WL_AI void wl_agu_run_bcast(int dir, uint32_t lane_base,
                                    uint32_t src_byte)
{
    wl_agu_run_flags(dir, lane_base | 0x40u, src_byte);
}


#ifndef WL_LDPC_POST_BURST
#define WL_LDPC_POST_BURST 1
#endif

/* post gather：可 burst 的表（g_*_post_burst 由 gen_ldpc_lanes.py 编译期判定）
 * 走 lane-major 16-beat AGU burst，其余回退普通 per-element gather。
 * burst 要求非 const lane 的 shift+16<=80（tstep=1、mod=80 下 16 个 tile 的
 * 源地址连续），判定是常量数组查表，运行期无函数调用开销。 */
#if WL_LDPC_POST_BURST
/* RTL 的 burst 路径已支持按 lane 动态分段（跨 mod 80 的 lane 拆成两段
 * burst），所以所有 post 表都直接走 burst（lane_base bit7→CTRL[13]），不再
 * 查可 burst 标志表。 */
#define WL_POST_GATHER(lb, src) \
    wl_agu_run(0, (lb) | 0x80u, (src))
#define WL_POST_SCAT(lb, src) \
    wl_agu_run(1, (lb) | 0x80u, (src))
#else
#define WL_POST_GATHER(lb, src) wl_agu_run(0, (lb), (src))
#define WL_POST_SCAT(lb, src) wl_agu_run(1, (lb), (src))
#endif

/* 小层 lane 0..5 当前装的 msg 表标识：-1 未知/被破坏，0 = 全 const 0，
 * deg = 该 deg 的真 msg 表。大层会重写 lane 0..deg-1，入口处置 -1。 */
static int g_small_msg_id = -1;

/* 层内 c>0 的快路径：同一个核、同一层内不会换核，常量/IMEM 位图检查与
 * 函数调用开销可以省掉（实测每次约 28 拍 × 190 次 ≈ 4.3k）。
 * 行号/拍数来自 hostgen 生成的常驻基址（cgracc 固定基址布局）：
 *   wl_tslice_ldpc6_spad  → row 264, 160 拍（2 段 75+85）
 *   wl_tslice_ldpcbig_spad→ row 0,   462 拍（8 核微码链 + 跳转气泡）
 * 若 cgracc 的基址布局变化，smoke 会立刻逐字失败（有个硬检查兜底）。 */
#define WL_TSLICE_LDPC6_ROW     264u
#define WL_TSLICE_LDPC6_CYCLES  160u
#define WL_TSLICE_LDPCBIG_ROW   0u
#define WL_TSLICE_LDPCBIG_CYCLES 462u

/* 小层（DEG<=6）整层：5 个 c 迭代在 SPAD 双 bank 上流水（bank(c)=c&1）。
 *   G(c) 把 msg+post 搬进 bank(c)（AGU DSTB bit6 选 bank）；
 *   K(c) 异步启动，PE 侧 bank 翻转寄存器 0x0528 把逻辑 0..63 映射到 bank(c)；
 *   在 K(c) 运行期间，主机用 AGU 在另一 bank 上做 S(c-1) 与 G(c+1)（AGU
 *   串行，先 S 后 G；两者与内核不同 bank，不冲突）。
 * 顺序：G(0)→K(0)；窗口(K0):G(1)；等 K0→K(1)；窗口(K1):S(0)→换 c4 表→G(2)；
 *   等 K1→K(2)；窗口(K2):S(1)→G(3)；等 K2→K(3)；窗口(K3):S(2)→G(4)；
 *   等 K3→K(4)；窗口(K4):S(3)；等 K4；最后 S(4)。
 * 所有 AGU run 写 0x0520 后轮询 0x0520（同地址保序），内核写 0x0004 后
 * 轮询 0x0004，因此“G 完成才启动 K、K 完成才切 bank/scatter”有保证。 */
static inline WL_AI void wl_small_msg_tab(int li, int zero_msg, int deg)
{
    int want = zero_msg ? 0 : deg;
    if (g_small_msg_id == want)
        return;
    wl_agu_load(0u, zero_msg ? g_small_msgz : g_small_msg[li], 6u);
    g_small_msg_id = want;
    wl_agu_fence();
}

/* ldpc6 的常量池（与 hostgen 生成的 cgracc_const_wl_tslice_ldpc6 相同）：
 * spad[12..19]，内核只读 16(=0x7d00) 与 19(=3)。双 bank 流水下 bank1 的
 * 内核逻辑地址 16/19 映射到物理 64+16/19（即表内 offset 80/83），所以每轮
 * 小层开始前把同一张表同时上传到 12 与 76 两个位置（bank0/bank1）。
 * 注：硬判决 signpack 与其它内核会改写 SPAD，不能依赖 stub 的常量位图。 */
static const uint32_t g_ldpc6_const[8] = {
    0u, 0u, 0u, 0u, 0x00007d00u, 1u, 0x00007d00u, 3u,
};
static inline void wl_ldpc6_const_both(void)
{
    /* bank0：整表写在 spad[12..19]（大层不用 12..19）。
     * bank1：内核只读逻辑 16/19 → 物理 80/83；只写这两个字，不能整表写
     * 76..83，否则会盖掉大层常量区 spad[80..121] 的前 4 个字（多迭代时
     * 大层在同一 decode 内还要再跑）。 */
    static const uint32_t c16 = 0x00007d00u;
    static const uint32_t c19 = 3u;
    (void)cgracc_target_upload_bcast(CGRA_TARGET_BASE, 12u, g_ldpc6_const, 8u);
    (void)cgracc_target_upload_bcast(CGRA_TARGET_BASE, 80u, &c16, 1u);
    (void)cgracc_target_upload_bcast(CGRA_TARGET_BASE, 83u, &c19, 1u);
}

static void wl_tiled_layer(int li, const wl_tiled_layer_t *L, int32_t *post,
                           int32_t *msg, int zero_msg, int skip_msg_out)
{
    const uint32_t post_src = (uint32_t)(uintptr_t)post;
    const uint32_t msg_src = (uint32_t)(uintptr_t)msg;
    const uint32_t deg = (uint32_t)L->deg;
    const int need_msg_out = (!skip_msg_out);
    const uint32_t mb = 4u * (uint32_t)L->lbase;
    const uint32_t mc = 64u * deg;      /* 每 c 的 msg 源偏移增量（字节） */
    const uint32_t krow = WL_TSLICE_LDPC6_ROW;
    const uint32_t kcyc = WL_TSLICE_LDPC6_CYCLES;
    int c;

    WL_PROF_START();
    WL_PROF_BEG();
    wl_agu_shape(6u);
    /* post gather/scatter 各装一张 c=0 表在 lanes 6..11 / 12..17；
     * 每次 run 带 0x100（CTRL[14]）→ RTL run 结束后把所用 6 条 lane 的
     * shift 自动 +16 mod 80。gather 表依次服务 G(0..4)，scatter 表依次
     * 服务 S(0..4)，c=4 不再重载（12 条 lane 写替代原来的 30 条）。 */
    wl_agu_load(6u, g_small_post[li][0], 6u);
    wl_agu_load(12u, g_small_post[li][0], 6u);
    wl_agu_fence();               /* lane 表写先于后续 start 到达 AGU */
    wl_pe_set_bank(0);            /* 层起始：数组空闲，bank0 */
    WL_PROF_ADD(_t_load);

    /* ---- G(0) → bank0，启动 K(0) ---- */
    WL_PROF_BEG();
    wl_agu_set_bank(0);
    wl_small_msg_tab(li, zero_msg, (int)deg);
    if (zero_msg)
        wl_agu_run_tm(0, 0x40u, msg_src + mb, deg, 0u);
    else
        wl_agu_run_tm(0, 0u, msg_src + mb, deg, 0u);
    wl_agu_run_tm(0, 6u | 0x80u | 0x100u, post_src, 1u, 80u);
    WL_PROF_ADD(_t_gath);

    wl_row_start(krow, kcyc);

    for (c = 0; c < 5; c++) {
        const uint32_t oth = ((uint32_t)c & 1u) ^ 1u;
        if (c > 0) {
            const int pc = c - 1;
            WL_PROF_BEG();
            wl_agu_set_bank(oth);
            wl_agu_run_tm(1, 12u | 0x80u | 0x100u, post_src, 1u, 80u);
            if (need_msg_out) {
                wl_small_msg_tab(li, 0, (int)deg);
                wl_agu_run_tm(1, 0u, msg_src + mb + (uint32_t)pc * mc,
                              deg, 0u);
            }
            WL_PROF_ADD(_t_scat);
        }
        if (c + 1 < 5) {
            const int nc = c + 1;
            WL_PROF_BEG();
            wl_agu_set_bank(oth);
            wl_small_msg_tab(li, zero_msg, (int)deg);
            if (zero_msg)
                wl_agu_run_tm(0, 0x40u, msg_src + mb + (uint32_t)nc * mc,
                              deg, 0u);
            else
                wl_agu_run_tm(0, 0u, msg_src + mb + (uint32_t)nc * mc,
                              deg, 0u);
            wl_agu_run_tm(0, 6u | 0x80u | 0x100u, post_src, 1u, 80u);
            WL_PROF_ADD(_t_gath);
        }
        WL_PROF_BEG();
        wl_row_wait();
        WL_PROF_ADD(_t_kern);
        if (c + 1 < 5) {
            wl_pe_set_bank(oth);
            wl_row_start(krow, kcyc);
        }
    }

    /* ---- S(4)（bank0）---- */
    WL_PROF_BEG();
    wl_agu_set_bank(0);
    wl_agu_run_tm(1, 12u | 0x80u | 0x100u, post_src, 1u, 80u);
    if (need_msg_out) {
        wl_small_msg_tab(li, 0, (int)deg);
        wl_agu_run_tm(1, 0u, msg_src + mb + 4u * mc, deg, 0u);
    }
    WL_PROF_ADD(_t_scat);
    WL_PROF_END();
}

/* 大层 8 核合并微码链（hostgen 生成：一次装载/一次 run 连续跑完 8 个核；
 * 常量池已重定位到互不重叠的 SPAD 区并常驻，见 cgracc/tiled_big.py）。 */
extern void wl_tslice_ldpcbig_spad(void);

/* ---- 大层（DEG 8/10）：中间结果常驻 SPAD ----
 *
 * 每 c 在一块 tile 的 SPAD 前缀布局：
 *   A 块 [0..10] ：x_raw 0..3、a 4..7、stats 8..10
 *   B 块 [40..50]：x_raw 40..43、a 44..47、stats 48..50
 *   C 块 [64..70]：x_raw 64..65、a 66..67、stats 68..70（DEG10 真实数据；
 *                  DEG8 由 post=32000/msg=0 的 const lane 填成 merge_abc 恒等元）
 * A/B/C 三块的数据用一张合并 lane 表一次 gather 全摆好，8 个核按
 *   st4_b → st2_c → st4 → merge_ab → merge_abc → ap4 → ap4_b → ap2_c
 * 串成一条微码链一次 run 跑完（DEG8 也跑全 8 核，C 块的恒等元保证结果不变）；
 * 最后 post 一次 scatter。
 */
static void wl_tiled_layer_big(int li, const wl_tiled_layer_t *L, int32_t *post,
                               int32_t *msg, int zero_msg, int skip_msg_out,
                               int run_stub)
{
    const int deg = L->deg;
    const uint32_t post_src = (uint32_t)(uintptr_t)post;
    const uint32_t msg_src = (uint32_t)(uintptr_t)msg;
    const uint32_t msg_lb = 16u;
    const uint32_t big_lanes = 10u;   /* 大层表固定 10 条 lane（DEG8 补 2 条 C 块 const） */
    int c;

    WL_PROF_START();
    WL_PROF_BEG();
    g_small_msg_id = -1;      /* 大层重写 lane 0..9（post 表），小层缓存失效 */
    wl_pe_set_bank(0);        /* 大层内核常量在 bank1，PE 不能翻转 */
    wl_agu_set_bank(0);
    wl_agu_shape(big_lanes);
    wl_agu_load(msg_lb, zero_msg ? g_big_msgz[li] : g_big_msg[li],
                big_lanes);
    wl_agu_fence();           /* msg 表先于本层所有 start 到达 AGU */
    WL_PROF_ADD(_t_load);
    for (c = 0; c < 5; c++) {
        const uint32_t msrc =
            msg_src + 4u * (uint32_t)(L->lbase + c * 16 * deg);
        WL_PROF_BEG();
        wl_agu_load(0u, g_big_post[li][c], big_lanes);
        wl_agu_fence();       /* post 表每 c 重写，写完后再启动 */
        WL_PROF_ADD(_t_load);
        WL_PROF_BEG();
        if (zero_msg)
            wl_agu_run_tm_same(0, msg_lb | 0x40u, msrc, (uint32_t)deg, 0u);
        else
            wl_agu_run_tm_same(0, msg_lb, msrc, (uint32_t)deg, 0u);
        wl_agu_run_tm(0, 0x80u, post_src, 1u, 80u);   /* lane 0 + burst */
        WL_PROF_ADD(_t_gath);
        WL_PROF_BEG();
        /* 进入大层区第一层的 c=0 走一次桩（首次装载常量/IMEM，且该次
         * 内核就是本层 c=0 的计算本身，不是空跑）；之后同区大层 c=0 与
         * c>0 一样直接 run_row，不再每层 c=0 进桩查位图/统计。 */
        if (c == 0 && run_stub)
            wl_tslice_ldpcbig_spad();
        else if (cgracc_target_run_row(CGRA_TARGET_BASE,
                                       WL_TSLICE_LDPCBIG_ROW,
                                       WL_TSLICE_LDPCBIG_CYCLES))
            cgracc_stub_err++;
        WL_PROF_ADD(_t_kern);
        WL_PROF_BEG();
        wl_agu_run_tm(1, 0x80u, post_src, 1u, 80u);
        if (!skip_msg_out) {
            if (zero_msg) {
                wl_agu_load(msg_lb, g_big_msg[li], big_lanes);
                wl_agu_fence();
            }
            wl_agu_run_tm_same(1, msg_lb, msrc, (uint32_t)deg, 0u);
            if (zero_msg) {
                wl_agu_load(msg_lb, g_big_msgz[li], big_lanes);
                wl_agu_fence();
            }
        }
        WL_PROF_ADD(_t_scat);
    }
    WL_PROF_END();
}

/* 调试/验证入口：在 RTL 上跑一个 tiled 层的切片核路径（与宏版逐位对比用）。 */
void wl_tiled_test_layer(int L, int32_t *post, int32_t *msg)
{
    if (g_tiled_layers[L].deg <= 6)
        wl_tiled_layer(L, &g_tiled_layers[L], post, msg, 0, 0);
    else
        wl_tiled_layer_big(L, &g_tiled_layers[L], post, msg, 0, 0, 1);
    rt_dcache_flush();    /* 调试入口：让调用方 CPU 读到引擎写回的值 */
}

/* 单层差分测试台（wlbench_ldpc_layers）用的只读描述访问器与小层预热。
 * 描述表是 static，测试台要按 L 生成参考输入/参考结果，因此开一个窄口子；
 * 不改动正常解码路径。 */
int wl_tiled_layer_desc(int L, int *deg, int *lbase, int *cols, int *shs)
{
    const wl_tiled_layer_t *t;
    int i;
    if (L < 0 || L >= WL_LDPC_CGRA_MB)
        return -1;
    t = &g_tiled_layers[L];
    *deg = t->deg;
    *lbase = t->lbase;
    for (i = 0; i < t->deg; i++) {
        cols[i] = t->col[i];
        shs[i] = t->sh[i];
    }
    return 0;
}

/* 小层切片核前置：装/检查 ldpc6 的常量与 IMEM（与解码主循环里的
 * small_ready 预热一致），供单层测试台在跨大层后直接跑小层。
 * 注意：解码主循环保持内联调用（两次调用不跨函数边界），不经过这里——
 * 实测走函数调用会让 42 层每层多 ~1 拍，perf 墙钟 97,782 → 97,930。 */
void wl_tiled_preheat_small(void)
{
    wl_tslice_ldpc6_spad();
    wl_ldpc6_const_both();
}


/* ---- CGRA 硬判决：符号位打包 ----
 * 16 个 tile 并行跑 wl_tslice_signpack（每 tile 一次 96 个 int32 → 24 个
 * 打包字，输出留在本组第一个输入字的位置 data[4*l]）。按 cw 的 16-tile
 * 字块组织数据：每块 16 个连续 cw 字 = 64 个元素（字块 l 对 tile t 是
 * cw 字 W0 + 16*l + t，装元素 E + 64*l + 4*t + 0..3）。
 *   pass0: cw 字 [0,384)   24 块；pass1: [384,768) 24 块；
 *   pass2: cw 字 [768,1040) 17 块（每 tile 17 个打包字）。
 * 上传：AGU gather（非 burst，tstep=4）— lane k=4*i+b 取元素
 *   E + 512*r + 64*i + b + 4*t 写到 tile t 的 local 32*r + k；
 *   32 条 lane 表统一（src_off=64*(k/4)+k%4、shift=0、dst_off=k），每 8 块
 *   一次 run：改 base=E+512*r、dstbase=32*r、tstep=4；pass2 尾块 4 lane。
 * 输出：AGU burst scatter（两 tile 合 64-bit beat），lane l 的 shift=16*l、
 *   dst_off=4*l，一次 run 按 tile 对写回 16 个字。
 * 返回 0 成功；-1 中途失败（调用方 flush 后回退 CPU 硬判决）。 */
extern void wl_tslice_signpack_spad(void);
static const uint64_t g_spk_up_lanes[32] = {
    0x0000000000000000ULL,
    0x0001000000000001ULL,
    0x0002000000000002ULL,
    0x0003000000000003ULL,
    0x0004000000000040ULL,
    0x0005000000000041ULL,
    0x0006000000000042ULL,
    0x0007000000000043ULL,
    0x0008000000000080ULL,
    0x0009000000000081ULL,
    0x000a000000000082ULL,
    0x000b000000000083ULL,
    0x000c0000000000c0ULL,
    0x000d0000000000c1ULL,
    0x000e0000000000c2ULL,
    0x000f0000000000c3ULL,
    0x0010000000000100ULL,
    0x0011000000000101ULL,
    0x0012000000000102ULL,
    0x0013000000000103ULL,
    0x0014000000000140ULL,
    0x0015000000000141ULL,
    0x0016000000000142ULL,
    0x0017000000000143ULL,
    0x0018000000000180ULL,
    0x0019000000000181ULL,
    0x001a000000000182ULL,
    0x001b000000000183ULL,
    0x001c0000000001c0ULL,
    0x001d0000000001c1ULL,
    0x001e0000000001c2ULL,
    0x001f0000000001c3ULL,
};
static const uint64_t g_spk_sc_lanes[24] = {
    0x0000000000000000ULL,
    0x0004001000000000ULL,
    0x0008002000000000ULL,
    0x000c003000000000ULL,
    0x0010004000000000ULL,
    0x0014005000000000ULL,
    0x0018006000000000ULL,
    0x001c007000000000ULL,
    0x0020008000000000ULL,
    0x0024009000000000ULL,
    0x002800a000000000ULL,
    0x002c00b000000000ULL,
    0x003000c000000000ULL,
    0x003400d000000000ULL,
    0x003800e000000000ULL,
    0x003c00f000000000ULL,
    0x0040010000000000ULL,
    0x0044011000000000ULL,
    0x0048012000000000ULL,
    0x004c013000000000ULL,
    0x0050014000000000ULL,
    0x0054015000000000ULL,
    0x0058016000000000ULL,
    0x005c017000000000ULL,
};
/* signpack 常量池（与 hostgen 生成的 cgracc_const_wl_tslice_signpack 相同）：
 * spad[96..109]，四个掩码在 100/103/106/109。桩的 spad_owner 缓存认为
 * 常量只会在换内核时被覆盖，但硬判决每迭代都跑：大层常量（80..121）和
 * 小层 bank1 的溢写（物理 101..121）都会盖掉 96..109；若不重传，第二次
 * 硬判决（多迭代或多码块）会用到被改写的掩码，cw 变乱码。故每次硬判决
 * 自己先把这张表广播回去（14 字，代价很小）。 */
static const uint32_t g_spk_const[14] = {
    0u, 0u, 0u, 0u, 0x00000001u, 0u, 0u, 0x00000100u,
    0u, 0u, 0x00010000u, 0u, 0u, 0x01000000u,
};
static int wl_signpack_cgra(const int32_t *post, uint8_t *cw)
{
    static const uint32_t p_e[3] = { 0u, 1536u, 3072u };
    static const uint32_t p_w[3] = { 0u, 384u, 768u };
    static const uint32_t p_k[3] = { 24u, 24u, 17u };
    const uint32_t post_b = (uint32_t)(uintptr_t)post;
    const uint32_t cw_b = (uint32_t)(uintptr_t)cw;
    const uint32_t err0 = cgracc_stub_err;
    uint32_t pass, r;
    g_agu_lanes = -1;       /* 下面直接改 TILES/TDST，绕过 shape 缓存 */
    g_agu_bank = 0;         /* 末尾 scatter 把 TDST 写回 dstbase=0 */
    g_small_msg_id = -1;    /* lane 0..31 被本函数覆盖，小层 msg 表缓存失效 */
    (void)cgracc_target_upload_bcast(CGRA_TARGET_BASE, 96u,
                                     g_spk_const, 14u);
    for (pass = 0; pass < 3u; pass++) {
        const uint32_t nb = p_k[pass];
        const uint32_t nrun = (nb + 7u) >> 3;   /* 每 run 8 块（32 lane） */
        wl_agu_load(0u, g_spk_up_lanes, 32u);
        for (r = 0; r < nrun; r++) {
            const uint32_t lanes = (nb > 8u * r + 8u) ? 32u
                                 : ((nb - 8u * r) << 2);
            *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_TILES) =
                ((uint64_t)lanes << 32) | 16u;
            /* 0x418: TDST=128（低 32）+ DSTB=32*r（高 32） */
            *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_TDST) =
                ((uint64_t)(32u * r) << 32) | 128u;
            wl_agu_fence();
            wl_agu_run_tm_same(0, 0u,
                               post_b + 4u * (p_e[pass] + 512u * r), 4u, 0u);
        }
        wl_tslice_signpack_spad();
        if (cgracc_stub_err != err0)
            return -1;
        wl_agu_load(0u, g_spk_sc_lanes, nb);
        *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_TILES) =
            ((uint64_t)nb << 32) | 16u;
        *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_TDST) = 128u;
        wl_agu_fence();
        /* lane_base bit7 → CTRL[13] burst；tstep=1、mod=0 */
        wl_agu_run_tm_same(1, 0x80u, cw_b + 4u * p_w[pass], 1u, 0u);
    }
    return 0;
}
#endif /* WL_CGRA_TILED */

static int32_t g_post_cgra_buf[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
static int32_t *g_post_cgra = g_post_cgra_buf;
static int32_t g_msg_cgra[WL_LDPC_CGRA_E];

static int wl_ldpc_decode_cgra_body(const int32_t *llr, int max_iter,
                                    uint8_t *cw)
{
    const wl_q16 scale = (wl_q16)WL_LDPC_CGRA_SCALE_Q16;
    int iter, v, ok = 0;
#ifdef WL_LDPC_PROFILE
    uint32_t _t_fn = wl_prof_rd();
    uint32_t _t_init = _t_fn;
    uint32_t _t_layers = 0u;
#endif
    (void)scale;    /* 共享构建走宏版用 scale；tiled 切片核自带归一化 */

    if (max_iter < 1)
        max_iter = 1;

#if defined(WL_CGRA_TILED)
    /* 复位 PE bank 翻转（上一次运行应已回到 0；这里显式写一次保证） */
    g_pe_bank = -1;
    wl_pe_set_bank(0);
    g_agu_bank = 0;
#endif

    /* init：post 尽量 64 位拷贝。msg 不清零——首迭代 msg gather 用 const 0
     * lane 直填 SPAD（不读 RAM），后续迭代读上一轮 scatter 回写的真值。
     * 原地模式（g_post_cgra == llr）跳过拷贝，但 fence 仍执行：CPU 写 llr
     * 的 store buffer 尾巴必须排空，AGU 才能从 RAM 读到全部新值。 */
    if ((uintptr_t)g_post_cgra == (uintptr_t)llr) {
        /* 原地：无拷贝 */
    } else if ((((uintptr_t)llr | (uintptr_t)g_post_cgra) & 7u) == 0u) {
        const uint64_t *s8 = (const uint64_t *)(uintptr_t)llr;
        uint64_t *d8 = (uint64_t *)(uintptr_t)g_post_cgra;
        for (v = 0; v < WL_LDPC_CGRA_N / 2; v += 16) {
            /* 先成组取满 16 个 64-bit（128B 两行），再成组写回：避免编译器按
             * ld→sd 成对调度时后面的 load 要等前一条 store 的数据依赖。 */
            uint64_t t0 = s8[v],      t1 = s8[v + 1];
            uint64_t t2 = s8[v + 2],  t3 = s8[v + 3];
            uint64_t t4 = s8[v + 4],  t5 = s8[v + 5];
            uint64_t t6 = s8[v + 6],  t7 = s8[v + 7];
            uint64_t t8 = s8[v + 8],  t9 = s8[v + 9];
            uint64_t t10 = s8[v + 10], t11 = s8[v + 11];
            uint64_t t12 = s8[v + 12], t13 = s8[v + 13];
            uint64_t t14 = s8[v + 14], t15 = s8[v + 15];
            d8[v] = t0;      d8[v + 1] = t1;
            d8[v + 2] = t2;  d8[v + 3] = t3;
            d8[v + 4] = t4;  d8[v + 5] = t5;
            d8[v + 6] = t6;  d8[v + 7] = t7;
            d8[v + 8] = t8;  d8[v + 9] = t9;
            d8[v + 10] = t10; d8[v + 11] = t11;
            d8[v + 12] = t12; d8[v + 13] = t13;
            d8[v + 14] = t14; d8[v + 15] = t15;
        }
    } else {
        for (v = 0; v < WL_LDPC_CGRA_N; v++)
            g_post_cgra[v] = llr[v];
    }
    /* CPU 写是 WT 写穿：LLR 已写到 RAM；只需 fence 排空 store buffer，
     * 不需要整片 D$ flush（32 KiB ≈ 4k 拍）。 */
    __asm__ __volatile__("fence" ::: "memory");
#ifdef WL_LDPC_PROFILE
    wl_prof[6] += wl_prof_rd() - _t_init;   /* init 拷贝 */
#endif

    for (iter = 0; iter < max_iter; iter++) {
/* tiled：42 层全部走切片核（DEG<=6 用 wl_tslice_ldpc6，DEG8/10 用分块
 * stats/apply 核）。定义 WL_CGRA_TILED_NO_LDPC 可回退到宏版。 */
#if defined(WL_CGRA_TILED) && !defined(WL_CGRA_TILED_NO_LDPC)
        {
            int L;
            int zero_msg = (iter == 0);
            int skip_msg_out = (max_iter == 1);
            int small_ready = 0;
            int big_ready = 0;
            for (L = 0; L < WL_LDPC_CGRA_MB; L++) {
#ifdef WL_LDPC_PROFILE
                uint32_t _tL = wl_prof_rd();
#endif
                if (g_tiled_layers[L].deg <= 6) {
                    if (!small_ready) {
                        /* 进入小层前同步调一次完整桩：装载/检查 ldpc6 的常量与
                         * IMEM（大层/硬判决可能驱逐过它），并跑一遍空数据内核
                         *（无 RAM 副作用）。之后 38 个小层都用异步启动，不再
                         * 逐 c 走桩检查。 */
                        wl_tslice_ldpc6_spad();
                        wl_ldpc6_const_both();
                        small_ready = 1;
                    }
                    big_ready = 0;   /* 小层段后若再遇大层需重新进桩预热 */
                    wl_tiled_layer(L, &g_tiled_layers[L], g_post_cgra,
                                   g_msg_cgra, zero_msg, skip_msg_out);
                } else {
                    small_ready = 0;
                    wl_tiled_layer_big(L, &g_tiled_layers[L], g_post_cgra,
                                       g_msg_cgra, zero_msg, skip_msg_out,
                                       !big_ready);
                    big_ready = 1;
                }
#ifdef WL_LDPC_PROFILE
                _t_layers += wl_prof_rd() - _tL;
#endif
            }
        }
#else
        WL_LDPC_CALL_ALL_LAYERS(g_post_cgra, g_msg_cgra, scale);
#endif
        /* 硬判决：tiled 路径优先把符号位打包下放到 16 tile 的 CGRA 切片核
         * （wl_tslice_signpack，见 wl_signpack_cgra）；需要 post 8 字节、
         * cw 4 字节对齐。对齐不满足或搬运/核失败时回退 CPU 硬判决。
         * 引擎直接写 RAM 绕过 D$：CPU 读 post/cw 之前整片 D$ 失效一次。 */
#ifdef WL_LDPC_PROFILE
        uint32_t _t_dec = wl_prof_rd();
#endif
        {
        int sign_done = 0;
#if defined(WL_CGRA_TILED) && !defined(WL_CGRA_TILED_NO_LDPC)
        if ((((uintptr_t)g_post_cgra & 7u) == 0u) &&
            (((uintptr_t)cw & 3u) == 0u) &&
            wl_signpack_cgra(g_post_cgra, cw) == 0) {
            rt_dcache_flush();       /* 引擎写 cw 到 RAM：CPU 读前 D$ 失效 */
            sign_done = 1;
        }
#endif
        if (!sign_done) {
        rt_dcache_flush();
        /* CPU 硬判决（回退）：每次 64-bit 读装两个 int32，符号位
         * （bit31/63）右移后直接按字节存 0/1。16 元素/迭代 = 8 ld +
         * 16 srl + 16 sb + 3 循环 = 43 条指令。只需 post 8 字节对齐。 */
        if (((uintptr_t)g_post_cgra & 7u) == 0u) {
            const uint64_t *p = (const uint64_t *)(const void *)g_post_cgra;
            for (v = 0; v < WL_LDPC_CGRA_N / 16; v++) {
                uint64_t w0 = p[0], w1 = p[1], w2 = p[2], w3 = p[3];
                uint64_t w4 = p[4], w5 = p[5], w6 = p[6], w7 = p[7];
                cw[0] = (uint8_t)((w0 >> 31) & 1u);
                cw[1] = (uint8_t)((w0 >> 63) & 1u);
                cw[2] = (uint8_t)((w1 >> 31) & 1u);
                cw[3] = (uint8_t)((w1 >> 63) & 1u);
                cw[4] = (uint8_t)((w2 >> 31) & 1u);
                cw[5] = (uint8_t)((w2 >> 63) & 1u);
                cw[6] = (uint8_t)((w3 >> 31) & 1u);
                cw[7] = (uint8_t)((w3 >> 63) & 1u);
                cw[8] = (uint8_t)((w4 >> 31) & 1u);
                cw[9] = (uint8_t)((w4 >> 63) & 1u);
                cw[10] = (uint8_t)((w5 >> 31) & 1u);
                cw[11] = (uint8_t)((w5 >> 63) & 1u);
                cw[12] = (uint8_t)((w6 >> 31) & 1u);
                cw[13] = (uint8_t)((w6 >> 63) & 1u);
                cw[14] = (uint8_t)((w7 >> 31) & 1u);
                cw[15] = (uint8_t)((w7 >> 63) & 1u);
                p += 8;
                cw += 16;
            }
        } else {
            for (v = 0; v < WL_LDPC_CGRA_N; v++)
                cw[v] = (uint8_t)(g_post_cgra[v] < 0);
        }
        }   /* if (!sign_done) */
        }
#ifdef WL_LDPC_PROFILE
        wl_prof[7] += wl_prof_rd() - _t_dec;    /* dcache flush + 硬判决 */
#endif
        /* 最后一轮不必再判伴随式：ok 与否返回值都是 max_iter，cw 也已写好。 */
        if (iter + 1 < max_iter &&
            wl_ldpc_syndrome_ok(WL_LDPC_CGRA_ZC, cw)) {
            ok = 1;
            iter++;
            break;
        }
    }
#ifdef WL_LDPC_PROFILE
    wl_prof[5] += (wl_prof_rd() - _t_fn) - _t_layers - wl_prof[6] - wl_prof[7];
#endif
    return ok ? iter : max_iter;
}

int wl_ldpc_decode_cgra(const int32_t *llr, int max_iter, uint8_t *cw)
{
    g_post_cgra = g_post_cgra_buf;
    return wl_ldpc_decode_cgra_body(llr, max_iter, cw);
}

/* 原地版：llr 直接作 post 工作区（跳过 4160 字拷贝 + 读端 D$ 冷行开销）。
 * 调用后 llr 被改写；tiled 路径的 wl_ldpc_decode 自动走这里。 */
int wl_ldpc_decode_cgra_inplace(int32_t *llr, int max_iter, uint8_t *cw)
{
    g_post_cgra = llr;
    return wl_ldpc_decode_cgra_body((const int32_t *)llr, max_iter, cw);
}

#undef WL_LDPC_CALL_ALL_LAYERS