/* 8 路 ReLU：验证 max/select 路径。 */
void relu8(const int *in, int *out)
{
#pragma unroll
    for (int i = 0; i < 8; i++)
        out[i] = (in[i] > 0) ? in[i] : 0;
}