/* 2x2 复数 MMSE —— 拆成 4 个可下沉 fp32 子核，主机顺序串联。
 * 目的：规避单核共享值过多导致的寄存器/切段不收敛（"资源不够就切细"）。
 *   mmse_g     : H(8)+sigma2 -> G00,G11,G01r,G01i       (G=H^H H+sigma2 I)
 *   mmse_det   : G(4) -> det = G00*G11 - |G01|^2
 *   mmse_b     : H(8)+y(4) -> b0r,b0i,b1r,b1i           (b=H^H y)
 *   mmse_solve : G00,G11,G01r,G01i,det,b(4) -> x0,x1 (复) (x=G^-1 b)
 * 每个子核都是小直线图，可单段编译。 */

void mmse_g(const double *h, double *g) {
    double h00r = h[0], h00i = h[1], h01r = h[2], h01i = h[3];
    double h10r = h[4], h10i = h[5], h11r = h[6], h11i = h[7];
    double s2 = h[8];
    g[0] = h00r * h00r + h00i * h00i + h10r * h10r + h10i * h10i + s2;
    g[1] = h01r * h01r + h01i * h01i + h11r * h11r + h11i * h11i + s2;
    g[2] = h00r * h01r + h00i * h01i + h10r * h11r + h10i * h11i;
    g[3] = h00r * h01i - h00i * h01r + h10r * h11i - h10i * h11r;
}

void mmse_det(const double *g, double *o) {
    o[0] = g[0] * g[1] - (g[2] * g[2] + g[3] * g[3]);
}

void mmse_b(const double *hy, double *b) {
    double h00r = hy[0], h00i = hy[1], h01r = hy[2], h01i = hy[3];
    double h10r = hy[4], h10i = hy[5], h11r = hy[6], h11i = hy[7];
    double y0r = hy[8], y0i = hy[9], y1r = hy[10], y1i = hy[11];
    b[0] = h00r * y0r + h00i * y0i + h10r * y1r + h10i * y1i;
    b[1] = h00r * y0i - h00i * y0r + h10r * y1i - h10i * y1r;
    b[2] = h01r * y0r + h01i * y0i + h11r * y1r + h11i * y1i;
    b[3] = h01r * y0i - h01i * y0r + h11r * y1i - h11i * y1r;
}

void mmse_solve(const double *in, double *x) {
    double G00 = in[0], G11 = in[1], G01r = in[2], G01i = in[3], det = in[4];
    double b0r = in[5], b0i = in[6], b1r = in[7], b1i = in[8];
    double inv = 1.0 / det;
    double ga = -(G01r) * inv, gb = -(G01i) * inv;
    double g11d = G11 * inv, g00d = G00 * inv;
    x[0] = g11d * b0r + (ga * b1r - gb * b1i);
    x[1] = g11d * b0i + (ga * b1i + gb * b1r);
    x[2] = (ga * b0r + gb * b0i) + g00d * b1r;
    x[3] = (ga * b0i - gb * b0r) + g00d * b1i;
}