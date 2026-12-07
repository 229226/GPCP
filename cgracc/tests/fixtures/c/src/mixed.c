/* 混合编译 fixture：一个可下沉内核、一个主机函数、一个非 void 内核。 */
#include "mixed.h"

void vec_add8(const double *a, const double *b, double *out)
{
    int i;
#pragma unroll
    for (i = 0; i < 8; i++)
        out[i] = a[i] + b[i];
}

void host_loop(double *x, int n)
{
    int i;
    for (i = 0; i < n; i++)
        x[i] = x[i] + 1.0;
}

double scalar_ret(double x)
{
    return x * 2.0;
}
