/* exp_crc.c —— CRC 整数算子对照实验（契约 C-EXPIO@1）
 *
 * CRC24A 本质是整数/位运算：本实验把 24 位寄存器的每一位都放在 0/1 值域上，
 * 用 nt_* 的算术等价式表达 XOR/AND（xor(a,b)=a+b-2ab，and(a,b)=ab），
 * 以验证"类型模拟层在整数数据上不引入任何误差"（R2 的整数判据：逐位精确 100%）。
 *
 * 用法：exp_crc --dtype <NT_NAME> --n <TRIALS>
 * 输出：metric exact_frac <v>（应 1.0）与 RESULT 行。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "qtypes.h"

#define CRC24_POLY 0x864CFBu  /* CRC24A 生成多项式低 24 位 */
#define REG_BITS   24
#define MSG_BITS   32

typedef struct { uint64_t state, inc; } rng_t;

static uint32_t rng_u32(rng_t *r)
{
    uint64_t old = r->state;
    uint32_t x, rot;

    r->state = old * 6364136223846793005ULL + r->inc;
    x = (uint32_t)(((old >> 18) ^ old) >> 27);
    rot = (uint32_t)(old >> 59);
    return (x >> rot) | (x << ((-rot) & 31));
}

static void rng_init(rng_t *r, uint64_t seed)
{
    r->state = 0u;
    r->inc = (seed << 1) | 1u;
    rng_u32(r);
    r->state += seed;
    rng_u32(r);
}

static int parse_dtype(const char *name, nt_kind *k)
{
    static const struct { const char *n; nt_kind k; } tab[] = {
        { "double", NT_DOUBLE }, { "f32", NT_F32 }, { "bf16", NT_BF16 },
        { "f16", NT_F16 }, { "q8", NT_Q32_8 }, { "q10", NT_Q32_10 },
        { "q12", NT_Q32_12 }, { "q14", NT_Q32_14 }, { "q16", NT_Q32_16 },
        { "q18", NT_Q64_18 }, { "q20", NT_Q64_20 }, { "q24", NT_Q64_24 },
        { "bfp16", NT_BFP16 },
    };
    size_t i;

    for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        if (strcmp(name, tab[i].n) == 0) {
            *k = tab[i].k;
            return 0;
        }
    }
    return -1;
}

/* 参考：标准位串 CRC24A。 */
static uint32_t crc24a_ref(const uint8_t *bits, int nbits)
{
    uint32_t reg = 0u;
    int i;

    for (i = 0; i < nbits; i++) {
        uint32_t msb = (reg >> 23) & 1u;

        reg = (reg << 1) & 0xFFFFFFu;
        if (msb ^ (uint32_t)bits[i]) reg ^= CRC24_POLY;
    }
    return reg;
}

/* 类型化 0/1 算术：xor = a+b-2ab，and = a*b。 */
static double t_xor(nt_kind k, double a, double b)
{
    double s = nt_add(k, a, b);
    double p = nt_mul(k, a, b);

    return nt_sub(k, s, nt_mul(k, nt_cast(k, 2.0), p));
}

static double t_and(nt_kind k, double a, double b)
{
    return nt_mul(k, a, b);
}

/* 类型化 CRC24A：寄存器每位为 0/1 的 double。 */
static void crc24a_typed(nt_kind k, const uint8_t *bits, int nbits, double reg[REG_BITS])
{
    int i, j;

    for (j = 0; j < REG_BITS; j++) reg[j] = 0.0;
    for (i = 0; i < nbits; i++) {
        double msb = reg[REG_BITS - 1];
        double fb = t_xor(k, msb, nt_cast(k, (double)bits[i]));

        for (j = REG_BITS - 1; j > 0; j--) reg[j] = reg[j - 1];
        /* 非反射移位寄存器：左移后 LSB 填 0，输入位只经反馈项进寄存器 */
        reg[0] = nt_cast(k, 0.0);
        for (j = 0; j < REG_BITS; j++) {
            uint32_t pb = (CRC24_POLY >> j) & 1u;

            if (pb) reg[j] = t_xor(k, reg[j], t_and(k, fb, nt_cast(k, 1.0)));
        }
    }
}

int main(int argc, char **argv)
{
    const char *dname = "double";
    nt_kind kind;
    long n = 50000;
    rng_t rng;
    long t, ok = 0;
    uint8_t bits[MSG_BITS];
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dtype") == 0 && i + 1 < argc) {
            dname = argv[++i];
        } else if (strcmp(argv[i], "--n") == 0 && i + 1 < argc) {
            n = atol(argv[++i]);
        } else {
            fprintf(stderr, "usage: %s --dtype <NT_NAME> --n <TRIALS>\n", argv[0]);
            return 2;
        }
    }
    if (parse_dtype(dname, &kind) != 0) {
        fprintf(stderr, "unknown dtype: %s\n", dname);
        return 2;
    }
    if (n <= 0) {
        fprintf(stderr, "bad --n: %ld\n", n);
        return 2;
    }

    rng_init(&rng, 12345u);
    for (t = 0; t < n; t++) {
        double reg[REG_BITS];
        uint32_t ref;
        int j, exact = 1;

        for (i = 0; i < MSG_BITS; i++) bits[i] = (uint8_t)(rng_u32(&rng) & 1u);
        ref = crc24a_ref(bits, MSG_BITS);
        crc24a_typed(kind, bits, MSG_BITS, reg);
        for (j = 0; j < REG_BITS; j++) {
            double want = (double)((ref >> j) & 1u);

            if (reg[j] != want) {
                exact = 0;
                break;
            }
        }
        ok += exact;
    }

    printf("metric exact_frac %.6f\n", (double)ok / (double)n);
    printf("RESULT op=crc dtype=%s\n", nt_name(kind));
    return 0;
}