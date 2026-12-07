/* 8 点 radix-2 DIT FFT：验证循环展开 + 复数运算 + 局部数组。
 *
 * 布局：in[0..7] 实部、in[8..15] 虚部；out 同布局。
 * 输入自然序，内部位反序，输出自然序（标准 DIT 蝶形：v = b*W, a±v）。
 */
#define C1 0.7071067811865476

void fft8(const double *in, double *out) {
    double ar[8], ai[8];

    /* 位反序载入：a[i] = x[bitrev(i)] */
    ar[0] = in[0];  ai[0] = in[8];
    ar[1] = in[4];  ai[1] = in[12];
    ar[2] = in[2];  ai[2] = in[10];
    ar[3] = in[6];  ai[3] = in[14];
    ar[4] = in[1];  ai[4] = in[9];
    ar[5] = in[5];  ai[5] = in[13];
    ar[6] = in[3];  ai[6] = in[11];
    ar[7] = in[7];  ai[7] = in[15];

    /* stage 1：距离 1，W = 1 */
    for (int k = 0; k < 4; k++) {
        int i = 2 * k, j = i + 1;
        double tr = ar[i] - ar[j], ti = ai[i] - ai[j];
        ar[i] += ar[j]; ai[i] += ai[j];
        ar[j] = tr;     ai[j] = ti;
    }

    /* stage 2：距离 2，W = 1 与 W = -j（v = (a+bi)(-j) = b - ai） */
    for (int k = 0; k < 2; k++) {
        int i = 4 * k;

        double tr = ar[i + 2], ti = ai[i + 2];
        ar[i + 2] = ar[i] - tr; ai[i + 2] = ai[i] - ti;
        ar[i] += tr;            ai[i] += ti;

        double vr = ai[i + 3], vi = -ar[i + 3];
        ar[i + 3] = ar[i + 1] - vr; ai[i + 3] = ai[i + 1] - vi;
        ar[i + 1] += vr;            ai[i + 1] += vi;
    }

    /* stage 3：距离 4，W = 1, W8^1, -j, W8^3 */
    {
        double tr = ar[4], ti = ai[4];
        ar[4] = ar[0] - tr; ai[4] = ai[0] - ti;
        ar[0] += tr;        ai[0] += ti;

        double vr1 = C1 * (ar[5] + ai[5]);
        double vi1 = C1 * (ai[5] - ar[5]);
        ar[5] = ar[1] - vr1; ai[5] = ai[1] - vi1;
        ar[1] += vr1;        ai[1] += vi1;

        double vr2 = ai[6], vi2 = -ar[6];
        ar[6] = ar[2] - vr2; ai[6] = ai[2] - vi2;
        ar[2] += vr2;        ai[2] += vi2;

        double vr3 = -C1 * (ar[7] - ai[7]);
        double vi3 = -C1 * (ai[7] + ar[7]);
        ar[7] = ar[3] - vr3; ai[7] = ai[3] - vi3;
        ar[3] += vr3;        ai[3] += vi3;
    }

    for (int i = 0; i < 8; i++) {
        out[i] = ar[i];
        out[8 + i] = ai[i];
    }
}
