#include "suite_common.h"

extern void dot8(int *a, int *b, int *out);

static int a[8] = {1, 2, 3, 4, 5, 6, 7, 8};
static int b[8] = {2, 3, 4, 5, 6, 7, 8, 9};
static const int expected[1] = {240};

int main(void)
{
    int out[1] = {-1};

    dot8(a, b, out);
    suite_report(1, out, expected);
    return 0;
}