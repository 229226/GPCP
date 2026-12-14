#include "suite_common.h"

extern void sum16(int *in, int *out);

static int in[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
static const int expected[1] = {136};

int main(void)
{
    int out[1] = {-1};

    sum16(in, out);
    suite_report(1, out, expected);
    return 0;
}