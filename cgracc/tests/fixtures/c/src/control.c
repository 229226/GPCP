/* 结构化控制流 fixture：if/else + phi、整数比较、double ↔ int 转换。 */
#include "control.h"

/* if/else 两个分支各算一个值，汇合后写回（phi 归纳）。 */
void branch_pick(const double *a, const double *b, double *out, int sel)
{
    int i;
#pragma unroll
    for (i = 0; i < 4; i++) {
        double v;
        if (sel > 0)
            v = a[i] * 2.0;
        else
            v = b[i] + 1.0;
        out[i] = v;
    }
}

/* fptosi + sitofp：定点乘 4、转整数、再转回定点加 0.5。 */
void quantize4(const double *x, double *out)
{
    int i;
#pragma unroll
    for (i = 0; i < 4; i++) {
        int k = (int)(x[i] * 4.0);
        out[i] = (double)k + 0.5;
    }
}

/* 三元表达式：通常被 clang 降成 select。 */
void pick4(const double *a, const double *b, double *out, int sel)
{
    int i;
#pragma unroll
    for (i = 0; i < 4; i++)
        out[i] = sel > 0 ? a[i] : b[i];
}

/* 整数 select：分支一侧是立即数，IR 里是 select i1 %c, i32 %v, i32 100。 */
void isel4(const int *x, int *out, int limit)
{
    int i;
#pragma unroll
    for (i = 0; i < 4; i++)
        out[i] = x[i] > limit ? x[i] : 100;
}
