/* 1x2 MRC-MMSE 合并叶核（fp32 CGRA 下沉演示，单流 MIMO 均衡）。
 * 输入 in[9]：h0,h1 复数（r/i）、y0,y1 复数（r/i）、sigma2。
 *   G = |h0|^2 + |h1|^2 + sigma2（实数）
 *   b = conj(h0)*y0 + conj(h1)*y1（复数）
 *   x = b / G（复数除以实数）
 * 输出 out[2]：x 的实/虚部。全展开、无循环，含真实复数乘加与除法。 */
void mmse2x2(const double *in, double *out) {
    double h0r = in[0], h0i = in[1], h1r = in[2], h1i = in[3];
    double y0r = in[4], y0i = in[5], y1r = in[6], y1i = in[7];
    double s2 = in[8];

    double G = h0r * h0r + h0i * h0i + h1r * h1r + h1i * h1i + s2;
    double br = h0r * y0r + h0i * y0i + h1r * y1r + h1i * y1i;
    double bi = h0r * y0i - h0i * y0r + h1r * y1i - h1i * y1r;
    double inv = 1.0 / G;
    out[0] = br * inv;
    out[1] = bi * inv;
}