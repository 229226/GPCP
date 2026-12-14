/* 多内核同程序：三个内核由同一次 --emit-host 生成，宿主桩共存。 */
void madd8(const int *in, int *out)
{
#pragma unroll
    for (int i = 0; i < 8; i++)
        out[i] = in[i] + 100;
}

void mneg8(const int *in, int *out)
{
#pragma unroll
    for (int i = 0; i < 8; i++)
        out[i] = -in[i];
}

void msqr8(const int *in, int *out)
{
#pragma unroll
    for (int i = 0; i < 8; i++)
        out[i] = in[i] * in[i];
}