/* 双累加器：out[0]=Σa·b, out[1]=Σc·d —— 验证多归约链卷回 */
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
