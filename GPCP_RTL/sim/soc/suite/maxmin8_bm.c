#include "suite_common.h"

extern void maxmin8(int *a, int *b, int *out);

static int a[8] = {1, 5, 9, 3, 7, 2, 8, 4};
static int b[8] = {4, 2, 6, 8, 1, 9, 3, 7};
static const int expected[8] = {3, 3, 3, 5, 6, 7, 5, 3};

int main(void)
{
    int out[8];

    maxmin8(a, b, out);
    suite_report(8, out, expected);
    return 0;
}