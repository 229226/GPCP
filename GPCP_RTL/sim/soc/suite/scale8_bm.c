#include "suite_common.h"

extern void scale8(int *in, int *out);

static int in[8] = {1, 2, 3, 4, 5, 6, 7, 8};
static const int expected[8] = {3, 6, 9, 12, 15, 18, 21, 24};

int main(void)
{
    int out[8];

    scale8(in, out);
    suite_report(8, out, expected);
    return 0;
}