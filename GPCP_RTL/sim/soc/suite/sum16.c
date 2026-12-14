/* 16 点整数求和：更长的归约链，验证多周期切段。 */
void sum16(const int *in, int *out)
{
    int acc = 0;
#pragma unroll
    for (int i = 0; i < 16; i++)
        acc += in[i];
    out[0] = acc;
}