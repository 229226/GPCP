/* fp32 CGRA QAM16 max-log LLR 叶核（指针入参版，贴近真实内核）。
 * 输入 in[0..2]=yr,yi,inv_s2（1/sigma2）；输出 out[0..3]=I/Q 两轴各 2 个 LLR。
 * 纯标量、无循环/无下标，使前端可降为 fp32 直线代码。 */
static double sq(double e) { return e * e; }

void demap16(const double *in, double *out) {
    double yr = in[0], yi = in[1], inv = in[2];

    double d0 = sq(yr + 3.0), d1 = sq(yr + 1.0);
    double d2 = sq(yr - 1.0), d3 = sq(yr - 3.0);
    out[0] = (d1 < d2 ? d1 : d2) - (d0 < d3 ? d0 : d3);
    out[1] = (d2 < d3 ? d2 : d3) - (d0 < d1 ? d0 : d1);
    out[0] = out[0] * inv;
    out[1] = out[1] * inv;

    double e0 = sq(yi + 3.0), e1 = sq(yi + 1.0);
    double e2 = sq(yi - 1.0), e3 = sq(yi - 3.0);
    out[2] = (e1 < e2 ? e1 : e2) - (e0 < e3 ? e0 : e3);
    out[3] = (e2 < e3 ? e2 : e3) - (e0 < e1 ? e0 : e1);
    out[2] = out[2] * inv;
    out[3] = out[3] * inv;
}