/* 8 路常量缩放。常量乘法让定标器无需猜测标量区间。 */
void scale8(const int *in, int *out)
{
#pragma unroll
    for (int i = 0; i < 8; i++)
        out[i] = in[i] * 3;
}