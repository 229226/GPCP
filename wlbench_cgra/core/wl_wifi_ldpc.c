/* wl_wifi_ldpc —— IEEE 802.11-2020 N648_R12（Z=27、BG 12x24、rate 1/2）
 * 归一化 min-sum 分层译码叶核（金标准宏版，后续 tiled 驱动的差分基线）。
 *
 * 结构与 LTE BG2/Zc=80 的 wl_ldpc_cgra.c 宏版一一对应：
 *   - 每校验行块 = 一层，12 层顺序更新（layered 调度）；
 *   - 层内 r=0..26 逐行，度数由编译期表固化为字面量；
 *   - msg[2376] 布局：层区间按行序拼接，层内下标 = LBASE + r*DEG + k；
 *   - 归一化因子 3/4 用整数 (a*3)/4（截断），与 wl_ldpc.c flooding/layered
 *     参考实现的 (a*3)/4 完全一致（不走 Q16 乘法，消除 scale 语义分歧）；
 *   - x=post-msg 钳 ±32000；post 值域与 LTE 相同（LLR 由调用方钳好）。
 *
 * 校验/硬判决/puncture 与 WiFi 标准对齐：
 *   - N=648、K=324；WiFi 无 LTE 的 2*Zc 打孔（puncture 只在 rate>1/2 时按
 *     标准表打，rate 1/2 不打），LLR 直接给 648 个；
 *   - 伴随式按 wifi_ldpc_base 移位表逐校验行异或。
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_compat.h"
#include "wl_wifi_ldpc.h"
#include "wifi_ldpc_648_r12.h"

#define WW_ZC 27
#define WW_MB 12
#define WW_NB 24
#define WW_N  648
#define WW_E  2376

WL_STATIC_ASSERT(WW_MB == WIFI_LDPC_MB, "WiFi 基图行数不一致");
WL_STATIC_ASSERT(WW_ZC == WIFI_LDPC_Z, "WiFi 提升因子不一致");

#define WW_CLIP(v) \
    ((v) > 32000 ? 32000 : ((v) < -32000 ? -32000 : (v)))

/* ---------------------------------------------------------------- 叶核宏
 * 与 wl_ldpc_cgra.c 的 WL_PASS1/WL_PASS2 相同的算子序列，仅两处不同：
 *   1. 归一化用 (a*3)/4 整数截断，不用 wl_q16_mul(a, 49152)；
 *      等价性：a>=0 时 wl_q16_mul(a,49152) = (a*49152)>>16 = floor(3a/4)，
 *      (a*3)/4 对非负 a 同为 floor(3a/4)，两者逐位一致。
 *   2. 循环上界 WW_ZC=27。 */
#define WW_PASS1(col, sh, k)                                                  \
    do {                                                                      \
        int32_t x_ = post[(col) * WW_ZC + (((r) + (sh)) % WW_ZC)] -           \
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

#define WW_PASS2(col, sh, k)                                                  \
    do {                                                                      \
        int32_t a_ = ((k) == idx1) ? min2 : min1;                             \
        int32_t sg_ = (v2c[k] < 0) ? -1 : 1;                                  \
        int32_t m_ = (sign * sg_) * ((a_ * 3) / 4);                           \
        int var_ = (col) * WW_ZC + (((r) + (sh)) % WW_ZC);                    \
        int32_t p_ = post[var_] + m_ - msg[(WL_LBASE) + (r) * (WL_LDEG) + (k)];\
        /* Z=27 短码每列最多 12 条边，layered 更新下 post 无界增长会把后验        \
         * 推到很大；钳到 ±32000 保证不溢出且与 msg 值域一致。LTE 宏版不钳      \
         * 是因为 Zc=80 长码列度数低 + LLR 值域窄，实测不饱和。 */               \
        if (p_ > 32000) p_ = 32000;                                           \
        if (p_ < -32000) p_ = -32000;                                         \
        post[var_] = p_;                                                      \
        msg[(WL_LBASE) + (r) * (WL_LDEG) + (k)] = m_;                         \
    } while (0);

#define WW_DEFINE_LAYER(L)                                                    \
    void wl_wifi_layer_##L(int32_t *post, int32_t *msg)                       \
    {                                                                         \
        int r;                                                                \
        for (r = 0; r < WW_ZC; r++) {                                         \
            int32_t v2c[WL_LDEG];                                             \
            int32_t min1 = 0x7fffffff, min2 = 0x7fffffff;                     \
            int idx1 = -1, sign = 1;                                          \
            WL_LEDGES(WW_PASS1)                                               \
            WL_LEDGES(WW_PASS2)                                               \
        }                                                                     \
    }

/* ---------------------------------------------------------------- 12 层 */
#define WL_LDEG 7
#define WL_LBASE 0
#define WL_LEDGES(X) X(0,0,0) X(4,0,1) X(5,0,2) X(8,0,3) X(11,0,4) X(12,1,5) X(13,0,6)
WW_DEFINE_LAYER(0)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 8
#define WL_LBASE 189
#define WL_LEDGES(X) X(0,22,0) X(1,0,1) X(4,17,2) X(6,0,3) X(7,0,4) X(8,12,5) X(13,0,6) X(14,0,7)
WW_DEFINE_LAYER(1)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 7
#define WL_LBASE 405
#define WL_LEDGES(X) X(0,6,0) X(2,0,1) X(4,10,2) X(8,24,3) X(10,0,4) X(14,0,5) X(15,0,6)
WW_DEFINE_LAYER(2)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 7
#define WL_LBASE 594
#define WL_LEDGES(X) X(0,2,0) X(3,0,1) X(4,20,2) X(8,25,3) X(9,0,4) X(15,0,5) X(16,0,6)
WW_DEFINE_LAYER(3)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 7
#define WL_LBASE 783
#define WL_LEDGES(X) X(0,23,0) X(4,3,1) X(8,0,2) X(10,9,3) X(11,11,4) X(16,0,5) X(17,0,6)
WW_DEFINE_LAYER(4)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 8
#define WL_LBASE 972
#define WL_LEDGES(X) X(0,24,0) X(2,23,1) X(3,1,2) X(4,17,3) X(6,3,4) X(8,10,5) X(17,0,6) X(18,0,7)
WW_DEFINE_LAYER(5)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 7
#define WL_LBASE 1188
#define WL_LEDGES(X) X(0,25,0) X(4,8,1) X(8,7,2) X(9,18,3) X(12,0,4) X(18,0,5) X(19,0,6)
WW_DEFINE_LAYER(6)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 7
#define WL_LBASE 1377
#define WL_LEDGES(X) X(0,13,0) X(1,24,1) X(4,0,2) X(6,8,3) X(8,6,4) X(19,0,5) X(20,0,6)
WW_DEFINE_LAYER(7)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 8
#define WL_LBASE 1566
#define WL_LEDGES(X) X(0,7,0) X(1,20,1) X(3,16,2) X(4,22,3) X(5,10,4) X(8,23,5) X(20,0,6) X(21,0,7)
WW_DEFINE_LAYER(8)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 7
#define WL_LBASE 1782
#define WL_LEDGES(X) X(0,11,0) X(4,19,1) X(8,13,2) X(10,3,3) X(11,17,4) X(21,0,5) X(22,0,6)
WW_DEFINE_LAYER(9)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 8
#define WL_LBASE 1971
#define WL_LEDGES(X) X(0,25,0) X(2,8,1) X(4,23,2) X(5,18,3) X(7,14,4) X(8,9,5) X(22,0,6) X(23,0,7)
WW_DEFINE_LAYER(10)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
#define WL_LDEG 7
#define WL_LBASE 2187
#define WL_LEDGES(X) X(0,3,0) X(4,16,1) X(7,2,2) X(8,25,3) X(9,5,4) X(12,1,5) X(23,0,6)
WW_DEFINE_LAYER(11)
#undef WL_LEDGES
#undef WL_LBASE
#undef WL_LDEG
/* total msg words: 2376 (expect 2376) */

/* 层函数表（tiled 驱动差分与解码主循环共用同一顺序）。 */
void (*const wl_wifi_layers[WW_MB])(int32_t *post, int32_t *msg) = {
    wl_wifi_layer_0,  wl_wifi_layer_1,  wl_wifi_layer_2,  wl_wifi_layer_3,
    wl_wifi_layer_4,  wl_wifi_layer_5,  wl_wifi_layer_6,  wl_wifi_layer_7,
    wl_wifi_layer_8,  wl_wifi_layer_9,  wl_wifi_layer_10, wl_wifi_layer_11,
};

/* 伴随式检查（收敛判定每次迭代都会调用，成本敏感）。
 *
 * 两级结构：
 *   1) 快失败预检：层 0 前 2 行按逐行公式查（紧凑边表 deg/col/sh，无分支
 *      扫描；未收敛硬判决多数在此返回，~几百拍）；
 *   2) 位打包全检：每个列块的 27 位打进一个 uint32（bit r = cw[c*27+r]），
 *      每层 27 个校验位一次算完 —— 各边移位块循环右移后异或：
 *        acc 的 bit r = XOR_k cw[col_k*27 + (r + sh_k) mod 27]
 *      87 次移位/异或替代 2365 次逐位异或（全通过 53,030 → ~2-3k 拍）。
 * 打包块还可由硬判决循环融合生成（wl_wifi_syndrome_ok_blk，省掉 648 次
 * 位循环）。 */
static inline uint32_t ww_syn_mask(void)
{
    return (1u << WW_ZC) - 1u;
}

static int ww_syn_blocks(const uint32_t *blk)
{
    const uint32_t mask = ww_syn_mask();
    int rb, k;

    for (rb = 0; rb < WW_MB; rb++) {
        int deg = wifi_ldpc_base_deg[rb];
        const uint8_t *col = wifi_ldpc_base_col[rb];
        const uint8_t *sh = wifi_ldpc_base_sh[rb];
        uint32_t acc = 0;
        for (k = 0; k < deg; k++) {
            int s = sh[k];
            uint32_t w = blk[col[k]];
            acc ^= ((w >> s) | (w << (WW_ZC - s))) & mask;
        }
        if (acc)
            return 0;
    }
    return 1;
}

static int ww_syn_precheck(const uint8_t *cw)
{
    const uint8_t *col = wifi_ldpc_base_col[0];
    const uint8_t *sh = wifi_ldpc_base_sh[0];
    int deg = wifi_ldpc_base_deg[0];
    int r, k;

    for (r = 0; r < 2; r++) {
        int par = 0;
        for (k = 0; k < deg; k++) {
            int idx = r + sh[k];
            if (idx >= WW_ZC)
                idx -= WW_ZC;
            par ^= cw[col[k] * WW_ZC + idx];
        }
        if (par)
            return 0;
    }
    return 1;
}

/* 27 字节 0/1 展开打包（立即数移位，每比特 3 条指令：lbu/slli/or）。 */
#define WW_PB(i) w |= (uint32_t)p[i] << (i)

int wl_wifi_syndrome_ok(const uint8_t *cw)
{
    uint32_t blk[WW_NB];
    int c;

    if (!ww_syn_precheck(cw))
        return 0;
    for (c = 0; c < WW_NB; c++) {
        const uint8_t *p = cw + c * WW_ZC;
        uint32_t w = 0;
        WW_PB(0); WW_PB(1); WW_PB(2); WW_PB(3); WW_PB(4); WW_PB(5);
        WW_PB(6); WW_PB(7); WW_PB(8); WW_PB(9); WW_PB(10); WW_PB(11);
        WW_PB(12); WW_PB(13); WW_PB(14); WW_PB(15); WW_PB(16); WW_PB(17);
        WW_PB(18); WW_PB(19); WW_PB(20); WW_PB(21); WW_PB(22); WW_PB(23);
        WW_PB(24); WW_PB(25); WW_PB(26);
        blk[c] = w;
    }
    return ww_syn_blocks(blk);
}

#undef WW_PB

/* 分层归一化 min-sum 解码（金标准）。post 在 llr 基础上就地更新（llr 必须可写，
 * 与 LTE 的 inplace 语义一致）。返回实际迭代次数。
 * msg 在入口清零：每次调用都是新码字，残留 msg（上次调用的状态）会让
 * 首迭代的 CN 输入错乱（自检实测 1 错用例从收敛变发散）。tiled 路径的
 * 对应语义是首迭代 const-0 msg gather。 */
int wl_wifi_decode_layers(int32_t *llr, int max_iter, uint8_t *cw)
{
    static int32_t msg[WW_E];
    int32_t *post = llr;
    int iter, v, ok = 0;
    int L;

    if (max_iter < 1)
        max_iter = 1;

    for (v = 0; v < WW_E; v++)
        msg[v] = 0;

    for (iter = 0; iter < max_iter; iter++) {
        for (L = 0; L < WW_MB; L++)
            wl_wifi_layers[L](post, msg);
        for (v = 0; v < WW_N; v++)
            cw[v] = (uint8_t)(post[v] < 0);
        /* 最后一轮不必再判伴随式：ok 与否返回值都是 max_iter。 */
        if (iter + 1 < max_iter && wl_wifi_syndrome_ok(cw)) {
            ok = 1;
            iter++;
            break;
        }
    }
    return ok ? iter : max_iter;
}

/* 确定性测试 LLR：伪随机 ±1000 内（与 LTE perf bench 同风格），seed 可复现。 */
void wl_wifi_test_llr(uint32_t seed, int32_t *llr)
{
    uint32_t st = seed ? seed : 1u;
    int v;
    for (v = 0; v < WW_N; v++) {
        /* xorshift32，低熵但确定性足够做差分基线 */
        st ^= st << 13;
        st ^= st >> 17;
        st ^= st << 5;
        llr[v] = (int32_t)(st % 2001u) - 1000;
    }
}
