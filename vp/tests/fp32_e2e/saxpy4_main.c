/* fp32 端到端对拍驱动（M5）：调 cgracc 生成的 saxpy4 主机桩（host_stubs.c），
 * 后者经 cgracc_target_* HAL（由 gpcp_vp.cpp 提供）把数据送进 VP fp32 阵列。
 * 结果与 C float 语义逐元素近等比较。 */
#include <math.h>
#include <stdio.h>

void saxpy4(const double *a, const double *b, double *out);

static int near_f(float got, float ref) {
    return fabsf(got - ref) <= 1e-5f * (fabsf(ref) + 1.0f);
}

int main(void) {
    const double A[4][4] = {
        {3.0, 0.5, 7.25, -2.0},
        {1e-3, 2.5, 0.0, 4.0},
        {123.4, -7.25, 0.1, 1.0},
        {1e6, -1e-6, 3.5, 9.0},
    };
    const double B[4][4] = {
        {1.0, 2.0, -3.0, 0.5},
        {5.0, -0.25, 7.0, 0.125},
        {2.0, 4.0, -8.0, 16.0},
        {3.0, 7.0, 1e-6, 0.25},
    };

    int tests = 0, fails = 0;
    for (int r = 0; r < 4; r++) {
        double out[4] = {0, 0, 0, 0};
        saxpy4(A[r], B[r], out);
        float ex[4] = {
            (float)(A[r][0] + B[r][0]),
            (float)(A[r][1] * B[r][1]),
            (float)(A[r][2] - B[r][2]),
            (float)(A[r][3] / B[r][3]),
        };
        for (int i = 0; i < 4; i++) {
            tests++;
            if (!near_f((float)out[i], ex[i])) {
                fails++;
                if (fails <= 20)
                    printf("FAIL r%d i%d got=%.9g exp=%.9g\n", r, i, out[i],
                           (double)ex[i]);
            }
        }
    }
    printf("%s: %d tests, %d failures\n", fails ? "FAIL" : "PASS", tests, fails);
    return fails ? 1 : 0;
}