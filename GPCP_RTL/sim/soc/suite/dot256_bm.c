#include "suite_common.h"

extern void dot256(int *a, int *b, int *out);

static int a[256];
static int b[256];
static const int expected[1] = {5625216};  /* sum_{i=1..256} i*i */

int main(void)
{
    int out[1] = {-1};
    int i;

    for (i = 0; i < 256; i++) {
        a[i] = i + 1;
        b[i] = i + 1;
    }
    dot256(a, b, out);
    suite_report(1, out, expected);
    return 0;
}