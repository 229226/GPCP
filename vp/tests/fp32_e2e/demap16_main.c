/* demap16（cgracc 生成的主机桩）端到端对拍：调用 cgracc 为 gpcp_4x4_f32 生成
 * 的 demap16 桩，桩经 HAL 把输入送进 VP fp32 阵列、读回 4 个 LLR，和 C double 参考比。 */
#include <math.h>
#include <stdio.h>

void demap16(const double *in, double *out);

static double sq(double e) { return e * e; }

static void ref(const double in[3], double o[4]) {
    double yr = in[0], yi = in[1], inv = in[2];
    double d0 = sq(yr + 3), d1 = sq(yr + 1), d2 = sq(yr - 1), d3 = sq(yr - 3);
    o[0] = ((d1 < d2 ? d1 : d2) - (d0 < d3 ? d0 : d3)) * inv;
    o[1] = ((d2 < d3 ? d2 : d3) - (d0 < d1 ? d0 : d1)) * inv;
    double e0 = sq(yi + 3), e1 = sq(yi + 1), e2 = sq(yi - 1), e3 = sq(yi - 3);
    o[2] = ((e1 < e2 ? e1 : e2) - (e0 < e3 ? e0 : e3)) * inv;
    o[3] = ((e2 < e3 ? e2 : e3) - (e0 < e1 ? e0 : e1)) * inv;
}

int main(void) {
    const double cases[][3] = {
        {0.5, -1.5, 2.0},  {2.9, 1.0, 0.5},  {-3.2, 3.1, 4.0},
        {0.0, 0.0, 1.0},   {1.0, 2.0, 0.25}, {-1.0, -2.5, 8.0},
        {3.0, -3.0, 0.125}, {0.7, 2.2, 16.0},
    };
    int tests = 0, fails = 0;
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        double out[4] = {0, 0, 0, 0}, exp[4];
        demap16(cases[c], out);
        ref(cases[c], exp);
        for (int i = 0; i < 4; i++) {
            tests++;
            double tol = 1e-4 * (fabs(exp[i]) + 1.0);
            if (fabs(out[i] - exp[i]) > tol) {
                fails++;
                if (fails <= 20)
                    printf("FAIL c%u i%d got=%.6g exp=%.6g\n", c, i, out[i],
                           exp[i]);
            }
        }
    }
    printf("%s: %d tests, %d failures\n", fails ? "FAIL" : "PASS", tests, fails);
    return fails ? 1 : 0;
}