/* 逐元素位运算：AND / XOR / SHR / SHL + 加。 */
void bitop(const int *a, const int *b, int *out)
{
#pragma unroll
    for (int i = 0; i < 8; i++)
        out[i] = ((a[i] & b[i]) ^ (a[i] >> 1)) + (b[i] << 2);
}