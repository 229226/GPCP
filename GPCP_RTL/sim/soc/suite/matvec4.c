/* 非平凡访存：4x4 矩阵乘 4 维向量，A 按行 stride=4 访问。 */
void matvec4(const int *a, const int *x, int *y)
{
#pragma unroll
    for (int i = 0; i < 4; i++) {
        int acc = 0;
#pragma unroll
        for (int j = 0; j < 4; j++)
            acc += a[i * 4 + j] * x[j];
        y[i] = acc;
    }
}