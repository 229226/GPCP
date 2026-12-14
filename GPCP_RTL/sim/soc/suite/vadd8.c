/* 8 路整数向量加：无跨元素依赖，验证并行度。 */
void vadd8(const int *a, const int *b, int *out)
{
#pragma unroll
    for (int i = 0; i < 8; i++)
        out[i] = a[i] + b[i];
}