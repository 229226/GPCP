/* wl_viterbi_blk.c —— Viterbi 单步 ACS 下沉形态（2×32 状态，in/out 分离）
 * 由 tmp/gen_vblk_io.py 生成，勿手改。
 *
 * trellis 表是固定常量，已烤成 ±l0/±l1，内核无表加载。
 * in : [0..63]pm [64]l0 [65]l1
 * out: [0..63]npm [64]declo [65]dechi
 */
#include <stdint.h>

void viterbi_acs0_blk(const int32_t *in, int32_t *out);
void viterbi_acs1_blk(const int32_t *in, int32_t *out);

void viterbi_acs0_blk(const int32_t *in, int32_t *out)
{
    const int32_t l0 = in[64];
    const int32_t l1 = in[65];
    uint32_t acc = 0;
    { const int32_t m0 = in[0] + l0 + l1;
      const int32_t m1 = in[1] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[0] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 0; }
    { const int32_t m0 = in[2] - l0 + l1;
      const int32_t m1 = in[3] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[1] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 1; }
    { const int32_t m0 = in[4] + l0 + l1;
      const int32_t m1 = in[5] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[2] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 2; }
    { const int32_t m0 = in[6] - l0 + l1;
      const int32_t m1 = in[7] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[3] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 3; }
    { const int32_t m0 = in[8] - l0 - l1;
      const int32_t m1 = in[9] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[4] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 4; }
    { const int32_t m0 = in[10] + l0 - l1;
      const int32_t m1 = in[11] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[5] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 5; }
    { const int32_t m0 = in[12] - l0 - l1;
      const int32_t m1 = in[13] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[6] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 6; }
    { const int32_t m0 = in[14] + l0 - l1;
      const int32_t m1 = in[15] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[7] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 7; }
    { const int32_t m0 = in[16] - l0 - l1;
      const int32_t m1 = in[17] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[8] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 8; }
    { const int32_t m0 = in[18] + l0 - l1;
      const int32_t m1 = in[19] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[9] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 9; }
    { const int32_t m0 = in[20] - l0 - l1;
      const int32_t m1 = in[21] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[10] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 10; }
    { const int32_t m0 = in[22] + l0 - l1;
      const int32_t m1 = in[23] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[11] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 11; }
    { const int32_t m0 = in[24] + l0 + l1;
      const int32_t m1 = in[25] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[12] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 12; }
    { const int32_t m0 = in[26] - l0 + l1;
      const int32_t m1 = in[27] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[13] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 13; }
    { const int32_t m0 = in[28] + l0 + l1;
      const int32_t m1 = in[29] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[14] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 14; }
    { const int32_t m0 = in[30] - l0 + l1;
      const int32_t m1 = in[31] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[15] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 15; }
    { const int32_t m0 = in[32] + l0 - l1;
      const int32_t m1 = in[33] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[16] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 16; }
    { const int32_t m0 = in[34] - l0 - l1;
      const int32_t m1 = in[35] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[17] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 17; }
    { const int32_t m0 = in[36] + l0 - l1;
      const int32_t m1 = in[37] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[18] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 18; }
    { const int32_t m0 = in[38] - l0 - l1;
      const int32_t m1 = in[39] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[19] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 19; }
    { const int32_t m0 = in[40] - l0 + l1;
      const int32_t m1 = in[41] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[20] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 20; }
    { const int32_t m0 = in[42] + l0 + l1;
      const int32_t m1 = in[43] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[21] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 21; }
    { const int32_t m0 = in[44] - l0 + l1;
      const int32_t m1 = in[45] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[22] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 22; }
    { const int32_t m0 = in[46] + l0 + l1;
      const int32_t m1 = in[47] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[23] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 23; }
    { const int32_t m0 = in[48] - l0 + l1;
      const int32_t m1 = in[49] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[24] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 24; }
    { const int32_t m0 = in[50] + l0 + l1;
      const int32_t m1 = in[51] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[25] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 25; }
    { const int32_t m0 = in[52] - l0 + l1;
      const int32_t m1 = in[53] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[26] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 26; }
    { const int32_t m0 = in[54] + l0 + l1;
      const int32_t m1 = in[55] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[27] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 27; }
    { const int32_t m0 = in[56] + l0 - l1;
      const int32_t m1 = in[57] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[28] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 28; }
    { const int32_t m0 = in[58] - l0 - l1;
      const int32_t m1 = in[59] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[29] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 29; }
    { const int32_t m0 = in[60] + l0 - l1;
      const int32_t m1 = in[61] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[30] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 30; }
    { const int32_t m0 = in[62] - l0 - l1;
      const int32_t m1 = in[63] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[31] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 31; }
    out[64] = (int32_t)acc;
}

void viterbi_acs1_blk(const int32_t *in, int32_t *out)
{
    const int32_t l0 = in[64];
    const int32_t l1 = in[65];
    uint32_t acc = 0;
    { const int32_t m0 = in[0] - l0 - l1;
      const int32_t m1 = in[1] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[32] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 0; }
    { const int32_t m0 = in[2] + l0 - l1;
      const int32_t m1 = in[3] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[33] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 1; }
    { const int32_t m0 = in[4] - l0 - l1;
      const int32_t m1 = in[5] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[34] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 2; }
    { const int32_t m0 = in[6] + l0 - l1;
      const int32_t m1 = in[7] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[35] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 3; }
    { const int32_t m0 = in[8] + l0 + l1;
      const int32_t m1 = in[9] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[36] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 4; }
    { const int32_t m0 = in[10] - l0 + l1;
      const int32_t m1 = in[11] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[37] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 5; }
    { const int32_t m0 = in[12] + l0 + l1;
      const int32_t m1 = in[13] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[38] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 6; }
    { const int32_t m0 = in[14] - l0 + l1;
      const int32_t m1 = in[15] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[39] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 7; }
    { const int32_t m0 = in[16] + l0 + l1;
      const int32_t m1 = in[17] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[40] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 8; }
    { const int32_t m0 = in[18] - l0 + l1;
      const int32_t m1 = in[19] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[41] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 9; }
    { const int32_t m0 = in[20] + l0 + l1;
      const int32_t m1 = in[21] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[42] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 10; }
    { const int32_t m0 = in[22] - l0 + l1;
      const int32_t m1 = in[23] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[43] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 11; }
    { const int32_t m0 = in[24] - l0 - l1;
      const int32_t m1 = in[25] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[44] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 12; }
    { const int32_t m0 = in[26] + l0 - l1;
      const int32_t m1 = in[27] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[45] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 13; }
    { const int32_t m0 = in[28] - l0 - l1;
      const int32_t m1 = in[29] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[46] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 14; }
    { const int32_t m0 = in[30] + l0 - l1;
      const int32_t m1 = in[31] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[47] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 15; }
    { const int32_t m0 = in[32] - l0 + l1;
      const int32_t m1 = in[33] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[48] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 16; }
    { const int32_t m0 = in[34] + l0 + l1;
      const int32_t m1 = in[35] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[49] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 17; }
    { const int32_t m0 = in[36] - l0 + l1;
      const int32_t m1 = in[37] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[50] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 18; }
    { const int32_t m0 = in[38] + l0 + l1;
      const int32_t m1 = in[39] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[51] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 19; }
    { const int32_t m0 = in[40] + l0 - l1;
      const int32_t m1 = in[41] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[52] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 20; }
    { const int32_t m0 = in[42] - l0 - l1;
      const int32_t m1 = in[43] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[53] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 21; }
    { const int32_t m0 = in[44] + l0 - l1;
      const int32_t m1 = in[45] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[54] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 22; }
    { const int32_t m0 = in[46] - l0 - l1;
      const int32_t m1 = in[47] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[55] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 23; }
    { const int32_t m0 = in[48] + l0 - l1;
      const int32_t m1 = in[49] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[56] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 24; }
    { const int32_t m0 = in[50] - l0 - l1;
      const int32_t m1 = in[51] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[57] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 25; }
    { const int32_t m0 = in[52] + l0 - l1;
      const int32_t m1 = in[53] - l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[58] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 26; }
    { const int32_t m0 = in[54] - l0 - l1;
      const int32_t m1 = in[55] + l0 + l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[59] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 27; }
    { const int32_t m0 = in[56] - l0 + l1;
      const int32_t m1 = in[57] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[60] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 28; }
    { const int32_t m0 = in[58] + l0 + l1;
      const int32_t m1 = in[59] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[61] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 29; }
    { const int32_t m0 = in[60] - l0 + l1;
      const int32_t m1 = in[61] + l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[62] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 30; }
    { const int32_t m0 = in[62] + l0 + l1;
      const int32_t m1 = in[63] - l0 - l1;
      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;
      const int32_t neg = (int32_t)(u >> 31);
      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);
      const int32_t bit = nz & (neg ^ 1);
      out[63] = m0 + (dd & (-bit));
      acc |= (uint32_t)(bit & 1) << 31; }
    out[65] = (int32_t)acc;
}

uint64_t wl_viterbi_step_host(int32_t *pm, int32_t l0, int32_t l1,
                              int32_t *inbuf, int32_t *outbuf)
{
    int i;
    for (i = 0; i < 64; i++) inbuf[i] = pm[i];
    inbuf[64] = l0;
    inbuf[65] = l1;
    for (i = 0; i < 66; i++) outbuf[i] = 0;

    viterbi_acs0_blk(inbuf, outbuf);
    viterbi_acs1_blk(inbuf, outbuf);

    for (i = 0; i < 64; i++) pm[i] = outbuf[i];
    return ((uint64_t)(uint32_t)outbuf[65] << 32) | (uint32_t)outbuf[64];
}
