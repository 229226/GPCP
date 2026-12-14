/* 2x4 MIMO MMSE —— 每接收项拆成 tiny 子核，主机归并（降高维的"切到底"）。
 *   mgr(h[r] 4) -> 该项对 G00,G11,G01r,G01i 的贡献
 *   mbr(h[r] 4, y[r] 2) -> 该项对 b0r,b0i,b1r,b1i 的贡献
 *   mdet / msolve 复用 2x2 求逆
 * 每个子核极小，必然单段编译；主机只对 4 项做标量相加。 */
void mgr(const double *in, double *o) {
    double h0r = in[0], h0i = in[1], h1r = in[2], h1i = in[3];
    o[0] = h0r*h0r + h0i*h0i;
    o[1] = h1r*h1r + h1i*h1i;
    o[2] = h0r*h1r + h0i*h1i;
    o[3] = h0r*h1i - h0i*h1r;
}

void mbr(const double *in, double *o) {
    double h0r = in[0], h0i = in[1], h1r = in[2], h1i = in[3];
    double yr = in[4], yi = in[5];
    o[0] = h0r*yr + h0i*yi;
    o[1] = h0r*yi - h0i*yr;
    o[2] = h1r*yr + h1i*yi;
    o[3] = h1r*yi - h1i*yr;
}

void mdet(const double *g, double *o) {
    o[0] = g[0]*g[1] - (g[2]*g[2] + g[3]*g[3]);
}

void msolve(const double *in, double *x) {
    double G00=in[0],G11=in[1],G01r=in[2],G01i=in[3],det=in[4];
    double b0r=in[5],b0i=in[6],b1r=in[7],b1i=in[8];
    double inv=1.0/det, ga=-(G01r)*inv, gb=-(G01i)*inv;
    double g11d=G11*inv, g00d=G00*inv;
    x[0]=g11d*b0r+(ga*b1r-gb*b1i);
    x[1]=g11d*b0i+(ga*b1i+gb*b1r);
    x[2]=(ga*b0r+gb*b0i)+g00d*b1r;
    x[3]=(ga*b0i-gb*b0r)+g00d*b1i;
}