#include "suite_common.h"

extern void madd8(int *in, int *out);
extern void mneg8(int *in, int *out);
extern void msqr8(int *in, int *out);

static int in[8] = {1, 2, 3, 4, 5, 6, 7, 8};
static const int expected[24] = {
    101, 102, 103, 104, 105, 106, 107, 108,   /* madd8 */
    -1, -2, -3, -4, -5, -6, -7, -8,            /* mneg8 */
    1, 4, 9, 16, 25, 36, 49, 64,               /* msqr8 */
};

int main(void)
{
    int out[24];

    madd8(in, out + 0);
    mneg8(in, out + 8);
    msqr8(in, out + 16);
    suite_report(24, out, expected);
    return 0;
}