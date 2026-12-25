/* G0 held-out：位域 / 打包类。重点验证 byte/i16 访存模型与 CLZ/POPCNT。 */
#include <stdint.h>

void h_pack16_bits(const uint8_t *bits, uint32_t *out)
{
    uint32_t x = 0;
#pragma unroll
    for (int i = 0; i < 16; i++)
        x |= (uint32_t)bits[i] << i;
    out[0] = x;
}

void h_unpack16_bits(uint32_t x, uint8_t *bits)
{
#pragma unroll
    for (int i = 0; i < 16; i++)
        bits[i] = (uint8_t)((x >> i) & 1u);
}

void h_crc24_step(uint32_t crc, uint32_t word, uint32_t *out)
{
    crc ^= word << 8;
    for (int i = 0; i < 24; i++) {
        if (crc & 0x800000u)
            crc = ((crc << 1) ^ 0x864CFBu) & 0xFFFFFFu;
        else
            crc = (crc << 1) & 0xFFFFFFu;
    }
    out[0] = crc;
}

void h_popcount32(uint32_t x, int32_t *out)
{
    out[0] = __builtin_popcount(x);
}

void h_clz32(uint32_t x, int32_t *out)
{
    out[0] = __builtin_clz(x | 1u);
}

void h_bitrev8(uint32_t x, uint32_t *out)
{
    uint32_t y = ((x & 0x000000FFu) << 24) | ((x & 0x0000FF00u) << 8) |
                 ((x & 0x00FF0000u) >> 8) | ((x & 0xFF000000u) >> 24);
    out[0] = y;
}
