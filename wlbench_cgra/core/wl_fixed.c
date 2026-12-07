/* wlbench_cgra —— Q16.16 定点原语（C-FIXED@1 实现）
 *
 * host 构建与 CGRA 下沉构建链接同一份源码，因此同一输入逐位一致（R4）。
 * 每个函数都是 cgracc 可下沉的叶函数：裸标量参数、常量下标、固定展开的
 * 迭代次数，不依赖 libc/libm。饱和语义：from_d/mul/div 一律 clip 到
 * [INT32_MIN, INT32_MAX]，与 wl_fixed.h 契约一致。
 */
#include "wl_fixed.h"

#define WL_Q16_ONE  65536
#define WL_Q16_MAX  2147483647
#define WL_Q16_MIN  (-2147483647 - 1)

/* 饱和表达式。宏而非函数，保证每个原语自身就是一片叶子。 */
#define WL_Q16_CLIP(v) \
    ((v) > (int64_t)WL_Q16_MAX ? (wl_q16)WL_Q16_MAX : \
     ((v) < (int64_t)WL_Q16_MIN ? (wl_q16)WL_Q16_MIN : (wl_q16)(v)))

#define WL_Q16_MUL_RAW(a, b) (((int64_t)(a) * (int64_t)(b)) >> 16)

wl_q16 wl_q16_from_d(double v)
{
    double s = v * 65536.0;
    if (s >= 2147483647.0) return (wl_q16)WL_Q16_MAX;
    if (s <= -2147483648.0) return (wl_q16)WL_Q16_MIN;
    return (wl_q16)(s >= 0.0 ? s + 0.5 : s - 0.5);
}

double wl_q16_to_d(wl_q16 v)
{
    return (double)v / 65536.0;
}

wl_q16 wl_q16_mul(wl_q16 a, wl_q16 b)
{
    return WL_Q16_CLIP(WL_Q16_MUL_RAW(a, b));
}

wl_q16 wl_q16_div(wl_q16 a, wl_q16 b)
{
    /* 契约：b==0 时饱和，符号与 a 一致（a>=0 -> INT32_MAX，a<0 -> INT32_MIN） */
    if (b == 0)
        return a < 0 ? (wl_q16)WL_Q16_MIN : (wl_q16)WL_Q16_MAX;
    return WL_Q16_CLIP(((int64_t)a << 16) / (int64_t)b);
}

wl_q16 wl_q16_sqrt(wl_q16 x)
{
    wl_q16 y;
    int64_t q;
    int idx;

    if (x <= 0) return 0;

    /* 初值表：区间 [idx, idx+1) * 2^27 的中点，值 = sqrt(mid) * 256（Q16.16）。
     * 下标来自 x>>27 但以 switch 展开，保持常量下标。 */
    idx = (int)((uint32_t)x >> 27);
    switch (idx) {
    case 0:  y = 2097152;  break;
    case 1:  y = 3632374;  break;
    case 2:  y = 4689374;  break;
    case 3:  y = 5548543;  break;
    case 4:  y = 6291456;  break;
    case 5:  y = 6955466;  break;
    case 6:  y = 7561389;  break;
    case 7:  y = 8122235;  break;
    case 8:  y = 8646779;  break;
    case 9:  y = 9141274;  break;
    case 10: y = 9610358;  break;
    case 11: y = 10057588; break;
    case 12: y = 10485760; break;
    case 13: y = 10897121; break;
    case 14: y = 11293509; break;
    default: y = 11676448; break;
    }

    /* 固定展开 2 次 Newton：y <- (y + x/y) / 2，除法为 Q16 定点除法。 */
    q = (((int64_t)x << 16) / (int64_t)y);
    y = (wl_q16)(((int64_t)y + q) >> 1);
    q = (((int64_t)x << 16) / (int64_t)y);
    y = (wl_q16)(((int64_t)y + q) >> 1);

    return y;
}

wl_q16 wl_q16_exp_neg(wl_q16 x)
{
    wl_q16 base_i, base_f;
    int32_t i, j;
    int64_t d, q;

    if (x < 0) return (wl_q16)WL_Q16_ONE;

    /* e^-x = e^-i · e^-(j/16) · e^-d，i = x 的整数部分，
     * j = 小数部分的 1/16 段下标，d ∈ [0, 1/16) 走一阶修正 (1-d)。 */
    i = (int32_t)(x >> 16);
    if (i >= 12) return 0;

    switch (i) {
    case 0:  base_i = 65536; break;
    case 1:  base_i = 24109; break;
    case 2:  base_i = 8869;  break;
    case 3:  base_i = 3263;  break;
    case 4:  base_i = 1200;  break;
    case 5:  base_i = 442;   break;
    case 6:  base_i = 162;   break;
    case 7:  base_i = 60;    break;
    case 8:  base_i = 22;    break;
    case 9:  base_i = 8;     break;
    case 10: base_i = 3;     break;
    default: base_i = 1;     break;
    }

    j = (int32_t)((x & 0xFFFF) >> 12);
    switch (j) {
    case 0:  base_f = 65536; break;
    case 1:  base_f = 61565; break;
    case 2:  base_f = 57835; break;
    case 3:  base_f = 54331; break;
    case 4:  base_f = 51039; break;
    case 5:  base_f = 47947; break;
    case 6:  base_f = 45042; break;
    case 7:  base_f = 42313; break;
    case 8:  base_f = 39750; break;
    case 9:  base_f = 37341; break;
    case 10: base_f = 35079; break;
    case 11: base_f = 32954; break;
    case 12: base_f = 30957; break;
    case 13: base_f = 29081; break;
    case 14: base_f = 27319; break;
    default: base_f = 25664; break;
    }

    d = (int64_t)(x & 0xFFFF) - ((int64_t)j << 12);
    q = WL_Q16_MUL_RAW(base_i, base_f);
    q = WL_Q16_MUL_RAW(q, WL_Q16_ONE - d);
    return WL_Q16_CLIP(q);
}