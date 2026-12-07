/* 8 点内积：固定次数的循环，用于验证编译器对循环的处理。
 * 循环由前端展开（#pragma unroll），万一下游只吃直线代码也不会被卡住。
 */
void dot8(const double *a, const double *b, double *out) {
    double acc = 0.0;
#pragma unroll
    for (int i = 0; i < 8; i++) {
        acc += a[i] * b[i];
    }
    out[0] = acc;
}

/* 同一段代码，不带 unroll pragma：用来观察 clang -O1 是否会自动展开。 */
void dot8_plain(const double *a, const double *b, double *out) {
    double acc = 0.0;
    for (int i = 0; i < 8; i++) {
        acc += a[i] * b[i];
    }
    out[0] = acc;
}

/* 64 次：观察 clang 的自动展开阈值在哪里。 */
void dot64(const double *a, const double *b, double *out) {
    double acc = 0.0;
    for (int i = 0; i < 64; i++) {
        acc += a[i] * b[i];
    }
    out[0] = acc;
}

/* 带 if/else 的内核：验证条件执行（静态微码没有分支）。 */
void clamp_pos(const double *in, double *out) {
    for (int i = 0; i < 8; i++) {
        double x = in[i];
        out[i] = (x > 0.0) ? x : 0.0;
    }
}

/* 相等判断：验证 oeq/one（零检测）。 */
void eq_test(const double *a, const double *b, double *out) {
    for (int i = 0; i < 4; i++) {
        out[i] = (a[i] == b[i]) ? 1.0 : 0.0;
    }
}

/* 256 点内积：展开后关键路径超过一次 run 的 512 拍，用来验证自动切段（M5）。 */
void dot256(const double *a, const double *b, double *out) {
    double acc = 0.0;
#pragma unroll
    for (int i = 0; i < 256; i++) {
        acc += a[i] * b[i];
    }
    out[0] = acc;
}
