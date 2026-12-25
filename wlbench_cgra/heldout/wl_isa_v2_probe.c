/* ISA v2（G1b）定向测试核：ABS / 变量左移 / 变量算术右移 / CLZ / POPCNT / BSWAP。
 * 仅用于 E0 定向向量；每个函数都会被 cgracc 编译成包含一条新 op 的微码，
 * 由 RTL 真实执行，主机侧逐位对比参考结果。 */
#include <stdint.h>

void isa_abs16(int32_t *a)
{
#pragma unroll
    for (int i = 0; i < 16; i++) {
        int32_t x = a[i];
        a[i] = x < 0 ? -x : x;
    }
}

void isa_shl16(int32_t *a, int sh)
{
#pragma unroll
    for (int i = 0; i < 16; i++)
        a[i] = (int32_t)((uint32_t)a[i] << (uint32_t)sh);
}

void isa_shr16(int32_t *a, int sh)
{
#pragma unroll
    for (int i = 0; i < 16; i++)
        a[i] = a[i] >> sh;
}

void isa_clz32(uint32_t x, int32_t *out)
{
    /* 调用方保证 x != 0（CLZ(0) 在 C 里是 UB；硬件定义返回 32）。 */
    out[0] = (int32_t)__builtin_clz(x);
}

void isa_popc32(uint32_t x, int32_t *out)
{
    out[0] = (int32_t)__builtin_popcount(x);
}

void isa_bswap32(uint32_t x, uint32_t *out)
{
    out[0] = __builtin_bswap32(x);
}

void isa_or16(const int32_t *a, const int32_t *b, int32_t *out)
{
#pragma unroll
    for (int i = 0; i < 16; i++)
        out[i] = a[i] | b[i];
}
