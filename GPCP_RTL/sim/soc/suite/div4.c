/* 常量除法（2 的幂）：目标只支持 2 的幂除法/取余，非 2 的幂会被判主机。 */
void div4(const int *in, int *out)
{
#pragma unroll
    for (int i = 0; i < 8; i++)
        out[i] = in[i] / 4;
}