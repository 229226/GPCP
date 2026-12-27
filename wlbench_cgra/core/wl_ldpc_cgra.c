/* wl_ldpc_cgra —— BG2/Zc=80 归一化 min-sum 分层译码叶核（C-LDPC@1）
 *
 * 42 个逐层叶核由宏生成：每层把该 BG2 校验行块内 Zc=80 个校验节点一次性
 * 更新（CN min-sum + VN 后验回写），层内 r=0..79 顺序处理，度数由
 * include/wl_ldpc_bg2.h 的编译期表固化为字面量，无运行期 layer 下标、无
 * 不定长循环。主机侧 wl_ldpc_decode_cgra 按 rb=0..41 顺序调用，等价于
 * wl_ldpc_decode(zc=80, layered=1) 的 c=0..3359 扫描顺序，逐位一致（R4）。
 *
 * 边消息 msg[15760] 布局：
 *   - host 宏版（wl_ldpc_layer_*_cgra）：层内下标 = LBASE + r*DEG + k；
 *   - tiled 切片核路径：按 16 行 chunk 转置为 [chunk][边 k][行 i]，
 *     下标 = LBASE + (r/16)*16*DEG + k*16 + (r%16)，使每条 AGU lane 的
 *     16 个字在 RAM 中连续，可直接走 burst gather/scatter（CTRL[13]）。
 *     两侧层区间仍互不重叠（同为 80*DEG 字），数值等价。
 */
#include "wl_ldpc_cgra.h"
#include "wl_ldpc.h"
#if defined(WL_CGRA_TILED)
#include "cgracc_target.h"
#include "gpcp_cgra_rt.h"
extern uint32_t cgracc_stub_err;   /* hostgen 生成的桩里定义（层内快路径用） */
extern void cgracc_spad_invalidate_keep_imem(void);
#endif
#include "wl_ldpc_bg2.h"
#include "wl_ldpc_lanes.h"
#if defined(WL_CGRA_TILED)
#include "wl_ldpc_bg1_layers.h"
#include "wl_ldpc_bg1_lanes.h"
#include "wl_ldpc_bg1_cgra.h"
#endif

/* 当前生效的层表（BG2 默认；BG1 hybrid 运行期临时切换）。 */
static const uint8_t *g_deg_tab = g_layer_deg;
static const uint16_t *g_lbase_tab = g_layer_lbase;
static const uint64_t (*g_spost_tab)[6] = g_small_post0;
static const uint64_t (*g_smsg_tab)[6] = g_small_msg;
static const uint64_t (*g_bpost_tab)[10] = g_big_post0;
static const uint64_t (*g_bmsg_tab)[10] = g_big_msg;
static const uint64_t (*g_bmsgz_tab)[10] = g_big_msgz;
static int g_small_layer_count = WL_LDPC_CGRA_MB;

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
extern void wl_tslice_ldpc6_i0_spad(void);
extern void wl_tslice_ldpc4_i0_spad(void);
extern void wl_tslice_ldpc3_i0_spad(void);
extern void wl_tslice_ldpc5_i0_spad(void);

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
 *   小层：0..5 msg 表（c 的偏移折进 src_byte，全层共用；padding 为 const 0）；
 *         post 表双缓冲：buf0 = gather 6..11 / scatter 12..17，buf1 = gather
 *         18..23 / scatter 24..29；都装 c=0 那一张，run 时 lane_base bit8 置
 *         CTRL[14]，RTL 在 run 完成后把所用 6 条 lane 的 shift 自动
 *         +16 mod 80，5 次 gather/scatter 各自步进用 c=0..4。当前层 K4 等待
 *         期间把下一层表预装到另一缓冲槽，层边界不再串行等装载。
 *   大层：0..9 post gather 表、10..19 msg 表、20..29 post scatter 表（post
 *         两表都装 c=0，run 带 CTRL[14] 自动步进；msg 表与 c 无关常驻）。
 *         数据区压缩在 0..28，双 bank 由 0x0528 flip32 模式切换。
 * 这样小层每层从 36 条 lane 写降到 18 条（post 12 条 + msg 复用）+ 5 次
 * TSTEP 切换；大层每层只装 30 条 lane 表（原每 c 重装 10 条）。
 */
/* 直接内联 MMIO 访问（绕过 HAL 跨 TU 调用）：地址生成引擎寄存器块在 tiled
 * top 的 0x400 段。原来每次 run/tstep/load 都是一次外部函数调用，几百次
 * 搬运累计约 1.3 万拍的调用开销；这里改成本编译单元内的 static inline。 */
#define WL_G_CTRL   0x0400u
#define WL_G_TILES  0x0408u
#define WL_G_TSTEP  0x0410u
#define WL_G_TDST   0x0418u
#define WL_G_LANE   0x0420u
/* 0x0438/0x0520：TSTEP/MOD 与 start 合并成一次 64 位写。
 *   [63:32] SRC 字节地址  [31:16] TSTEP  [15]=1 表示 MOD=80（否则 0）
 *   [14] step（shift 自动 +16 mod80） [13] burst  [12] bcast
 *   [11:6] lane 基址  [4] bank apply  [3] SPAD bank（写进 DSTB bit6）
 *   [2] dpair（64-bit beat 写同 tile 双 bank） [1] dir [0] start
 * 这样"改 TSTEP → 启动"只剩一笔 MMIO 写，主机不再需要每次 run 前
 * 排空 store buffer（fence），只需在 lane 表装载后 fence 一次。 */
#define WL_G_RUN    0x0520u
#define WL_G_NEXT   0x0530u
/* 0x0540：可编程微任务序列器描述符（见 cgra_top_tiled.sv）。一笔 64 位写：
 *   [15:0] kcyc [24:16] krow [30:25] lanes [31] prog(0/1)
 *   [61:32] post_src[31:2] [62] start；读回低两位 {done,busy}。
 * RTL 只执行下载到 0x0600 的 uop 序列；具体 bank/顺序/lane 基址由本文件
 * 的小层程序给出，不再写死在 RTL。 */
#define WL_G_SEQ    0x0540u
#define WL_G_SEQPROG 0x0600u   /* 64 槽 x 16-bit uop（每槽 8 字节） */
#define WL_G_SEQCFG  0x0548u   /* +8*prog：{mod[47:32], tstep[15:0]} */
/* 0x0528：PE 侧 SPAD bank 控制。bit0=翻转，只影响 PE 的 ld/st 地址 bit6
 * （host/AGU/DMA 仍用物理地址 DSTB bit6）；bit1=flip32 模式（只翻转地址
 * 0..31，>=32 的常量池不翻转，大层双 bank 流水用）。小层写 bit0 全范围。 */
#define WL_G_BANK   0x0528u

/* 这些热点 helper 每次 run/tstep/load 都会被调用（若被 -fno-inline 当
 * 普通函数调用，几百次搬运累计上万拍），所以显式 always_inline。 */
static int g_agu_lanes = -1;
static int g_agu_bank = 0;    /* 当前 run 的 SPAD bank（随 CTRL[3]/[4] 下发） */
static int g_pe_bank = -1;    /* 0x0528 当前值缓存（-1=未知，强制写） */

/* AGU 侧 bank 选择：只记缓存，随下一次 run 的 CTRL[3]（bit4=apply）在
 * AGU 启动同拍写进 g_dstbase_q[6]，不再单独写 0x0418。 */
static inline WL_AI void wl_agu_set_bank(uint32_t b)
{
    g_agu_bank = (int)(b & 1u);   /* 随 run 的 CTRL[3] 下发，不再单独写 0x0418 */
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

/* 大层双 bank 模式（0x0528 bit1=1）：bank 翻转只作用于 SPAD 逻辑地址
 * 0..31（压缩后的数据区），>=32 的常量池地址保持物理地址不翻转。
 * 写值 = 2 | bank，与小层的 0/1 共用 g_pe_bank 缓存（模式切换必写）。 */
static inline WL_AI void wl_pe_set_bank32(uint32_t b)
{
    uint32_t v = 2u | (b & 1u);
    if ((uint32_t)g_pe_bank == v)
        return;
    g_pe_bank = (int)v;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_BANK) =
        (uint64_t)v;
}

/* 异步启动内核 / 等待完成：0x0004 写打包 start（[31]=1、[30:17]=行号、
 * [15:0]=拍数）；读回 {done,busy}（bit1=done、bit0=busy）。写后读同地址，
 * CVA6 同地址 store→load 保序（不同地址的 load 可越过写缓冲里的 store）。 */
/* 启动内核并同拍切 PE 侧 bank/mode（bit27=apply、bit16=bank、bit26=flip32）。
 * 旧调用/桩（bit27=0）仍走 0x0528 寄存器的旧语义。 */
static inline WL_AI void wl_row_start(uint32_t row, uint32_t cycles,
                                      uint32_t bank, uint32_t flip32)
{
    *(volatile uint32_t *)(uintptr_t)(CGRA_TARGET_BASE + 0x0004u) =
        (cycles & 0xFFFFu) | 0x80000000u | ((row & 0x1FFu) << 17) |
        (1u << 27) | ((bank & 1u) << 16) | ((flip32 & 1u) << 26);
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
    /* tiles=16、tdst=128 全译码不变，只在 lanes 变化时写；DSTB=0（bank 走 CTRL[3]）。 */
    if (g_agu_lanes == (int)lanes)
        return;
    g_agu_lanes = (int)lanes;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_TILES) =
        ((uint64_t)lanes << 32) | 16u;
    /* TDST 恒为 128（reset 值；signpack 也显式写 128），不随 shape 重写。 */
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
        (((uint32_t)g_agu_bank & 1u) << 3) |
        (1u << 4) |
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

/* ---- 小层可编程序列器（0x0540 + 0x0600 微码）-------------------------
 * 小层 iter0 的调度由本文件下载的 21 条 uop 表达；RTL 只按 uop 顺序执行
 * AGU/KROW/WAIT/END。主机每层写一笔描述符并轮询一次。lane 表仍由主机按
 * 双缓冲预装（当前层执行时预装下一层）。 */
/* 微任务 uop 编码（与 cgra_top_tiled.sv 的 seq_uprog 解码一致）：
 * [1:0] op、[2] bank、[3] dir、[9:4] lane_base、[10] step、[11] flip32。 */
#define WL_SQ_AGU(bank, dir, lb) \
    ((uint16_t)(1u | (((bank) & 1u) << 2) | (((dir) & 1u) << 3) | \
                (((lb) & 0x3Fu) << 4) | (1u << 10)))
#define WL_SQ_ROW(bank) \
    ((uint16_t)(2u | (((bank) & 1u) << 2) | (1u << 11)))
#define WL_SQ_WAIT ((uint16_t)3u)
#define WL_SQ_END  ((uint16_t)0u)

/* 小层 iter0 的微程序（21 条，两个表槽共用）。lane 基址写相对值 6/12，
 * 表槽 0/1 的公共偏移由 WL_G_SEQCFG 的 lane_off 字段给（0 / 12）。
 * 顺序：G0,K0,G1,WAIT K0,K1,S0,G2,WAIT K1,K2,S1,G3,WAIT K2,K3,S2,
 *       G4,WAIT K3,K4,S3,WAIT K4,S4。 */
static const uint16_t wl_sq_small[32] = {
    WL_SQ_AGU(0, 0, 6),  WL_SQ_ROW(0),
    WL_SQ_AGU(1, 0, 6),  WL_SQ_WAIT,
    WL_SQ_ROW(1),
    WL_SQ_AGU(0, 1, 12), WL_SQ_AGU(0, 0, 6),
    WL_SQ_WAIT,           WL_SQ_ROW(0),
    WL_SQ_AGU(1, 1, 12), WL_SQ_AGU(1, 0, 6),
    WL_SQ_WAIT,           WL_SQ_ROW(1),
    WL_SQ_AGU(0, 1, 12), WL_SQ_AGU(0, 0, 6),
    WL_SQ_WAIT,           WL_SQ_ROW(0),
    WL_SQ_AGU(1, 1, 12), WL_SQ_WAIT,
    WL_SQ_AGU(0, 1, 12),
    WL_SQ_END, WL_SQ_END, WL_SQ_END, WL_SQ_END,
    WL_SQ_END, WL_SQ_END, WL_SQ_END, WL_SQ_END,
    WL_SQ_END, WL_SQ_END, WL_SQ_END,
};

static int g_seq_prog_ready = 0;

static inline WL_AI void wl_seq_prog_write(uint32_t idx, uint16_t uop)
{
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_SEQPROG +
                                      8u * idx) = (uint64_t)uop;
}

static inline WL_AI void wl_seq_init(void)
{
    uint32_t i;
    if (g_seq_prog_ready)
        return;
    for (i = 0; i < 21u; i++)
        wl_seq_prog_write(i, wl_sq_small[i]);
    /* 表槽 0：lane_off=0；表槽 1：lane_off=12（18/24 相对 6/12）。 */
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_SEQCFG) =
        ((uint64_t)80u << 32) | 1u;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_SEQCFG + 8u) =
        ((uint64_t)12u << 48) | ((uint64_t)80u << 32) | 1u;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    g_seq_prog_ready = 1;
}

static inline WL_AI void wl_seq_start(uint32_t post_src, uint32_t krow,
                                      uint32_t kcyc, uint32_t lanes,
                                      uint32_t prog)
{
    const uint64_t w = ((uint64_t)(post_src >> 2) << 32)
        | ((uint64_t)(prog & 1u) << 31)
        | ((uint64_t)(lanes & 0x3Fu) << 25)
        | ((uint64_t)(krow & 0x1FFu) << 16)
        | (uint64_t)(kcyc & 0xFFFFu)
        | (1ull << 62);
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_SEQ) = w;
}

static inline WL_AI void wl_seq_wait(void)
{
    uint32_t i;
    for (i = 0; i < 400000u; i++) {
        uint32_t st = *(volatile uint32_t *)(uintptr_t)
            (CGRA_TARGET_BASE + WL_G_SEQ);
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

/* 0x0520：写第一笔命令并返回（不轮询）；0x0530：预挂第二笔命令。
 * 主机把同 bank 的 S(c-1) 与 G(c+1) 连续下发后，只在 0x0530（与预挂
 * store 同地址，保证 store→load 保序）轮询一次。 */
static inline WL_AI void wl_agu_post_tm(int dir, uint32_t lane_base,
                                        uint32_t src_byte, uint32_t tstep,
                                        uint32_t mod)
{
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_RUN) =
        ((uint64_t)src_byte << 32)
        | ((uint64_t)(tstep & 0xFFFFu) << 16)
        | (mod ? (1ull << 15) : 0ull)
        | 1u
        | ((uint32_t)(dir != 0) << 1)
        | (((uint32_t)g_agu_bank & 1u) << 3)
        | (1u << 4)
        | ((uint64_t)lane_base << 6);
}
static inline WL_AI void wl_agu_post_next_tm(int dir, uint32_t lane_base,
                                             uint32_t src_byte, uint32_t tstep,
                                             uint32_t mod)
{
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_NEXT) =
        ((uint64_t)src_byte << 32)
        | ((uint64_t)(tstep & 0xFFFFu) << 16)
        | (mod ? (1ull << 15) : 0ull)
        | 1u
        | ((uint32_t)(dir != 0) << 1)
        | (((uint32_t)g_agu_bank & 1u) << 3)
        | (1u << 4)
        | ((uint64_t)lane_base << 6);
}
static inline WL_AI void wl_agu_wait_cur(void)
{
    uint32_t i;
    for (i = 0; i < 400000u; i++) {
        uint32_t st = *(volatile uint32_t *)(uintptr_t)
            (CGRA_TARGET_BASE + WL_G_RUN);
        if ((st & 2u) && !(st & 1u))
            return;
    }
}
static inline WL_AI void wl_agu_wait_next(void)
{
    uint32_t i;
    for (i = 0; i < 400000u; i++) {
        uint32_t st = *(volatile uint32_t *)(uintptr_t)
            (CGRA_TARGET_BASE + WL_G_NEXT);
        if ((st & 2u) && !(st & 1u))
            return;
    }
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
        | (((uint32_t)g_agu_bank & 1u) << 3)
        | (1u << 4)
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
        | (((uint32_t)g_agu_bank & 1u) << 3)
        | (1u << 4)
        | ((uint64_t)lane_base << 6);
    for (i = 0; i < 400000u; i++) {
        uint32_t st = *(volatile uint32_t *)(uintptr_t)
            (CGRA_TARGET_BASE + WL_G_RUN);
        if ((st & 2u) && !(st & 1u))
            return;
    }
}

/* dpair 模式（CTRL[2]）：burst gather 的 64-bit R beat 低/高字写到**同一**
 * tile 的 bank0/bank1 同 word；每 2 拍推进一个 tile、word 每拍 +0/+1。
 * signpack 上传专用（lane=block，dst_off=2*block，32 拍搬 64 字）。 */
static inline WL_AI void wl_agu_run_tm_dp(int dir, uint32_t lane_base,
                                          uint32_t src_byte, uint32_t tstep,
                                          uint32_t mod)
{
    uint32_t i;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_RUN) =
        ((uint64_t)src_byte << 32)
        | ((uint64_t)(tstep & 0xFFFFu) << 16)
        | (mod ? (1ull << 15) : 0ull)
        | 4u
        | 1u
        | ((uint32_t)(dir != 0) << 1)
        | (((uint32_t)g_agu_bank & 1u) << 3)
        | (1u << 4)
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
 * deg = 该 deg 的真 msg 表。大层会重写 lane 0..29，入口处置 -1。 */
static int g_small_msg_id = -1;
/* 小层 post lane 表双缓冲：buf0 = gather 6..11 / scatter 12..17，
 * buf1 = gather 18..23 / scatter 24..29（lanes 0..5 归 msg 表）。
 * g_small_tab_li 记录当前 buf 里装的是哪一层的表，-1 表示未知。 */
static int g_small_tab_li = -1;
static int g_small_tab_buf = 0;

/* 层内 c>0 的快路径：同一个核、同一层内不会换核，常量/IMEM 位图检查与
 * 函数调用开销可以省掉（实测每次约 28 拍 × 190 次 ≈ 4.3k）。
 * 行号/拍数来自 hostgen 生成的常驻基址（cgracc 固定基址布局）：
 *   wl_tslice_ldpc6_spad   → row 264, 160 拍（2 段 75+85）
 *   wl_tslice_ldpc6_i0_spad→ row 0,   148 拍（iter0 无 msg 输入变体）
 *   wl_tslice_ldpc4_i0_spad→ row 148,  95 拍（iter0 DEG4 特化）
 *   wl_tslice_ldpc3_i0_spad→ row 243,  48 拍（iter0 DEG3 特化）
 *   wl_tslice_ldpc5_i0_spad→ row 291, 121 拍（iter0 DEG5 特化）
 *   wl_tslice_ldpcbig_spad → row 0,   462 拍（DEG10 全链 8 核 + 跳转气泡）
 *   DEG8 运行时 patch merge_ab 末行 jmp 到 ap4，跑 5 核链 353 拍
 * 若 cgracc 的基址布局变化，smoke 会立刻逐字失败（有个硬检查兜底）。 */
#define WL_TSLICE_LDPC6_ROW     264u
#define WL_TSLICE_LDPC6_CYCLES  160u
#define WL_TSLICE_LDPC6_I0_ROW      0u
#define WL_TSLICE_LDPC6_I0_CYCLES   148u
#define WL_TSLICE_LDPC4_I0_ROW      148u
#define WL_TSLICE_LDPC4_I0_CYCLES   95u
#define WL_TSLICE_LDPC3_I0_ROW      243u
#define WL_TSLICE_LDPC3_I0_CYCLES   48u
#define WL_TSLICE_LDPC5_I0_ROW      291u
#define WL_TSLICE_LDPC5_I0_CYCLES   121u
#define WL_TSLICE_LDPCBIG_ROW   0u
#define WL_TSLICE_LDPCBIG_CYCLES 462u
#define WL_TSLICE_LDPCBIG8_CYCLES 353u   /* DEG8 5 核链（跳过 C 块三核） */
#define WL_TSLICE_SIGNPACK_ROW      0u
#define WL_TSLICE_SIGNPACK_CYCLES   388u

/* 小层（DEG<=6）整层：5 个 c 迭代在 SPAD 双 bank 上流水（bank(c)=c&1）。
 *   G(c) 把 post（iter>=1 还有 msg）搬进 bank(c)（AGU CTRL[3] 选 bank）；
 *   K(c) 异步启动，行启动字带 PE bank/mode（bit16/bit26/bit27=1）把逻辑
 *   0..63 映射到 bank(c)；
 *   在 K(c) 运行期间，主机用 AGU 在另一 bank 上做 S(c-1) 与 G(c+1)（AGU
 *   串行，先 S 后 G；两者与内核不同 bank，不冲突）。
 * 顺序：G(0)→K(0)；窗口(K0):G(1)；等 K0→K(1)；窗口(K1):S(0)→G(2)；
 *   等 K1→K(2)；窗口(K2):S(1)→G(3)；等 K2→K(3)；窗口(K3):S(2)→G(4)；
 *   等 K3→K(4)；窗口(K4):S(3)；等 K4；最后 S(4)。
 * 所有 AGU run 写 0x0520 后轮询 0x0520（同地址保序），内核写 0x0004 后
 * 轮询 0x0004，因此“G 完成才启动 K、K 完成才切 bank/scatter”有保证。 */
static inline WL_AI void wl_small_msg_tab(int li, int zero_msg, int deg)
{
    int want = zero_msg ? 0 : deg;
    if (g_small_msg_id == want)
        return;
    wl_agu_load(0u, zero_msg ? g_small_msgz : g_smsg_tab[li], 6u);
    g_small_msg_id = want;
    wl_agu_fence();
}

/* 小层核常量池：tiled_big.CONST_RELOC 统一重定位到 fixed bank1 地址
 * 88..123（ldpc6 88..95、i0 96..103、deg4 104..109、deg3 110..117、
 * deg5 118..123）。小层改用 pe_flip32 模式（行启动 bit26=1，只翻数据
 * 0..31），常量 >=32 不随 bank 翻转，一张表两个 bank 都能读；各核
 * spill 33..58 也固定在 bank0，不会与数据 0..11 或常量冲突。
 * 常量由各核 _spad 桩按自己的 const_base 上传，只在该段开始前一次。 */

/* 慢路径（多迭代 / iter0 需写回 msg）：主机逐 c 下发 S(c-1)+G(c+1)
 * 成对命令并轮询。拆成 noinline 函数，避免慢路径代码膨胀改变单迭代
 * 快路径的代码布局（实测内联时单迭代 perf 慢 ~380 拍）。 */
static __attribute__((noinline)) void wl_tiled_layer_slow(
    int li, int deg_i, int lbase_i, int32_t *post, int32_t *msg,
    int zero_msg, int skip_msg_out)
{
    const uint32_t post_src = (uint32_t)(uintptr_t)post;
    const uint32_t msg_src = (uint32_t)(uintptr_t)msg;
    const uint32_t deg = (uint32_t)deg_i;
    const int need_msg_out = (!skip_msg_out);
    const uint32_t mb = 4u * (uint32_t)lbase_i;
    const uint32_t mc = 64u * deg;      /* 每 c 的 msg 源偏移增量（字节） */
    uint32_t krow, kcyc;
    const uint32_t gbase = g_small_tab_buf ? 18u : 6u;
    const uint32_t sbase = g_small_tab_buf ? 24u : 12u;
    int c;

    if (!zero_msg) {
        krow = WL_TSLICE_LDPC6_ROW;
        kcyc = WL_TSLICE_LDPC6_CYCLES;
    } else if (deg == 3u) {
        krow = WL_TSLICE_LDPC3_I0_ROW;
        kcyc = WL_TSLICE_LDPC3_I0_CYCLES;
    } else if (deg == 4u) {
        krow = WL_TSLICE_LDPC4_I0_ROW;
        kcyc = WL_TSLICE_LDPC4_I0_CYCLES;
    } else if (deg == 5u) {
        krow = WL_TSLICE_LDPC5_I0_ROW;
        kcyc = WL_TSLICE_LDPC5_I0_CYCLES;
    } else {
        krow = WL_TSLICE_LDPC6_I0_ROW;
        kcyc = WL_TSLICE_LDPC6_I0_CYCLES;
    }

    WL_PROF_START();
    /* iter0（zero_msg）：i0 核直接取 post（不读 msg 输入），免去每 chunk 的
     * const-0 msg gather；iter>=1 仍需先 gather 真 msg。 */
    /* ---- G(0) → bank0，启动 K(0) ---- */
    WL_PROF_BEG();
    wl_agu_set_bank(0);
    if (!zero_msg) {
        wl_small_msg_tab(li, 0, (int)deg);
        /* 转置 msg 布局：每条 lane 的 16 行在 RAM 连续 → burst gather；
         * msg gather 与 post gather 同 bank 成对下发，只轮询一次。 */
        wl_agu_post_tm(0, 0x80u, msg_src + mb, 1u, 0u);
        wl_agu_post_next_tm(0, gbase | 0x80u | 0x100u, post_src, 1u, 80u);
        wl_agu_wait_next();
    } else {
        wl_agu_run_tm(0, gbase | 0x80u | 0x100u, post_src, 1u, 80u);
    }
    WL_PROF_ADD(_t_gath);

    wl_row_start(krow, kcyc, 0u, 1u);

    for (c = 0; c < 5; c++) {
        const uint32_t oth = ((uint32_t)c & 1u) ^ 1u;
        if (c > 0) {
            const int pc = c - 1;
            WL_PROF_BEG();
            wl_agu_set_bank(oth);
            if (need_msg_out) {
                /* 同 bank 两条 scatter（post + msg）成对下发，一次轮询。 */
                wl_small_msg_tab(li, 0, (int)deg);
                wl_agu_post_tm(1, sbase | 0x80u | 0x100u, post_src, 1u, 80u);
                wl_agu_post_next_tm(1, 0x80u,
                                    msg_src + mb + (uint32_t)pc * mc, 1u, 0u);
                wl_agu_wait_next();
            } else {
                wl_agu_run_tm(1, sbase | 0x80u | 0x100u, post_src, 1u, 80u);
            }
            WL_PROF_ADD(_t_scat);
        }
        if (c + 1 < 5) {
            const int nc = c + 1;
            WL_PROF_BEG();
            wl_agu_set_bank(oth);
            if (!zero_msg) {
                /* 同 bank 两条 gather（msg + post）成对下发，一次轮询。 */
                wl_small_msg_tab(li, 0, (int)deg);
                wl_agu_post_tm(0, 0x80u, msg_src + mb + (uint32_t)nc * mc,
                               1u, 0u);
                wl_agu_post_next_tm(0, gbase | 0x80u | 0x100u,
                                    post_src, 1u, 80u);
                wl_agu_wait_next();
            } else {
                wl_agu_run_tm(0, gbase | 0x80u | 0x100u, post_src, 1u, 80u);
            }
            WL_PROF_ADD(_t_gath);
        }
        if (c == 4) {
            /* S3 已完成、AGU 空闲，K4 还在跑：把下一小层的 post 表预装到
             * 另一缓冲槽（lanes 18..29 或 6..17），与 K4 重叠。 */
            const int nli = li + 1;
            if (nli < g_small_layer_count &&
                g_deg_tab[nli] <= 6) {
                const int nbuf = g_small_tab_buf ^ 1;
                const uint32_t ng = nbuf ? 18u : 6u;
                const uint32_t ns = nbuf ? 24u : 12u;
                wl_agu_load(ng, g_spost_tab[nli], 6u);
                wl_agu_load(ns, g_spost_tab[nli], 6u);
                wl_agu_fence();
                g_small_tab_buf = nbuf;
                g_small_tab_li = nli;
            }
        }
        WL_PROF_BEG();
        wl_row_wait();
        WL_PROF_ADD(_t_kern);
        if (c + 1 < 5) {
            wl_row_start(krow, kcyc, oth, 1u);
        }
    }

    /* ---- S(4)（bank0）---- */
    WL_PROF_BEG();
    wl_agu_set_bank(0);
    if (need_msg_out) {
        wl_small_msg_tab(li, 0, (int)deg);
        wl_agu_post_tm(1, sbase | 0x80u | 0x100u, post_src, 1u, 80u);
        wl_agu_post_next_tm(1, 0x80u, msg_src + mb + 4u * mc, 1u, 0u);
        wl_agu_wait_next();
    } else {
        wl_agu_run_tm(1, sbase | 0x80u | 0x100u, post_src, 1u, 80u);
    }
    WL_PROF_ADD(_t_scat);
    WL_PROF_END();
}

static inline WL_AI void wl_tiled_layer(int li, int deg_i, int lbase_i,
                                        int32_t *post, int32_t *msg,
                                        int zero_msg, int skip_msg_out)
{
    const uint32_t post_src = (uint32_t)(uintptr_t)post;
    const uint32_t deg = (uint32_t)deg_i;
    const int need_msg_out = (!skip_msg_out);
    uint32_t krow, kcyc;
    if (!zero_msg) {
        krow = WL_TSLICE_LDPC6_ROW;
        kcyc = WL_TSLICE_LDPC6_CYCLES;
    } else if (deg == 3u) {
        krow = WL_TSLICE_LDPC3_I0_ROW;
        kcyc = WL_TSLICE_LDPC3_I0_CYCLES;
    } else if (deg == 4u) {
        krow = WL_TSLICE_LDPC4_I0_ROW;
        kcyc = WL_TSLICE_LDPC4_I0_CYCLES;
    } else if (deg == 5u) {
        krow = WL_TSLICE_LDPC5_I0_ROW;
        kcyc = WL_TSLICE_LDPC5_I0_CYCLES;
    } else {
        krow = WL_TSLICE_LDPC6_I0_ROW;
        kcyc = WL_TSLICE_LDPC6_I0_CYCLES;
    }
    const uint32_t gbase = g_small_tab_buf ? 18u : 6u;
    /* gather/scatter 必须各用一张表：CTRL[14] 会对 run 用到的 lane 做
     * shift+16 mod80 自动步进，共用表会让两条方向互相叠加步进。 */
    const uint32_t sbase = g_small_tab_buf ? 24u : 12u;

    WL_PROF_START();
    WL_PROF_BEG();
    /* iter0 单迭代快路径没有 msg lane：post 表只有 deg 条真实 lane，
     * shape 到 deg 可省掉 6-deg 条 padding/const lane 的逐 run 处理。
     * iter>=1 仍需 6 条 lane：ldpc6 用 padding 边填 0/32000 恒等元。 */
    wl_agu_shape((zero_msg && !need_msg_out) ? deg : 6u);
    if (g_small_tab_li != li) {
        /* 上一层的 K4 等待期已预装走另一缓冲槽；未命中时在此装载。
         * fast path 只用前 deg 条真实 lane，padding lane 不必写。 */
        wl_agu_load(gbase, g_spost_tab[li], 6u);
        wl_agu_load(sbase, g_spost_tab[li], 6u);
        g_small_tab_li = li;
        wl_agu_fence();
    }
    wl_pe_set_bank(0);            /* 层起始：数组空闲，bank0 */
    WL_PROF_ADD(_t_load);

    /* iter0 单迭代快路径：整层交给 0x0540 硬件序列器。主机写一笔描述符
     * 后立即把下一层的 lane 表预装到另一缓冲槽（与整层执行重叠），最后
     * 只轮询一次。硬件按 5 个 c 的双 bank 流水自动发 10 次 AGU run 和
     * 5 次内核起停，省掉主机侧全部 MMIO 往返。 */
    if (zero_msg && !need_msg_out) {
        const int nli = li + 1;

        WL_PROF_BEG();
        if (!g_seq_prog_ready)
            wl_seq_init();
        wl_seq_start(post_src, krow, kcyc, deg, (uint32_t)g_small_tab_buf);
        g_agu_lanes = (int)deg;   /* 序列器 CFG 会把 LANES 写成 deg */
        if (nli < g_small_layer_count && g_deg_tab[nli] <= 6) {
            const int nbuf = g_small_tab_buf ^ 1;
            const uint32_t ng = nbuf ? 18u : 6u;
            const uint32_t ns = nbuf ? 24u : 12u;
            wl_agu_load(ng, g_spost_tab[nli], 6u);
            wl_agu_load(ns, g_spost_tab[nli], 6u);
            wl_agu_fence();
            g_small_tab_buf = nbuf;
            g_small_tab_li = nli;
        }
        wl_seq_wait();
        /* K4 以 bank0 + flip32=1 结束，PE 侧等效 0x0528 = 2。 */
        g_pe_bank = 2;
        WL_PROF_ADD(_t_scat);
        WL_PROF_END();
        return;
    }

#ifdef WL_LDPC_PROFILE
    wl_prof[1] += _t_load;   /* slow 函数内部自行打点，这里只记表装载 */
#endif
    wl_tiled_layer_slow(li, deg_i, lbase_i, post, msg, zero_msg,
                        skip_msg_out);
}

/* 大层 8 核合并微码链（hostgen 生成：一次装载/一次 run 连续跑完 8 个核；
 * 常量池已重定位到互不重叠的 SPAD 区并常驻，见 cgracc/tiled_big.py）。 */
extern void wl_tslice_ldpcbig_spad(void);
/* deg=8 时把 merge_ab 末行 jmp 改到 ap4（跳过 C 块三核），deg=10 写回默认链。 */
extern void wl_tslice_ldpcbig_patch(int deg);

/* ---- 大层（DEG 8/10）：中间结果常驻 SPAD，双 bank 流水 ----
 *
 * 每 c 在一块 tile 的 SPAD 紧凑数据区 0..28（bank0/bank1 各一份，PE 端
 * 0x0528 flip32 模式按 c&1 翻转；常量池在 >=32 不随翻转）：
 *   A 块 [0..10] ：x_raw 0..3、a 4..7、stats 8..10
 *   B 块 [11..21]：x_raw 11..14、a 15..18、stats 19..21
 *   C 块 [22..28]：x_raw 22..23、a 24..25、stats 26..28（DEG10 真实数据；
 *                  DEG8 由 post=32000/msg=0 的 const lane 填成 merge_abc 恒等元）
 * 微码地址由 tiled_big.py 从旧布局 0..10/40..50/64..70 重定位到 0..10/11..21/22..28。
 * A/B/C 三块的数据用一张合并 lane 表一次 gather 全摆好，8 个核按
 *   st4_b → st4 → merge_ab → st2_c → merge_abc → ap2_c → ap4 → ap4_b
 * 串成一条微码链一次 462 拍 run 跑完（DEG10）。DEG8 运行期把 merge_ab
 * 末行 jmp 改到 ap4，跳过 C 块三核跑 5 核链 353 拍（A/B 合并结果即最终
 * 结果，C 块 SPAD 保持 gather 的 const 填充且 scatter 时 const lane 不写回）。
 * 双 bank 流水与小块相同：K(c) 在 bank(c&1) 上异步跑，另一 bank 上先 S(c-1)
 * 再 G(c+1)；post gather/scatter 各一张 c=0 表由 CTRL[14] 自动步进，msg 表常驻。
 * 首个大层 c=0 仍走同步桩（首次装常量/IMEM 兼当次计算），其余 c/层全异步。
 * 最后 post 一次 scatter。
 */
static __attribute__((noinline)) void wl_tiled_layer_big(
    int li, int deg_i, int lbase_i, int32_t *post, int32_t *msg,
    int zero_msg, int skip_msg_out, int run_stub)
{
    const int deg = deg_i;
    const uint32_t post_src = (uint32_t)(uintptr_t)post;
    const uint32_t msg_src = (uint32_t)(uintptr_t)msg;
    const uint32_t msg_lb = 10u;      /* lanes 10..19 msg；0..9 post gather；20..29 post scatter */
    const uint32_t big_lanes = 10u;   /* 大层表固定 10 条 lane（DEG8 补 2 条 C 块 const） */
    const uint32_t krow = WL_TSLICE_LDPCBIG_ROW;
    /* DEG8 跳过 C 块三核（5 核链 353 拍）；DEG10 走全链 462 拍。 */
    const uint32_t kcyc = (deg == 8) ? WL_TSLICE_LDPCBIG8_CYCLES
                                     : WL_TSLICE_LDPCBIG_CYCLES;
    const int need_msg_out = (!skip_msg_out);
    int c, c0;

    WL_PROF_START();
    WL_PROF_BEG();
    g_small_msg_id = -1;      /* 大层重写 lane 0..29（post/msg 表），小层缓存失效 */
    g_small_tab_li = -1;
    wl_pe_set_bank32(0);      /* 大层常量在 >=32，PE 用 flip32 模式 */
    wl_agu_set_bank(0);
    wl_agu_shape(big_lanes);
    /* msg 表与 c 无关常驻 lanes10..19；post gather/scatter 各装一张 c=0 表
     * 在 lanes0..9 / 20..29，由 CTRL[14] 自动 +16 mod 80 步进服务 c=0..4。 */
    wl_agu_load(msg_lb, zero_msg ? g_bmsgz_tab[li] : g_bmsg_tab[li],
                big_lanes);
    wl_agu_load(0u, g_bpost_tab[li], big_lanes);
    wl_agu_load(20u, g_bpost_tab[li], big_lanes);
    wl_agu_fence();           /* 表写先于本层所有 start 到达 AGU */
    WL_PROF_ADD(_t_load);

    /* ---- G(0) → bank0 ---- */
    WL_PROF_BEG();
    wl_agu_set_bank(0);
    {
        const uint32_t msrc = msg_src + 4u * (uint32_t)lbase_i;
        /* msg gather 与 post gather 同 bank 成对下发，只轮询一次。 */
        if (zero_msg)
            wl_agu_post_tm(0, msg_lb | 0x40u, msrc, (uint32_t)deg, 0u);
        else
            wl_agu_post_tm(0, msg_lb | 0x80u, msrc, 1u, 0u);
        wl_agu_post_next_tm(0, 0u | 0x80u | 0x100u, post_src, 1u, 80u);
        wl_agu_wait_next();
    }
    WL_PROF_ADD(_t_gath);

    if (run_stub) {
        /* 进入大层区第一层的 c=0：桩同步跑完（首次装常量/IMEM，且这次内核
         * 就是本层 c=0 的计算本身）。桩内按默认 8 核链跑 462 拍——DEG8 用
         * C 块恒等元结果同样正确；之后 patch 到本层 deg 的链（DEG8 5 核
         * 353 拍）用于 c>=1，再 G(1) 到 bank1 启动异步 K(1)。 */
        wl_tslice_ldpcbig_patch(10);   /* 桩内必须是默认链 */
        WL_PROF_BEG();
        wl_tslice_ldpcbig_spad();
        WL_PROF_ADD(_t_kern);
        wl_tslice_ldpcbig_patch(deg);  /* c>=1 按本层 deg 切链 */
        WL_PROF_BEG();
        wl_agu_set_bank(1);
        {
            const uint32_t msrc = msg_src +
                4u * (uint32_t)(lbase_i + 16 * deg);
            if (zero_msg)
                wl_agu_post_tm(0, msg_lb | 0x40u, msrc, (uint32_t)deg, 0u);
            else
                wl_agu_post_tm(0, msg_lb | 0x80u, msrc, 1u, 0u);
            wl_agu_post_next_tm(0, 0u | 0x80u | 0x100u, post_src, 1u, 80u);
            wl_agu_wait_next();
        }
        WL_PROF_ADD(_t_gath);
        wl_row_start(krow, kcyc, 1u, 1u);
        c0 = 1;
    } else {
        /* 同区后续大层：常量/IMEM 已常驻，c=0 也异步启动。 */
        wl_tslice_ldpcbig_patch(deg);
        wl_row_start(krow, kcyc, 0u, 1u);
        c0 = 0;
    }

    /* 双 bank 流水：K(c) 在 bank p=c&1 上跑，另一 bank 上先 S(c-1) 再
     * G(c+1)（同一 bank，AGU 串行：先卸旧 c 再装新 c）。 */
    for (c = c0; c < 5; c++) {
        const uint32_t oth = ((uint32_t)c & 1u) ^ 1u;
        if (c > 0) {
            const int pc = c - 1;
            WL_PROF_BEG();
            wl_agu_set_bank(oth);
            if (need_msg_out) {
                const uint32_t mscat = msg_src +
                    4u * (uint32_t)(lbase_i + pc * 16 * deg);
                /* zero_msg 迭代里 msg 表是 const-0 广播表，scatter 必须换回
                 * 真 msg 表才能从 SPAD 读回 0 写进 RAM；成对下发前先装表
                 * 并 fence，两笔完成后再换回。 */
                if (zero_msg) {
                    wl_agu_load(msg_lb, g_bmsg_tab[li], big_lanes);
                    wl_agu_fence();
                }
                wl_agu_post_tm(1, 20u | 0x80u | 0x100u, post_src, 1u, 80u);
                wl_agu_post_next_tm(1, msg_lb | 0x80u, mscat, 1u, 0u);
                wl_agu_wait_next();
                if (zero_msg) {
                    wl_agu_load(msg_lb, g_bmsgz_tab[li], big_lanes);
                    wl_agu_fence();
                }
            } else {
                wl_agu_run_tm(1, 20u | 0x80u | 0x100u, post_src, 1u, 80u);
            }
            WL_PROF_ADD(_t_scat);
        }
        if (c + 1 < 5) {
            const int nc = c + 1;
            WL_PROF_BEG();
            wl_agu_set_bank(oth);
            {
                const uint32_t msrc = msg_src +
                    4u * (uint32_t)(lbase_i + nc * 16 * deg);
                if (zero_msg)
                    wl_agu_post_tm(0, msg_lb | 0x40u, msrc,
                                   (uint32_t)deg, 0u);
                else
                    wl_agu_post_tm(0, msg_lb | 0x80u, msrc, 1u, 0u);
                wl_agu_post_next_tm(0, 0u | 0x80u | 0x100u,
                                    post_src, 1u, 80u);
                wl_agu_wait_next();
            }
            WL_PROF_ADD(_t_gath);
        }
        WL_PROF_BEG();
        wl_row_wait();
        WL_PROF_ADD(_t_kern);
        if (c + 1 < 5) {
            wl_row_start(krow, kcyc, oth, 1u);
        }
    }

    /* ---- S(4)（bank0）---- */
    WL_PROF_BEG();
    wl_agu_set_bank(0);
    if (need_msg_out) {
        const uint32_t mscat = msg_src + 4u * (uint32_t)(lbase_i + 4 * 16 * deg);
        if (zero_msg) {
            wl_agu_load(msg_lb, g_bmsg_tab[li], big_lanes);
            wl_agu_fence();
        }
        wl_agu_post_tm(1, 20u | 0x80u | 0x100u, post_src, 1u, 80u);
        wl_agu_post_next_tm(1, msg_lb | 0x80u, mscat, 1u, 0u);
        wl_agu_wait_next();
        if (zero_msg) {
            wl_agu_load(msg_lb, g_bmsgz_tab[li], big_lanes);
            wl_agu_fence();
        }
    } else {
        wl_agu_run_tm(1, 20u | 0x80u | 0x100u, post_src, 1u, 80u);
    }
    WL_PROF_ADD(_t_scat);
    WL_PROF_END();
}

/* 调试/验证入口：在 RTL 上跑一个 tiled 层的切片核路径（与宏版逐位对比用）。 */
void wl_tiled_test_layer(int L, int32_t *post, int32_t *msg)
{
    if (g_layer_deg[L] <= 6)
        wl_tiled_layer(L, (int)g_layer_deg[L], (int)g_layer_lbase[L],
                       post, msg, 0, 0);
    else
        wl_tiled_layer_big(L, (int)g_layer_deg[L], (int)g_layer_lbase[L],
                           post, msg, 0, 0, 1);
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
    wl_tslice_ldpc6_spad();   /* 常量按其重定位基址 88..95 一并上传 */
}


/* ---- CGRA 硬判决：符号位打包 ----
 * 16 个 tile 并行跑 wl_tslice_signpack（每 tile 一次 96 个 int32 → 24 个
 * 打包字，输出留在本组第一个输入字的位置 data[4*l]）。按 cw 的 16-tile
 * 字块组织数据：每块 16 个连续 cw 字 = 64 个元素（字块 l 对 tile t 是
 * cw 字 W0 + 16*l + t，装元素 E + 64*l + 4*t + 0..3）。
 *   pass0: cw 字 [0,384)   24 块；pass1: [384,768) 24 块；
 *   pass2: cw 字 [768,1040) 17 块（每 tile 17 个打包字）。
 * 上传（dpair burst gather）：每块 l 的元素 4i+b 按双 bank 布局存放
 *   b0→bank0 word 2i（兼输出字）、b1→bank1 word 2i、b2→bank0 word2i+1、
 *   b3→bank1 word2i+1；lane l=block：dst_off=2l、src_off=64l，tstep=0、
 *   mod=0，dpair 模式一次 AR 32×64bit =64 字（每拍低/高字写同 tile 双 bank，
 *   2 拍一个 tile），每 pass 只需 1 次 run（nb 条 lane，24/24/17）。
 * 输出：AGU burst scatter（两 tile 合 64-bit beat），lane l 的 shift=16*l、
 *   dst_off=2*l，一次 run 按 tile 对写回 16 个字。
 * 返回 0 成功；-1 中途失败（调用方 flush 后回退 CPU 硬判决）。 */
extern void wl_tslice_signpack_spad(void);
static const uint64_t g_spk_up_lanes[24] = {
    0x0000000000000000ULL,
    0x0002000000000040ULL,
    0x0004000000000080ULL,
    0x00060000000000c0ULL,
    0x0008000000000100ULL,
    0x000a000000000140ULL,
    0x000c000000000180ULL,
    0x000e0000000001c0ULL,
    0x0010000000000200ULL,
    0x0012000000000240ULL,
    0x0014000000000280ULL,
    0x00160000000002c0ULL,
    0x0018000000000300ULL,
    0x001a000000000340ULL,
    0x001c000000000380ULL,
    0x001e0000000003c0ULL,
    0x0020000000000400ULL,
    0x0022000000000440ULL,
    0x0024000000000480ULL,
    0x00260000000004c0ULL,
    0x0028000000000500ULL,
    0x002a000000000540ULL,
    0x002c000000000580ULL,
    0x002e0000000005c0ULL,
};
static const uint64_t g_spk_sc_lanes[24] = {
    0x0000000000000000ULL,
    0x0002001000000000ULL,
    0x0004002000000000ULL,
    0x0006003000000000ULL,
    0x0008004000000000ULL,
    0x000a005000000000ULL,
    0x000c006000000000ULL,
    0x000e007000000000ULL,
    0x0010008000000000ULL,
    0x0012009000000000ULL,
    0x001400a000000000ULL,
    0x001600b000000000ULL,
    0x001800c000000000ULL,
    0x001a00d000000000ULL,
    0x001c00e000000000ULL,
    0x001e00f000000000ULL,
    0x0020010000000000ULL,
    0x0022011000000000ULL,
    0x0024012000000000ULL,
    0x0026013000000000ULL,
    0x0028014000000000ULL,
    0x002a015000000000ULL,
    0x002c016000000000ULL,
    0x002e017000000000ULL,
};
/* signpack 常量池由首次桩调用上传（owner 失效后必传，spad[112..125]）；
 * 第 2/3 个 pass 的微码/常量已常驻，直接 run_row，不再进桩重复检查。 */
static int wl_signpack_cgra(const int32_t *post, uint8_t *cw)
{
    static const uint32_t p_e[3] = { 0u, 1536u, 3072u };
    static const uint32_t p_w[3] = { 0u, 384u, 768u };
    static const uint32_t p_k[3] = { 24u, 24u, 17u };
    const uint32_t post_b = (uint32_t)(uintptr_t)post;
    const uint32_t cw_b = (uint32_t)(uintptr_t)cw;
    const uint32_t err0 = cgracc_stub_err;
    uint32_t pass;
    g_agu_lanes = -1;       /* 下面直接改 TILES/TDST，绕过 shape 缓存 */
    g_agu_bank = 0;         /* 末尾 scatter 把 TDST 写回 dstbase=0 */
    g_small_msg_id = -1;    /* lane 0..31 被本函数覆盖，小层 msg 表缓存失效 */
    g_small_tab_li = -1;
    wl_pe_set_bank(0);      /* 若上一次大层留下了 flip32 模式，先切回全范围 */
    cgracc_spad_invalidate_keep_imem();   /* 强制首次 signpack 桩重传常量 */
    for (pass = 0; pass < 3u; pass++) {
        const uint32_t nb = p_k[pass];
        wl_agu_load(0u, g_spk_up_lanes, nb);
        *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_TILES) =
            ((uint64_t)nb << 32) | 16u;
        *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + WL_G_TDST) = 128u;
        wl_agu_fence();
        wl_agu_run_tm_dp(0, 0x80u, post_b + 4u * p_e[pass], 0u, 0u);
        if (pass == 0)
            wl_tslice_signpack_spad();   /* 首次：装常量+IMEM 并跑 pass0 */
        else if (cgracc_target_run_row(CGRA_TARGET_BASE,
                                       WL_TSLICE_SIGNPACK_ROW,
                                       WL_TSLICE_SIGNPACK_CYCLES))
            cgracc_stub_err++;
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
static int32_t g_msg_cgra[WL_LDPC_CGRA_E] __attribute__((aligned(8)));

static __attribute__((optimize("O3")))
int wl_ldpc_decode_cgra_body(const int32_t *llr, int max_iter,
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
            /* 最后一次迭代的 msg 不会再被读（硬判决只看 post），跳过它的
             * scatter：多迭代时省掉一整轮 15,760 字的 msg 写回（~47k 拍）。
             * max_iter==1 时 iter=0 即最后一次，与原快路径等价。 */
            int skip_msg_out = (iter == max_iter - 1);
#if !WL_LDPC_BIG_FIRST || (WL_LDPC_BIG_COUNT + WL_LDPC_SMALL_COUNT != WL_LDPC_CGRA_MB)
#error "LDPC 层序必须是大层区在前、小层区在后（生成头 wl_ldpc_lanes.h 约束）"
#endif
            /* 层序固定：前 4 层 DEG8/10（大层区），后 38 层 DEG<=6（小层区）。
             * 拆成两段循环：不再每层查表判 deg/维护 ready；小层段前统一预热
             * 一次（i0/ldpc6 的常量与 IMEM，首大层桩已装大层常量/IMEM）。 */
            for (L = 0; L < WL_LDPC_BIG_COUNT; L++) {
#ifdef WL_LDPC_PROFILE
                uint32_t _tL = wl_prof_rd();
#endif
                wl_tiled_layer_big(L, (int)g_layer_deg[L],
                                   (int)g_layer_lbase[L], g_post_cgra,
                                   g_msg_cgra, zero_msg, skip_msg_out,
                                   (L == 0));
#ifdef WL_LDPC_PROFILE
                _t_layers += wl_prof_rd() - _tL;
#endif
            }
            cgracc_spad_invalidate_keep_imem();   /* 桩必传 bank0 常量 */
            if (zero_msg) {
                /* 一次装齐 4 个 iter0 变体的 IMEM（各自 148/95/48/121 拍，
                 * 互不重叠）；常量由各自 _spad 桩上传到 88..123。 */
                wl_tslice_ldpc6_i0_spad();
                wl_tslice_ldpc4_i0_spad();
                wl_tslice_ldpc3_i0_spad();
                wl_tslice_ldpc5_i0_spad();
            } else {
                wl_tslice_ldpc6_spad();
            }
            for (L = WL_LDPC_BIG_COUNT; L < WL_LDPC_CGRA_MB; L++) {
#ifdef WL_LDPC_PROFILE
                uint32_t _tL = wl_prof_rd();
#endif
                wl_tiled_layer(L, (int)g_layer_deg[L],
                               (int)g_layer_lbase[L], g_post_cgra, g_msg_cgra,
                               zero_msg, skip_msg_out);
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
#if defined(WL_CGRA_TILED) && !defined(WL_CGRA_TILED_NO_LDPC) && !defined(WL_LDPC_NO_SIGNPACK)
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

/* ---------------------------------------------------------------- P4.1b
 * BG1/Zc=80 tiled decode（46 行原序，全行阵列）：
 *   - deg<=6 行走小层切片核 / 序列器（g_bg1_small_* 表）；
 *   - deg 7-10 行走大层 8 核链（wl_tiled_layer_big）；
 *   - deg19 行（4 行）走两相位链（wl_bg1_d19_layer）：stats 链 422 行 /
 *     apply 链 475 行，每 chunk 换 IMEM，SPAD 单 bank 数据 0..54 + 共享常量
 *     64..68。CPU 分层 helper 保留作参考/回退（当前 hybrid 不调用）。
 * 行序与 nr_ldpc.py layered_decode 一致，整码字逐 bit 对拍。
 * post/msg 由调用方提供（5440 / 25840 int32）；fence / D$ flush 处理
 * CPU↔AGU 共用 RAM 的一致性。 */
#if defined(WL_CGRA_TILED) && !defined(WL_CGRA_TILED_NO_LDPC)
/* CPU 分层 min-sum 的 deg19 行（4 行）：与阵列 big 链同布局
 *   post[col*80 + (r+sh)%80]（pass1 原地存 x_raw，pass2 写回 x+e），
 *   msg[lbase + ((r>>4)*deg + k)*16 + (r&15)]（跳最后迭代时不写回）。
 * 优化：不另开 v2c[]/pos_k[] 栈数组（x 原地覆盖 post）；zero_msg /
 * skip_msg_out 分支外提；k 循环 4× 展开减少循环开销。 */
/* 每行 80 个位置两两配对（r0=2j, r0+1），两条独立 min-sum 链交错执行，
 * 隐藏 load-use 延迟并减少循环开销；配对不跨 16 元素 chunk（chunk 16 偶）。 */
static __attribute__((unused)) void wl_bg1_cpu_layer(const wl_bg1_layer_t *L, int32_t *post,
                             int32_t *msg, int zero_msg, int skip_msg_out)
{
    const int deg = (int)L->deg;
    const int lbase = (int)L->lbase;
    const uint8_t *colp = L->col;
    const uint16_t *shp = L->sh;
    int32_t cbase[WL_BG1_MAXD], clim[WL_BG1_MAXD];
    int j, k;

    for (k = 0; k < deg; k++) {
        int base = (int)colp[k] * WL_BG1_TILED_ZC;
        cbase[k] = base + (int)shp[k];
        clim[k] = base + WL_BG1_TILED_ZC;
    }
    for (j = 0; j < WL_BG1_TILED_ZC / 2; j++) {
        const int r0 = j * 2, r1 = r0 + 1;
        const int mrow = lbase + ((r0 >> 4) * deg) * 16 + (r0 & 15);
        int32_t *mp = msg + mrow;
        int32_t m1a = 0x7fffffff, m2a = 0x7fffffff, m1b = 0x7fffffff, m2b = 0x7fffffff;
        int ia = -1, ib = -1, sma = 0, smb = 0;
        if (zero_msg) {
#pragma GCC unroll 4
            for (k = 0; k < deg; k++) {
                int idx0 = cbase[k] + r0, idx1 = cbase[k] + r1;
                int32_t x0, x1, a0, a1;
                if (idx0 >= clim[k]) idx0 -= WL_BG1_TILED_ZC;
                if (idx1 >= clim[k]) idx1 -= WL_BG1_TILED_ZC;
                x0 = post[idx0];
                x1 = post[idx1];
                if (x0 > 32000) x0 = 32000;
                if (x0 < -32000) x0 = -32000;
                if (x1 > 32000) x1 = 32000;
                if (x1 < -32000) x1 = -32000;
                post[idx0] = x0;
                post[idx1] = x1;
                sma ^= x0 >> 31;
                smb ^= x1 >> 31;
                a0 = x0 < 0 ? -x0 : x0;
                a1 = x1 < 0 ? -x1 : x1;
                if (a0 < m1a) { m2a = m1a; m1a = a0; ia = k; }
                else if (a0 < m2a) { m2a = a0; }
                if (a1 < m1b) { m2b = m1b; m1b = a1; ib = k; }
                else if (a1 < m2b) { m2b = a1; }
            }
        } else {
#pragma GCC unroll 4
            for (k = 0; k < deg; k++) {
                int idx0 = cbase[k] + r0, idx1 = cbase[k] + r1;
                int32_t x0, x1, a0, a1;
                if (idx0 >= clim[k]) idx0 -= WL_BG1_TILED_ZC;
                if (idx1 >= clim[k]) idx1 -= WL_BG1_TILED_ZC;
                x0 = post[idx0] - mp[k * 16];
                x1 = post[idx1] - mp[k * 16 + 1];
                if (x0 > 32000) x0 = 32000;
                if (x0 < -32000) x0 = -32000;
                if (x1 > 32000) x1 = 32000;
                if (x1 < -32000) x1 = -32000;
                post[idx0] = x0;
                post[idx1] = x1;
                sma ^= x0 >> 31;
                smb ^= x1 >> 31;
                a0 = x0 < 0 ? -x0 : x0;
                a1 = x1 < 0 ? -x1 : x1;
                if (a0 < m1a) { m2a = m1a; m1a = a0; ia = k; }
                else if (a0 < m2a) { m2a = a0; }
                if (a1 < m1b) { m2b = m1b; m1b = a1; ib = k; }
                else if (a1 < m2b) { m2b = a1; }
            }
        }
        if (skip_msg_out) {
#pragma GCC unroll 4
            for (k = 0; k < deg; k++) {
                int idx0 = cbase[k] + r0, idx1 = cbase[k] + r1;
                int32_t x0, x1, mag0, mag1, e0, e1, mask0, mask1;
                if (idx0 >= clim[k]) idx0 -= WL_BG1_TILED_ZC;
                if (idx1 >= clim[k]) idx1 -= WL_BG1_TILED_ZC;
                x0 = post[idx0];
                x1 = post[idx1];
                mag0 = (k == ia) ? m2a : m1a;
                mag1 = (k == ib) ? m2b : m1b;
                mag0 -= (mag0 + 3) >> 2;
                mag1 -= (mag1 + 3) >> 2;
                mask0 = sma ^ (x0 >> 31);
                mask1 = smb ^ (x1 >> 31);
                e0 = (mag0 ^ mask0) - mask0;
                e1 = (mag1 ^ mask1) - mask1;
                post[idx0] = x0 + e0;
                post[idx1] = x1 + e1;
            }
        } else {
#pragma GCC unroll 4
            for (k = 0; k < deg; k++) {
                int idx0 = cbase[k] + r0, idx1 = cbase[k] + r1;
                int32_t x0, x1, mag0, mag1, e0, e1, mask0, mask1;
                if (idx0 >= clim[k]) idx0 -= WL_BG1_TILED_ZC;
                if (idx1 >= clim[k]) idx1 -= WL_BG1_TILED_ZC;
                x0 = post[idx0];
                x1 = post[idx1];
                mag0 = (k == ia) ? m2a : m1a;
                mag1 = (k == ib) ? m2b : m1b;
                mag0 -= (mag0 + 3) >> 2;
                mag1 -= (mag1 + 3) >> 2;
                mask0 = sma ^ (x0 >> 31);
                mask1 = smb ^ (x1 >> 31);
                e0 = (mag0 ^ mask0) - mask0;
                e1 = (mag1 ^ mask1) - mask1;
                post[idx0] = x0 + e0;
                post[idx1] = x1 + e1;
                mp[k * 16] = e0;
                mp[k * 16 + 1] = e1;
            }
        }
    }
}

/* 把 post 的符号位打包成每列 80-bit（bits[2*c]=位 0..63，bits[2*c+1]=位 64..79），
 * 供 80-bit 旋转异或的子集伴随式检查使用（316 条边仅 316 次旋转，替代
 * 46×80×deg 的逐位循环）。 */
static void wl_bg1_pack_post(const int32_t *post, uint64_t *bits)
{
    int c;
    for (c = 0; c < WL_BG1_CGRA_COLS; c++) {
        const int32_t *p = post + c * WL_BG1_TILED_ZC;
        uint64_t lo = 0, hi = 0;
        int j;
#pragma GCC unroll 8
        for (j = 0; j < 8; j++) {
            const int32_t *q = p + j * 8;
            uint64_t b = ((uint64_t)((uint32_t)q[0] >> 31))
                       | ((uint64_t)((uint32_t)q[1] >> 31) << 1)
                       | ((uint64_t)((uint32_t)q[2] >> 31) << 2)
                       | ((uint64_t)((uint32_t)q[3] >> 31) << 3)
                       | ((uint64_t)((uint32_t)q[4] >> 31) << 4)
                       | ((uint64_t)((uint32_t)q[5] >> 31) << 5)
                       | ((uint64_t)((uint32_t)q[6] >> 31) << 6)
                       | ((uint64_t)((uint32_t)q[7] >> 31) << 7);
            lo |= b << (j * 8);
        }
        for (j = 0; j < 2; j++) {
            const int32_t *q = p + 64 + j * 8;
            uint64_t b = ((uint64_t)((uint32_t)q[0] >> 31))
                       | ((uint64_t)((uint32_t)q[1] >> 31) << 1)
                       | ((uint64_t)((uint32_t)q[2] >> 31) << 2)
                       | ((uint64_t)((uint32_t)q[3] >> 31) << 3)
                       | ((uint64_t)((uint32_t)q[4] >> 31) << 4)
                       | ((uint64_t)((uint32_t)q[5] >> 31) << 5)
                       | ((uint64_t)((uint32_t)q[6] >> 31) << 6)
                       | ((uint64_t)((uint32_t)q[7] >> 31) << 7);
            hi |= b << (j * 8);
        }
        bits[2 * c] = lo;
        bits[2 * c + 1] = hi;
    }
}

/* 80-bit 循环右移 s（s=0..79）：(lo,hi) 返回 80-bit 值。 */
static inline void wl_rot80_r(uint64_t lo, uint64_t hi, int s,
                              uint64_t *rlo, uint64_t *rhi)
{
    uint64_t a_lo, a_hi, b_lo = 0, b_hi = 0, klo, khi;
    int t;
    if (s == 0) { *rlo = lo; *rhi = hi & 0xFFFFULL; return; }
    if (s < 64) {
        a_lo = (lo >> s) | (hi << (64 - s));
        a_hi = (hi >> s) & 0xFFFFULL;
    } else {
        a_lo = (hi >> (s - 64)) & 0xFFFFULL;
        a_hi = 0;
    }
    t = 80 - s;
    if (s <= 64) {
        klo = (s == 64) ? lo : (lo & ((1ULL << s) - 1ULL));
        khi = 0;
    } else {
        klo = lo;
        khi = hi & ((1ULL << (s - 64)) - 1ULL);
    }
    if (t < 64) {
        b_lo = klo << t;
        b_hi = ((khi << t) | (klo >> (64 - t))) & 0xFFFFULL;
    } else {
        b_hi = ((klo << (t - 64)) | (khi << (t - 64))) & 0xFFFFULL;
    }
    *rlo = a_lo | b_lo;
    *rhi = (a_hi | b_hi) & 0xFFFFULL;
}

/* 打包位上的子集伴随式：每行把各边列向量循环右移 sh 后异或，全零即通过。 */
static int wl_bg1_tiled_syndrome_bits(const uint64_t *bits)
{
    int r, k;
    for (r = 0; r < WL_BG1_TILED_ROWS; r++) {
        const wl_bg1_layer_t *L = &wl_bg1_tiled_layers[r];
        const int rd = (int)L->real_deg;
        uint64_t plo = 0, phi = 0;
        for (k = 0; k < rd; k++) {
            int col = (int)L->col[k];
            uint64_t tlo, thi;
            wl_rot80_r(bits[2 * col], bits[2 * col + 1], (int)L->sh[k],
                       &tlo, &thi);
            plo ^= tlo;
            phi ^= thi;
        }
        if ((plo | phi) != 0ULL) return 0;
    }
    return 1;
}

/* post 符号位 → cw 字节（每元素 0/1 字节），4 元素一次 32-bit 存。 */
static void wl_bg1_fill_cw(const int32_t *post, uint8_t *cw)
{
    int i;
    for (i = 0; i < WL_BG1_CGRA_N; i += 4) {
        uint32_t w = ((uint32_t)post[i] >> 31)
                   | ((((uint32_t)post[i + 1] >> 31)) << 8)
                   | ((((uint32_t)post[i + 2] >> 31)) << 16)
                   | ((((uint32_t)post[i + 3] >> 31)) << 24);
        __builtin_memcpy(cw + i, &w, 4);
    }
}

/* ---- P4.1b：deg19 行两相位阵列路径（stats 链 / apply 链，双 bank 批处理）----
 * 数据逻辑 0..54：块 i 基址 11*i（x0..3, msg/a/m0..3, stats0..2）；全局
 * stats 由 mg 链归到 data[8..10]。pe_bank_flip=p（packed start, flip32=0）
 * 时数据落物理 bank p words0..54；共享常量逻辑 119..123 落 bank(1-p)
 * words55..59（hostgen 在 bank0/bank1 的 w55..59 各上传一份相同副本）。
 * 一个 batch 将两个 chunk 分别放在 bank0/bank1：stats/apply 链每批只装
 * 一次 IMEM 并用 packed start 连续跑两个 chunk；kernel 跑 bank p 时 AGU
 * 在另一 bank gather/scatter，DMA 装载与 CPU 建表/本地准备重叠。 */
extern void wl_tslice_d19_consts(void);
extern void wl_tslice_d19st_spad(void);
extern void wl_tslice_d19ap_spad(void);
extern void wl_tslice_d19st_load(void);
extern void wl_tslice_d19st_load_async(void);
extern void wl_tslice_d19st_load_wait(void);
extern void wl_tslice_d19ap_load(void);
extern void wl_tslice_d19ap_load_async(void);
extern void wl_tslice_d19ap_load_wait(void);

/* msg 表与 chunk 无关：非零 msg gather/scatter 共用 20 条静态 lane；
 * iter0 的零 msg 用全 const lane（burst 下 B_AR 直接 16-tile 广播，不读 RAM）。 */
static const uint64_t s_d19_msg_tab[20] __attribute__((aligned(8))) = {
    0x0004000000000000ULL, 0x0005000000000010ULL,
    0x0006000000000020ULL, 0x0007000000000030ULL,
    0x000f000000000040ULL, 0x0010000000000050ULL,
    0x0011000000000060ULL, 0x0012000000000070ULL,
    0x001a000000000080ULL, 0x001b000000000090ULL,
    0x001c0000000000a0ULL, 0x001d0000000000b0ULL,
    0x00250000000000c0ULL, 0x00260000000000d0ULL,
    0x00270000000000e0ULL, 0x00280000000000f0ULL,
    0x0030000000000100ULL, 0x0031000000000110ULL,
    0x0032000000000120ULL, 0x0033000000000130ULL
};
static const uint64_t s_d19_zero_tab[20] __attribute__((aligned(8))) = {
    0x0004000080000000ULL, 0x0005000080000000ULL,
    0x0006000080000000ULL, 0x0007000080000000ULL,
    0x000f000080000000ULL, 0x0010000080000000ULL,
    0x0011000080000000ULL, 0x0012000080000000ULL,
    0x001a000080000000ULL, 0x001b000080000000ULL,
    0x001c000080000000ULL, 0x001d000080000000ULL,
    0x0025000080000000ULL, 0x0026000080000000ULL,
    0x0027000080000000ULL, 0x0028000080000000ULL,
    0x0030000080000000ULL, 0x0031000080000000ULL,
    0x0032000080000000ULL, 0x0033000080000000ULL
};

static inline WL_AI uint64_t wl_d19_lane(int src_off, int dst_off, int shift,
                                        int cval, int is_const)
{
    return ((uint64_t)(src_off & 0xFFFF))
         | ((uint64_t)(cval & 0x7FFF) << 16)
         | (is_const ? (1ULL << 31) : 0ULL)
         | ((uint64_t)(shift & 0xFFFF) << 32)
         | ((uint64_t)(dst_off & 0xFFFF) << 48);
}

#define WL_BG1_D19_PROF 0
#ifdef WL_BG1_D19_PROF
uint32_t g_d19_prof[16];
static inline uint32_t wl_prof_cyc(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}
#define WL_D19_PROF_T0(v) uint32_t v = wl_prof_cyc()
#define WL_D19_PROF_ADD(i, v) (g_d19_prof[(i)] += wl_prof_cyc() - (v))
#define WL_D19_PROF_INC(i, v) (g_d19_prof[(i)] += (v))
#else
static inline uint32_t wl_prof_cyc(void) { return 0u; }
#define WL_D19_PROF_T0(v) uint32_t v __attribute__((unused)) = 0u
#define WL_D19_PROF_ADD(i, v) ((void)0)
#define WL_D19_PROF_INC(i, v) ((void)0)
#endif

/* 按层建一次 19 条 base post 表（shift 取 L->sh[k]），每 chunk 只改 shift：
 * cbase 为 c*16，单次减法即可（sh<80,cbase<=64 → <144）；原实现每 chunk
 * 重算 19 条且含 %80（CVA6 无硬件除法，代价高）。 */
static inline WL_AI void wl_d19_build_base(const wl_bg1_layer_t *L,
                                           uint64_t *base)
{
    int k;
    for (k = 0; k < 19; k++) {
        int blk = k >> 2, slot = k & 3;
        base[k] = wl_d19_lane((int)L->col[k] * WL_BG1_TILED_ZC,
                              11 * blk + slot, (int)L->sh[k], 0, 0);
    }
    base[19] = wl_d19_lane(0, 11 * 4 + 3, 0, 32000, 1);
}

static inline WL_AI void wl_d19_make_ptab(const uint64_t *base, int cbase,
                                          uint64_t *ptab)
{
    int k;
    for (k = 0; k < 19; k++) {
        uint32_t sh = (uint32_t)((int)((base[k] >> 32) & 0xFFFFu) + cbase);
        if (sh >= WL_BG1_TILED_ZC)
            sh -= WL_BG1_TILED_ZC;
        ptab[k] = (base[k] & ~(0xFFFFULL << 32)) | ((uint64_t)sh << 32);
    }
    ptab[19] = base[19];
}

/* 一个 chunk 的 post+msg gather 到 bank：post 20 lane + msg 20 lane（会
 * 覆盖 lane0..19，故每 chunk 都重新装表）。 */
static inline WL_AI void wl_d19_gather_one(const uint64_t *ptab,
                                           uint32_t post_b, uint32_t msg_src,
                                           int zero_msg, uint32_t bank)
{
    wl_agu_set_bank(bank);
    wl_agu_shape(20u);
    wl_agu_load(0u, ptab, 20u);
    wl_agu_fence();
    wl_agu_run_tm(0, 0u | 0x80u, post_b, 1u, WL_BG1_TILED_ZC);
    if (zero_msg) {
        wl_agu_load(0u, s_d19_zero_tab, 20u);
        wl_agu_fence();
        wl_agu_run_tm(0, 0u | 0x80u, 0u, 1u, 0u);
    } else {
        wl_agu_load(0u, s_d19_msg_tab, 20u);
        wl_agu_fence();
        wl_agu_run_tm(0, 0u | 0x80u, msg_src, 1u, 0u);
    }
}

/* scatter 分步：post 表可提前装（kernel 运行期间只写 AGU 配置，不启动），
 * scatter post/msg 再逐个 run。 */
static inline WL_AI void wl_d19_load_ptab_sc(const uint64_t *ptab,
                                             uint32_t bank)
{
    wl_agu_set_bank(bank);
    wl_agu_shape(19u);
    wl_agu_load(0u, ptab, 19u);
    wl_agu_fence();
}

static inline WL_AI void wl_d19_sc_post(uint32_t post_b, uint32_t bank)
{
    wl_agu_set_bank(bank);
    wl_agu_run_tm(1, 0u | 0x80u, post_b, 1u, WL_BG1_TILED_ZC);
}

static inline WL_AI void wl_d19_sc_msg(uint32_t msg_src, uint32_t bank)
{
    wl_agu_set_bank(bank);
    wl_agu_load(0u, s_d19_msg_tab, 19u);
    wl_agu_fence();
    wl_agu_run_tm(1, 0u | 0x80u, msg_src, 1u, 0u);
}

static void wl_bg1_d19_layer(const wl_bg1_layer_t *L, int32_t *post,
                             int32_t *msg, int zero_msg, int skip_msg_out)
{
    const int deg = 19;
    const int lbase = (int)L->lbase;
    const uint32_t post_b = (uint32_t)(uintptr_t)post;
    const uint32_t msg_b = (uint32_t)(uintptr_t)msg;
    uint64_t base[20];
    uint64_t ptabs[5][20];
    int c, bi;
    uint32_t t0;

    WL_D19_PROF_T0(t_all0);
    WL_D19_PROF_INC(15, 5);

    wl_agu_set_bank(0);
    g_small_msg_id = -1;
    g_small_tab_li = -1;
    g_small_tab_buf = 0;
    g_pe_bank = -1;         /* 下面用 packed start 显式切 bank/flip32 */

    /* 首批 stats 链异步 DMA 装载；同时 CPU 本地建 base + 5 个 chunk 表
     * （纯本地运算，不触 CGRA MMIO）。 */
    t0 = wl_prof_cyc();
    wl_tslice_d19st_load_async();
    wl_d19_build_base(L, base);
    for (c = 0; c < 5; c++)
        wl_d19_make_ptab(base, c * 16, ptabs[c]);
    wl_tslice_d19st_load_wait();
    WL_D19_PROF_ADD(0, t0);

    for (bi = 0; bi < 3; bi++) {
        const int ca = bi * 2;
        const int cb = ca + 1;
        const int pair = (cb < 5);
        uint32_t ma = msg_b + 4u * (uint32_t)(lbase + ca * deg * 16);
        uint32_t mb = msg_b + 4u * (uint32_t)(lbase + cb * deg * 16);

        if (bi > 0) {
            t0 = wl_prof_cyc();
            wl_tslice_d19st_load_async();
            wl_tslice_d19st_load_wait();
            WL_D19_PROF_ADD(0, t0);
        }

        if (pair) {
            /* gather a → bank0 */
            t0 = wl_prof_cyc();
            wl_d19_gather_one(ptabs[ca], post_b, ma, zero_msg, 0u);
            WL_D19_PROF_ADD(1, t0);

            /* stats a 跑 bank0；期间 AGU 把 b gather 进 bank1 */
            t0 = wl_prof_cyc();
            wl_row_start(0u, 431u, 0u, 0u);
            WL_D19_PROF_T0(t_g);
            wl_d19_gather_one(ptabs[cb], post_b, mb, zero_msg, 1u);
            WL_D19_PROF_ADD(1, t_g);
            wl_row_wait();
            WL_D19_PROF_ADD(2, t0);

            /* stats b 跑 bank1：链已常驻，直接再启动 */
            t0 = wl_prof_cyc();
            wl_row_start(0u, 431u, 1u, 0u);
            wl_row_wait();
            WL_D19_PROF_ADD(2, t0);

            /* apply 链异步装载 */
            t0 = wl_prof_cyc();
            wl_tslice_d19ap_load_async();
            wl_tslice_d19ap_load_wait();
            WL_D19_PROF_ADD(3, t0);

            /* apply a 跑 bank0；期间预装 scatter a 的 post 表 */
            t0 = wl_prof_cyc();
            wl_row_start(0u, 480u, 0u, 0u);
            wl_d19_load_ptab_sc(ptabs[ca], 0u);
            wl_row_wait();
            WL_D19_PROF_ADD(4, t0);

            /* apply b 跑 bank1；期间 scatter a 从 bank0 卸出 */
            t0 = wl_prof_cyc();
            wl_row_start(0u, 480u, 1u, 0u);
            WL_D19_PROF_T0(t_sc);
            wl_d19_sc_post(post_b, 0u);
            WL_D19_PROF_ADD(5, t_sc);
            if (!skip_msg_out) {
                WL_D19_PROF_T0(t_sm);
                wl_d19_sc_msg(ma, 0u);
                WL_D19_PROF_ADD(6, t_sm);
            }
            wl_row_wait();
            WL_D19_PROF_ADD(4, t0);

            /* scatter b 从 bank1 卸出 */
            t0 = wl_prof_cyc();
            wl_d19_load_ptab_sc(ptabs[cb], 1u);
            wl_d19_sc_post(post_b, 1u);
            WL_D19_PROF_ADD(5, t0);
            if (!skip_msg_out) {
                t0 = wl_prof_cyc();
                wl_d19_sc_msg(mb, 1u);
                WL_D19_PROF_ADD(6, t0);
            }
        } else {
            /* 单 chunk c4（bank0） */
            t0 = wl_prof_cyc();
            wl_d19_gather_one(ptabs[ca], post_b, ma, zero_msg, 0u);
            WL_D19_PROF_ADD(1, t0);

            /* stats 跑 bank0；期间预装 scatter post 表 */
            t0 = wl_prof_cyc();
            wl_row_start(0u, 431u, 0u, 0u);
            wl_d19_load_ptab_sc(ptabs[ca], 0u);
            wl_row_wait();
            WL_D19_PROF_ADD(2, t0);

            t0 = wl_prof_cyc();
            wl_tslice_d19ap_load_async();
            wl_tslice_d19ap_load_wait();
            WL_D19_PROF_ADD(3, t0);

            t0 = wl_prof_cyc();
            wl_row_start(0u, 480u, 0u, 0u);
            wl_row_wait();
            WL_D19_PROF_ADD(4, t0);

            t0 = wl_prof_cyc();
            wl_d19_sc_post(post_b, 0u);
            WL_D19_PROF_ADD(5, t0);
            if (!skip_msg_out) {
                t0 = wl_prof_cyc();
                wl_d19_sc_msg(ma, 0u);
                WL_D19_PROF_ADD(6, t0);
            }
        }
    }
    g_pe_bank = -1;
    WL_D19_PROF_ADD(10, t_all0);
}

static void wl_bg1_small_preheat(int zero_msg)
{
    cgracc_spad_invalidate_keep_imem();
    if (zero_msg) {
        wl_tslice_ldpc6_i0_spad();
        wl_tslice_ldpc4_i0_spad();
        wl_tslice_ldpc3_i0_spad();
        wl_tslice_ldpc5_i0_spad();
    } else {
        wl_tslice_ldpc6_spad();
    }
    g_small_msg_id = -1;
    g_small_tab_li = -1;
    g_small_tab_buf = 0;
}

int wl_ldpc_bg1_decode_tiled_hybrid(const int32_t *llr, int max_iter,
                                    int32_t *post, int32_t *msg, uint8_t *cw)
{
    int iter, i, li;
    const uint8_t *sd = g_deg_tab;
    const uint64_t (*sp)[6] = g_spost_tab;
    const uint64_t (*sm)[6] = g_smsg_tab;
    const uint64_t (*bp)[10] = g_bpost_tab;
    const uint64_t (*bm)[10] = g_bmsg_tab;
    const uint64_t (*bz)[10] = g_bmsgz_tab;
    int sc = g_small_layer_count;
    int ret = max_iter;

    if (!llr || !post || !msg || !cw || max_iter < 1)
        return -1;
    for (i = 0; i < WL_BG1_CGRA_N; i++) post[i] = llr[i];
    rt_dcache_flush();

    g_pe_bank = -1;
    wl_pe_set_bank(0);
    g_agu_bank = 0;
    g_agu_lanes = -1;
    g_small_msg_id = -1;
    g_small_tab_li = -1;
    g_small_tab_buf = 0;
    g_seq_prog_ready = 0;

    g_deg_tab = g_bg1_layer_deg;
    g_lbase_tab = g_bg1_layer_lbase;
    g_spost_tab = g_bg1_small_post0;
    g_smsg_tab = g_bg1_small_msg;
    g_bpost_tab = g_bg1_big_post0;
    g_bmsg_tab = g_bg1_big_msg;
    g_bmsgz_tab = g_bg1_big_msgz;
    g_small_layer_count = WL_BG1_CGRA_MB;

    for (iter = 0; iter < max_iter; iter++) {
        const int zero_msg = (iter == 0);
        const int skip_msg_out = (iter == max_iter - 1);
        int dirty_hw = 0, dirty_cpu = 0;
        int small_ready = 0;

        /* deg19 批（rows 0..3）开始前上传常量 64..79 并清标准核 const 缓存 */
        wl_tslice_d19_consts();

        for (li = 0; li < WL_BG1_CGRA_MB; li++) {
            const wl_bg1_layer_t *L = &wl_bg1_tiled_layers[li];
            if (L->deg <= 6) {
                if (dirty_cpu) {
                    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
                    dirty_cpu = 0;
                }
                if (!small_ready) {
                    wl_bg1_small_preheat(zero_msg);
                    small_ready = 1;
                }
                wl_tiled_layer(li, (int)L->deg, (int)L->lbase,
                               post, msg, zero_msg, skip_msg_out);
                dirty_hw = 1;
            } else if (L->deg <= 10) {
                if (dirty_cpu) {
                    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
                    dirty_cpu = 0;
                }
                wl_tiled_layer_big(li, (int)L->deg, (int)L->lbase,
                                   post, msg, zero_msg, skip_msg_out, 1);
                small_ready = 0;
                dirty_hw = 1;
            } else {
                if (dirty_hw) {
                    rt_dcache_flush();
                    dirty_hw = 0;
                }
                wl_bg1_d19_layer(L, post, msg, zero_msg, skip_msg_out);
                dirty_hw = 1;
            }
        }
        if (dirty_hw) rt_dcache_flush();

        if (iter + 1 < max_iter) {
            uint64_t bits[2 * WL_BG1_CGRA_COLS];
            wl_bg1_pack_post(post, bits);
            if (wl_bg1_tiled_syndrome_bits(bits)) {
                ret = iter + 1;
                break;
            }
        }
    }
    wl_bg1_fill_cw(post, cw);

    g_deg_tab = sd;
    g_spost_tab = sp;
    g_smsg_tab = sm;
    g_bpost_tab = bp;
    g_bmsg_tab = bm;
    g_bmsgz_tab = bz;
    g_small_layer_count = sc;
    g_small_msg_id = -1;
    g_small_tab_li = -1;
    return ret;
}
#endif

#undef WL_LDPC_CALL_ALL_LAYERS