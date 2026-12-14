/* 2x2 复数 MMSE 合并叶核（高维 MMSE，fp32 CGRA 下沉目标）。
 * in[13]：H=[[h00,h01],[h10,h11]] 复（8）、y0,y1 复（4）、sigma2（1）。
 * out[4]：x=G^-1 b 的 x0,x1（复）。
 * G=H^H H+sigma2 I（2x2 Hermitian），b=H^H y；2x2 复数矩阵求逆（含 det 除法）。
 * 全展开、无循环；共享值多，靠细切段编译。 */
void mmse_full(const double *in, double *out) {
    double h00r = in[0], h00i = in[1], h01r = in[2], h01i = in[3];
    double h10r = in[4], h10i = in[5], h11r = in[6], h11i = in[7];
    double y0r = in[8], y0i = in[9], y1r = in[10], y1i = in[11];
    double s2 = in[12];

    double G00 = h00r * h00r + h00i * h00i + h10r * h10r + h10i * h10i + s2;
    double G11 = h01r * h01r + h01i * h01i + h11r * h11r + h11i * h11i + s2;
    double G01r = h00r * h01r + h00i * h01i + h10r * h11r + h10i * h11i;
    double G01i = h00r * h01i - h00i * h01r + h10r * h11i - h10i * h11r;
    double det = G00 * G11 - (G01r * G01r + G01i * G01i);
    double inv = 1.0 / det;
    double ga = -(G01r) * inv;   /* G^-1[0][1] = ga + i gb */
    double gb = -(G01i) * inv;

    double b0r = h00r * y0r + h00i * y0i + h10r * y1r + h10i * y1i;
    double b0i = h00r * y0i - h00i * y0r + h10r * y1i - h10i * y1r;
    double b1r = h01r * y0r + h01i * y0i + h11r * y1r + h11i * y1i;
    double b1i = h01r * y0i - h01i * y0r + h11r * y1i - h11i * y1r;

    double g11d = G11 * inv, g00d = G00 * inv;
    out[0] = g11d * b0r + (ga * b1r - gb * b1i);
    out[1] = g11d * b0i + (ga * b1i + gb * b1r);
    out[2] = (ga * b0r + gb * b0i) + g00d * b1r;
    out[3] = (ga * b0i - gb * b0r) + g00d * b1i;
}