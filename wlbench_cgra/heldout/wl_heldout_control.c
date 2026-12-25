/* G0 held-out：控制流 / 选择 / 结构体 / 函数调用。 */
#include <stdint.h>

void h_select16(const int32_t *a, const int32_t *b, const int32_t *s, int32_t *out)
{
#pragma unroll
    for (int i = 0; i < 16; i++)
        out[i] = s[i] ? a[i] : b[i];
}

void h_branchy16(int32_t *a)
{
    if (a[0] > 0) {
#pragma unroll
        for (int i = 0; i < 16; i++)
            a[i] = a[i] + 3;
    } else {
#pragma unroll
        for (int i = 0; i < 16; i++)
            a[i] = a[i] - 5;
    }
}

void h_memcpy16(const int32_t *src, int32_t *dst)
{
#pragma unroll
    for (int i = 0; i < 16; i++)
        dst[i] = src[i];
}

typedef struct {
    int32_t re;
    int32_t im;
} h_cplx;

void h_struct_acc(h_cplx *z, int32_t *out)
{
#pragma unroll
    for (int i = 0; i < 8; i++) {
        out[i * 2] = z[i].re + z[i].im;
        out[i * 2 + 1] = z[i].re - z[i].im;
    }
}

static __attribute__((noinline)) int32_t h_mul3(int32_t x)
{
    return x * 3;
}

void h_call_helper(int32_t *a)
{
#pragma unroll
    for (int i = 0; i < 16; i++)
        a[i] = h_mul3(a[i]);
}
