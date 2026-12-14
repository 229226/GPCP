/* 8 点整数内积：基本算术 + 归约链。 */
void dot8(const int *a, const int *b, int *out)
{
    int acc = 0;
#pragma unroll
    for (int i = 0; i < 8; i++)
        acc += a[i] * b[i];
    out[0] = acc;
}