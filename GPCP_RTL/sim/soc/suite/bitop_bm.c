#include "suite_common.h"

extern void bitop(int *a, int *b, int *out);

static int a[8] = {1, 2, 3, 4, 5, 6, 7, 8};
static int b[8] = {10, 20, 30, 40, 50, 60, 70, 80};
static const int expected[8] = {40, 81, 123, 162, 202, 247, 285, 324};

int main(void)
{
    int out[8];

    bitop(a, b, out);
    suite_report(8, out, expected);
    return 0;
}