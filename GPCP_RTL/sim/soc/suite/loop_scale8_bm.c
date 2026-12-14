#include "suite_common.h"

extern void loop_scale8(int *in, int *out);

static int in[8] = {1, 2, 3, 4, 5, 6, 7, 8};
static const int expected[8] = {4, 7, 10, 13, 16, 19, 22, 25};

int main(void)
{
    int out[8];

    loop_scale8(in, out);
    suite_report(8, out, expected);
    return 0;
}