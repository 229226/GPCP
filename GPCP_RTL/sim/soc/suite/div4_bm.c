#include "suite_common.h"

extern void div4(int *in, int *out);

static int in[8] = {1, 4, 7, 12, 20, 24, 31, 0};
static const int expected[8] = {0, 1, 1, 3, 5, 6, 7, 0};

int main(void)
{
    int out[8];

    div4(in, out);
    suite_report(8, out, expected);
    return 0;
}