/* G0 held-out：DSP / 定点向量类。固定 shape 的 int32 函数用于测量
 * cgracc 的“能编译”基线；变量移位/BFP/运行期 shape 用于暴露通用 ISA 缺口。
 * 这些函数不参与产品构建，仅作为 P2.G0 审计样本。 */
#include <stdint.h>

void h_dot16_q15(const int32_t *a, const int32_t *b, int32_t *out)
{
    int32_t s = 0;
#pragma unroll
    for (int i = 0; i < 16; i++)
        s += (a[i] * b[i]) >> 15;
    out[0] = s;
}

void h_fir8_q15(const int32_t *x, const int32_t *h, int32_t *y)
{
    for (int i = 0; i < 8; i++) {
        int32_t acc = 0;
#pragma unroll
        for (int t = 0; t < 8; t++)
            acc += (x[i + t] * h[t]) >> 15;
        y[i] = acc;
    }
}

void h_vecadd16(int32_t *a, const int32_t *b)
{
#pragma unroll
    for (int i = 0; i < 16; i++)
        a[i] += b[i];
}

void h_vecscale_const16(int32_t *a)
{
#pragma unroll
    for (int i = 0; i < 16; i++)
        a[i] = (a[i] << 1) + a[i];
}

void h_clip16(int32_t *a, int32_t lim)
{
#pragma unroll
    for (int i = 0; i < 16; i++) {
        int32_t x = a[i];
        if (x > lim) x = lim;
        if (x < -lim) x = -lim;
        a[i] = x;
    }
}

void h_abs16(int32_t *a)
{
#pragma unroll
    for (int i = 0; i < 16; i++) {
        int32_t x = a[i];
        a[i] = x < 0 ? -x : x;
    }
}

void h_satadd16(const int32_t *a, const int32_t *b, int32_t *out)
{
#pragma unroll
    for (int i = 0; i < 16; i++) {
        int32_t x = a[i] + b[i];
        if (x > 32767) x = 32767;
        if (x < -32768) x = -32768;
        out[i] = x;
    }
}

/* 通用 BFP：需要 CLZ/bitlen + 运行期变量移位。 */
void h_norm16_bfp(int32_t *a)
{
    uint32_t mx = 0;
#pragma unroll
    for (int i = 0; i < 16; i++) {
        int32_t x = a[i];
        uint32_t v = (uint32_t)(x < 0 ? -x : x);
        if (v > mx) mx = v;
    }
    int bl = 32 - __builtin_clz(mx | 1u);
    int sh = 13 - bl;
#pragma unroll
    for (int i = 0; i < 16; i++) {
        if (sh >= 0) a[i] = a[i] << sh;
        else a[i] = a[i] >> (-sh);
    }
}

/* 纯变量移位：只缺“寄存器控制移位量”这一条通用 ISA。 */
void h_scale16_var(int32_t *a, int sh)
{
#pragma unroll
    for (int i = 0; i < 16; i++) {
        if (sh >= 0) a[i] = a[i] << sh;
        else a[i] = a[i] >> (-sh);
    }
}

/* 运行期 shape：测试 cgracc 是否只能编译静态 shape。 */
void h_dotn_q15(const int32_t *a, const int32_t *b, int32_t *out, int n)
{
    int32_t s = 0;
    for (int i = 0; i < n; i++)
        s += (a[i] * b[i]) >> 15;
    out[0] = s;
}
