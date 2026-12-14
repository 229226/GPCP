#include "suite_common.h"

extern void matvec4(int *a, int *x, int *y);

static int a[16] = {
    1, 2, 3, 4,
    5, 6, 7, 8,
    9, 10, 11, 12,
    13, 14, 15, 16,
};
static int x[4] = {1, 2, 3, 4};
static const int expected[4] = {30, 70, 110, 150};

int main(void)
{
    int y[4];

    matvec4(a, x, y);
    suite_report(4, y, expected);
    return 0;
}