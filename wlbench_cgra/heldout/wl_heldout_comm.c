/* G0 held-out：通信 PHY 片段（映射/卷积/交织/LLR 合并）。 */
#include <stdint.h>

void h_qam_map_qpsk(int b0, int b1, int32_t *out)
{
    out[0] = b0 ? -23170 : 23170;
    out[1] = b1 ? -23170 : 23170;
}

void h_qam_demap_qpsk(int32_t yr, int32_t yi, int32_t *out)
{
    int32_t dr = yr < 0 ? -yr : yr;
    int32_t di = yi < 0 ? -yi : yi;
    out[0] = dr;
    out[1] = di;
}

void h_conv_step(const int32_t *state, int32_t in, int32_t *out)
{
    int32_t s0 = state[0], s1 = state[1], s2 = state[2];
    int32_t s3 = state[3], s4 = state[4], s5 = state[5];
    int32_t s6 = state[6];
    out[0] = (s0 * 7 + s1 * -3 + s2 * 5 + s3 * 11 + s4 * -7 + s5 * 13 + s6 * 3 + in * 9) >> 8;
    out[1] = s0;
    out[2] = s1;
    out[3] = s2;
    out[4] = s3;
    out[5] = s4;
    out[6] = s5;
}

void h_viterbi_acs4(const int32_t *bm, int32_t *pm, int32_t *out)
{
#pragma unroll
    for (int s = 0; s < 4; s++) {
        int32_t a = pm[s] + bm[s * 2];
        int32_t b = pm[(s + 2) & 3] + bm[s * 2 + 1];
        out[s] = a < b ? a : b;
    }
}

void h_interleave16(const int32_t *in, int32_t *out)
{
#pragma unroll
    for (int i = 0; i < 16; i++)
        out[i] = in[(i * 5) & 15];
}

void h_llr_combine16(int32_t *acc, const int32_t *in, int32_t scale)
{
#pragma unroll
    for (int i = 0; i < 16; i++)
        acc[i] += (in[i] * scale) >> 15;
}
