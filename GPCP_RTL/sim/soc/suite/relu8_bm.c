#include "suite_common.h"

extern void relu8(int *in, int *out);

static int in[8] = {-5, 3, -2, 7, 0, -1, 9, -8};
static const int expected[8] = {0, 3, 0, 7, 0, 0, 9, 0};

int main(void)
{
    int out[8];

    relu8(in, out);
    suite_report(8, out, expected);
    return 0;
}