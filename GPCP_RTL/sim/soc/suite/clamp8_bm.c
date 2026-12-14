#include "suite_common.h"

extern void clamp8(int *in, int *lo, int *hi, int *out);

static int in[8] = {-5, 50, 200, 100, -1, 0, 99, 101};
static int lo[8] = {0, 0, 0, 0, 0, 0, 0, 0};
static int hi[8] = {100, 100, 100, 100, 100, 100, 100, 100};
static const int expected[8] = {0, 50, 100, 100, 0, 0, 99, 100};

int main(void)
{
    int out[8];

    clamp8(in, lo, hi, out);
    suite_report(8, out, expected);
    return 0;
}