/* FIR：4 组 × 3 tap，x 侧步长 2（多 tap + stride 验证） */
void fir4(const double *h, const double *x, double *out) {
    double acc = 0.0;
    int p = 0;
    for (int i = 0; i < 4; i++) {
        for (int k = 0; k < 3; k++) {
            acc += h[k] * x[p];
            p += 2;
        }
    }
    out[0] = acc;
}
