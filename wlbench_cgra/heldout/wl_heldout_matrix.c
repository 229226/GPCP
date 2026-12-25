/* G0 held-out：矩阵 / 线性代数片段（固定 shape）。 */
#include <stdint.h>

void h_matvec4x4_q15(const int32_t *m, const int32_t *v, int32_t *out)
{
#pragma unroll
    for (int i = 0; i < 4; i++) {
        int32_t acc = 0;
#pragma unroll
        for (int j = 0; j < 4; j++)
            acc += (m[i * 4 + j] * v[j]) >> 15;
        out[i] = acc;
    }
}

void h_transpose4x4(const int32_t *in, int32_t *out)
{
#pragma unroll
    for (int i = 0; i < 4; i++)
#pragma unroll
        for (int j = 0; j < 4; j++)
            out[j * 4 + i] = in[i * 4 + j];
}

void h_matmul4x4_q15(const int32_t *a, const int32_t *b, int32_t *c)
{
#pragma unroll
    for (int i = 0; i < 4; i++) {
#pragma unroll
        for (int j = 0; j < 4; j++) {
            int32_t acc = 0;
#pragma unroll
            for (int k = 0; k < 4; k++)
                acc += (a[i * 4 + k] * b[k * 4 + j]) >> 15;
            c[i * 4 + j] = acc;
        }
    }
}

/* 8 阶矩阵向量：观察 SPAD/节点数边界。 */
void h_matvec8x8_q15(const int32_t *m, const int32_t *v, int32_t *out)
{
#pragma unroll
    for (int i = 0; i < 8; i++) {
        int32_t acc = 0;
#pragma unroll
        for (int j = 0; j < 8; j++)
            acc += (m[i * 8 + j] * v[j]) >> 15;
        out[i] = acc;
    }
}
