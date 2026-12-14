/* 硬件循环（--hw-loop）：单块自环、循环内写回，微码只发射一轮，
 * 由 REG_LOOP_CTRL + loop_idx 在硬件里回卷。 */
void loop_scale8(const int *in, int *out)
{
#pragma clang loop unroll(disable)
    for (int i = 0; i < 8; i++)
        out[i] = in[i] * 3 + 1;
}