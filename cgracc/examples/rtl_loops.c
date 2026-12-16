/* RTL 端到端回归三例合集：单链归约 / 双累加器 / FIR 多 tap+步长。
 * 与 dot8.c/dot2.c/fir4.c 各自的内核同义，放到一个文件是为了让
 * compile-c --auto 一次产出 kernels.h + host_stubs.c，一个 Verilator
 * 驱动（GPCP_RTL/sim/tiled/tb_kernel.cpp）就能把三类循环循环体都跑一遍。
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
