/* RTL 端到端回归内核合集：单链归约 / 双累加器 / FIR 多 tap+步长 /
 * 不同 trip 双链 / 常数操作数+Q 缩放 / 4 链寄存器压力拆 phase。
 * 与 dot8.c/dot2.c/fir4.c 各自的内核同义，放到一个文件是为了让
 * compile-c --auto 一次产出 kernels.h + host_stubs.c，一个 Verilator
 * 驱动（GPCP_RTL/sim/tiled/tb_kernel.cpp）就能把各类循环体都跑一遍。
 */
void dot8_plain(const double *a, const double *b, double *out) {
    double acc = 0.0;
    for (int i = 0; i < 8; i++) {
        acc += a[i] * b[i];
    }
    out[0] = acc;
}

void dot2(const double *a, const double *b, const double *c, const double *d,
          double *out) {
    double s = 0.0, t = 0.0;
    for (int i = 0; i < 4; i++) {
        s += a[i] * b[i];
        t += c[i] * d[i];
    }
    out[0] = s;
    out[1] = t;
}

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

/* 不同 trip 的两条独立链：dot4 与 dot8 分两个 phase 顺序执行。 */
void twotrip(const double *a, const double *b, const double *c,
             const double *d, double *out) {
    double s = 0.0, t = 0.0;
    for (int i = 0; i < 4; i++) s += a[i] * b[i];
    for (int i = 0; i < 8; i++) t += c[i] * d[i];
    out[0] = s;
    out[1] = t;
}

/* 常数乘数操作数（invariant 流，不占指针槽）+ Q 尾缩放：
 * 链 A = dot4，链 B = Σ x[i]*3.0（trip 8）。 */
void mixc(const double *a, const double *b, const double *x, double *out) {
    double s = 0.0, t = 0.0;
    for (int i = 0; i < 4; i++) s += a[i] * b[i];
    for (int i = 0; i < 8; i++) t += x[i] * 3.0;
    out[0] = s;
    out[1] = t;
}

/* 4 条同 trip 独立链（矩阵向量乘）：单 PE 寄存器放不下 4 链，
 * 规划器按寄存器压力自动拆成 2+2 两个 phase。 */
void matvec4(const double *m, const double *x, double *y) {
    for (int i = 0; i < 4; i++) {
        double s = 0.0;
        for (int k = 0; k < 4; k++) s += m[i * 4 + k] * x[k];
        y[i] = s;
    }
}
