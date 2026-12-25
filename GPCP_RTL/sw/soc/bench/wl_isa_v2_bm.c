/* ISA v2（G1b）E0 定向向量：ABS / 变量左移 / 变量算术右移 / CLZ / POPCNT / BSWAP。
 *
 * 微码由 cgracc 从 wl_isa_v2_probe.c 生成（6 个核，op=16..21），在真实
 * SoC（Verilator + CVA6）上执行，主机侧用 C 参考逐位对比。
 * 结果区 @0x81E00000：[0]=MAGIC [1]=ver [2]=fails [3]=passes
 *   [4..9]=各算子失败数 [10]=总检查数 [11]=EPI [12]=stub_err [13]=stub_sat
 */
#include <stdint.h>
#include "host_stubs.c"
#include "cgracc_target.h"

#define ISA_RESULT_BASE 0x81E00000u
#define ISA_EXIT_ADDR   0x40010000u
#define ISA_MAGIC       0x49534132u   /* "ISA2" */
#define ISA_EPI         0x49534145u   /* "ISAE" */

static uint32_t g_fail, g_pass, g_checks;
static uint32_t g_fail_op[7];

static void chk(int op, int idx, uint32_t got, uint32_t want)
{
    g_checks++;
    if (got != want) {
        if (g_fail_op[op] == 0)
            g_fail_op[op] = (((got & 0xFFFFu) << 8) | (1u + (uint32_t)idx));
        g_fail++;
    } else {
        g_pass++;
    }
}

static uint32_t ref_abs32(uint32_t x)
{
    int32_t v = (int32_t)x;
    return v < 0 ? (uint32_t)(0u - x) : x;
}

static int32_t ref_shl(int32_t v, int sh) { return (int32_t)((uint32_t)v << sh); }
static int32_t ref_shr(int32_t v, int sh) { return v >> sh; }

static uint32_t ref_clz(uint32_t x)
{
    uint32_t n = 0;
    if ((x & 0xFFFF0000u) == 0) { n += 16; x <<= 16; }
    if ((x & 0xFF000000u) == 0) { n += 8;  x <<= 8;  }
    if ((x & 0xF0000000u) == 0) { n += 4;  x <<= 4;  }
    if ((x & 0xC0000000u) == 0) { n += 2;  x <<= 2;  }
    if ((x & 0x80000000u) == 0) { n += 1; }
    return n;
}

static uint32_t ref_popc(uint32_t x)
{
    uint32_t n = 0;
    while (x) { n += x & 1u; x >>= 1; }
    return n;
}

static uint32_t ref_bswap(uint32_t x)
{
    return ((x & 0x000000FFu) << 24) | ((x & 0x0000FF00u) << 8) |
           ((x & 0x00FF0000u) >> 8)  | ((x & 0xFF000000u) >> 24);
}

static void test_abs(void)
{
    static const uint32_t in[16] = {
        0u, 1u, 0xFFFFFFFFu, 5u, 0xFFFFFFFBu, 32767u, 0xFFFF8000u,
        0x7FFFFFFFu, 0x80000001u, 0x80000000u, 123456u, 0xFFFE1DC0u,
        0x7FFFFFFFu, 0x80000000u, 0xFFFFFFF9u, 7u,
    };
    int32_t a[16];
    int i;
    for (i = 0; i < 16; i++) a[i] = (int32_t)in[i];
    isa_abs16(a);
    for (i = 0; i < 16; i++) chk(0, i, (uint32_t)a[i], ref_abs32(in[i]));
}

static void test_shl(int sh)
{
    static const uint32_t in[16] = {
        0u, 1u, 0xFFFFFFFFu, 0x12345678u, 0x80000000u, 0x7FFFFFFFu,
        0x0000FFFFu, 0xFFFF0000u, 2u, 3u, 0x40000000u, 0x00000001u,
        0x11111111u, 0xAAAAAAAAu, 0x55555555u, 0x00FF00FFu,
    };
    int32_t a[16];
    int i;
    for (i = 0; i < 16; i++) a[i] = (int32_t)in[i];
    isa_shl16(a, sh);
    for (i = 0; i < 16; i++) chk(1, i, (uint32_t)a[i], (uint32_t)ref_shl((int32_t)in[i], sh));
}

static void test_shr(int sh)
{
    static const uint32_t in[16] = {
        0u, 1u, 0xFFFFFFFFu, 0x12345678u, 0x80000000u, 0x7FFFFFFFu,
        0x0000FFFFu, 0xFFFF0000u, 2u, 0xFFFFFFFEu, 0x40000000u, 0xFFFFFFFFu,
        0x11111111u, 0xAAAAAAAAu, 0x55555555u, 0x00FF00FFu,
    };
    int32_t a[16];
    int i;
    for (i = 0; i < 16; i++) a[i] = (int32_t)in[i];
    isa_shr16(a, sh);
    for (i = 0; i < 16; i++) chk(2, i, (uint32_t)a[i], (uint32_t)ref_shr((int32_t)in[i], sh));
}

static void test_clz(void)
{
    static const uint32_t in[16] = {
        1u, 2u, 3u, 4u, 0x80000001u, 0x7FFFFFFEu, 0x00010000u, 0xFFFFFFFFu,
        0x00F00000u, 0x40000000u, 0x0000000Fu, 0x0F000000u, 0x10000000u,
        0x0000FFFFu, 0xFFFF0000u, 0x00000001u,
    };
    int i;
    for (i = 0; i < 16; i++) {
        int out = -1;
        isa_clz32((int)in[i], &out);
        chk(3, i, (uint32_t)out, ref_clz(in[i]));
    }
}

static void test_popc(void)
{
    static const uint32_t in[16] = {
        0u, 1u, 2u, 3u, 0x80000001u, 0x7FFFFFFEu, 0xFFFFFFFFu, 0xAAAAAAAAu,
        0x55555555u, 0x00FF00FFu, 0x0000000Fu, 0x0F000000u, 0x12345678u,
        0x0000FFFFu, 0xFFFF0000u, 0x80000001u,
    };
    int i;
    for (i = 0; i < 16; i++) {
        int out = -1;
        isa_popc32((int)in[i], &out);
        chk(4, i, (uint32_t)out, ref_popc(in[i]));
    }
}

static void test_or(void)
{
    static const uint32_t av[16] = {
        0u, 0xFFFFFFFFu, 0x80000000u, 0x7FFFFFFFu, 0x55555555u, 0xAAAAAAAAu,
        0x0000FFFFu, 0xFFFF0000u, 1u, 2u, 0x12345678u, 0x87654321u,
        0x00FF00FFu, 0xFF00FF00u, 0x00000000u, 0xFFFFFFFFu,
    };
    static const uint32_t bv[16] = {
        0u, 0u, 0xFFFFFFFFu, 0x80000000u, 0xAAAAAAAAu, 0x55555555u,
        0xFFFF0000u, 0x0000FFFFu, 2u, 1u, 0xFFFFFFFFu, 0xFFFFFFFFu,
        0xFF00FF00u, 0x00FF00FFu, 0xFFFFFFFFu, 1u,
    };
    int32_t aa[16], bb[16], oo[16];
    int i;
    for (i = 0; i < 16; i++) { aa[i] = (int32_t)av[i]; bb[i] = (int32_t)bv[i]; oo[i] = 0; }
    isa_or16(aa, bb, oo);
    for (i = 0; i < 16; i++)
        chk(6, i, (uint32_t)oo[i], av[i] | bv[i]);
}

static void test_bswap(void)
{
    static const uint32_t in[16] = {
        0u, 1u, 2u, 3u, 0x80000001u, 0x7FFFFFFEu, 0xFFFFFFFFu, 0xAAAAAAAAu,
        0x55555555u, 0x00FF00FFu, 0x0000000Fu, 0x0F000000u, 0x12345678u,
        0x0000FFFFu, 0xFFFF0000u, 0x80000001u,
    };
    int i;
    for (i = 0; i < 16; i++) {
        int out = 0;
        isa_bswap32((int)in[i], &out);
        chk(5, i, (uint32_t)out, ref_bswap(in[i]));
    }
}

int main(void)
{
    uint32_t *out = (uint32_t *)ISA_RESULT_BASE;
    int i;

    for (i = 0; i < 7; i++) g_fail_op[i] = 0;
    test_abs();
    test_shl(0); test_shl(1); test_shl(7); test_shl(31);
    test_shr(0); test_shr(1); test_shr(5); test_shr(31);
    test_clz();
    test_popc();
    test_bswap();
    test_or();

    out[0] = ISA_MAGIC;
    out[1] = 1u;
    out[2] = g_fail;
    out[3] = g_pass;
    out[4] = g_fail_op[0];
    out[5] = g_fail_op[1];
    out[6] = g_fail_op[2];
    out[7] = g_fail_op[3];
    out[8] = g_fail_op[4];
    out[9] = g_fail_op[5];
    out[10] = g_checks;
    out[14] = g_fail_op[6];
    out[11] = ISA_EPI;
    out[12] = (uint32_t)cgracc_stub_err;
    out[13] = (uint32_t)cgracc_stub_sat;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)ISA_EXIT_ADDR = ISA_EPI;
    return 0;
}
