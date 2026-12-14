/* 4x4 复数 MMSE 的 2x2 块核心算子（fp32 CGRA 下沉）。
 * 复数 2x2 矩阵布局 m[8]: a00(r,i), a01(r,i), a10(r,i), a11(r,i)。
 * 复数 2 向量 v[4]: v0(r,i), v1(r,i)。
 *   inv2(m)->o   : 2x2 复数求逆（最重算子，含复数除法）
 *   mul2v(M,v)->x: 2x2 复数矩阵乘向量
 * 全展开无循环，纯 fp32。主机负责 Gram、块加减/共轭与 2x2 复矩阵乘（廉价标量）。 */

void inv2(const double *m, double *o) {
    double a00r=m[0],a00i=m[1],a01r=m[2],a01i=m[3];
    double a10r=m[4],a10i=m[5],a11r=m[6],a11i=m[7];
    double p00r = a00r*a11r - a00i*a11i, p00i = a00r*a11i + a00i*a11r;
    double p01r = a01r*a10r - a01i*a10i, p01i = a01r*a10i + a01i*a10r;
    double detr = p00r - p01r, deti = p00i - p01i;
    double d2 = detr*detr + deti*deti;
    double ir = detr/d2, ii = -deti/d2;
    o[0] = ir*a11r - ii*a11i;  o[1] = ir*a11i + ii*a11r;
    o[2] = ir*(-a01r) - ii*(-a01i); o[3] = ir*(-a01i) + ii*(-a01r);
    o[4] = ir*(-a10r) - ii*(-a10i); o[5] = ir*(-a10i) + ii*(-a10r);
    o[6] = ir*a00r - ii*a00i;  o[7] = ir*a00i + ii*a00r;
}

void mul2v(const double *M, const double *v, double *x) {
    double m0r=M[0],m0i=M[1],m1r=M[2],m1i=M[3],m2r=M[4],m2i=M[5],m3r=M[6],m3i=M[7];
    double v0r=v[0],v0i=v[1],v1r=v[2],v1i=v[3];
    x[0] = (m0r*v0r-m0i*v0i) + (m1r*v1r-m1i*v1i);
    x[1] = (m0r*v0i+m0i*v0r) + (m1r*v1i+m1i*v1r);
    x[2] = (m2r*v0r-m2i*v0i) + (m3r*v1r-m3i*v1i);
    x[3] = (m2r*v0i+m2i*v0r) + (m3r*v1i+m3i*v1r);
}