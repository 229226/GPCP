/* mmse2x2（1x2 MRC-MMSE；cgracc 生成的 fp32 主机桩）端到端对拍。 */
#include <math.h>
#include <stdio.h>

void mmse2x2(const double *in, double *out);

static void ref(const double *in, double *out) {
    double h0r = in[0], h0i = in[1], h1r = in[2], h1i = in[3];
    double y0r = in[4], y0i = in[5], y1r = in[6], y1i = in[7];
    double s2 = in[8];
    double G = h0r*h0r + h0i*h0i + h1r*h1r + h1i*h1i + s2;
    double br = h0r*y0r + h0i*y0i + h1r*y1r + h1i*y1i;
    double bi = h0r*y0i - h0i*y0r + h1r*y1i - h1i*y1r;
    out[0] = br / G;
    out[1] = bi / G;
}

int main(void) {
    /* in: h0r h0i h1r h1i y0r y0i y1r y1i sigma2 */
    const double cases[][9] = {
        {1.0, 0.2, 0.3, -0.1, 1.0, 0.5, -0.3, 0.7, 0.1},
        {0.8, -0.3, -0.2, 0.4, -0.6, 0.2, 0.9, -0.4, 0.5},
        {2.0, 0.0, 0.5, 0.5, 1.2, -0.8, 0.4, 0.3, 0.2},
        {1.1, 0.4, 0.2, -0.6, 0.5, 0.5, -0.5, -0.5, 1.0},
    };
    int tests = 0, fails = 0;
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        double out[2] = {0, 0}, exp[2];
        mmse2x2(cases[c], out);
        ref(cases[c], exp);
        for (int i = 0; i < 2; i++) {
            tests++;
            double tol = 1e-4 * (fabs(exp[i]) + 1.0);
            if (fabs(out[i] - exp[i]) > tol) {
                fails++;
                if (fails <= 20)
                    printf("FAIL c%u i%d got=%.6g exp=%.6g\n", c, i, out[i], exp[i]);
            }
        }
    }
    printf("%s: %d tests, %d failures\n", fails ? "FAIL" : "PASS", tests, fails);
    return fails ? 1 : 0;
}