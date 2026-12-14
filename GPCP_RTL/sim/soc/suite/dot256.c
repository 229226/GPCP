/* 大核：256 点内积，展开后 982 拍 / 15712 字微码（gpcp_4x4 单次 run 上限 2048 拍）。 */
void dot256(const int *a, const int *b, int *out)
{
    int acc = 0;
#pragma unroll
    for (int i = 0; i < 256; i++)
        acc += a[i] * b[i];
    out[0] = acc;
}