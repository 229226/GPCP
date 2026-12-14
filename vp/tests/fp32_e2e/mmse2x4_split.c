/* 2x4 MIMO MMSE（4 接收天线 × 2 层）——子核串联（更高接收维的 MMSE）。
 * H 为 4x2 复数：h[r][t]，r=0..3,t=0..1，in 布局 r*4+{t0r,t0i,t1r,t1i}。
 *   G = H^H H + sigma2 I（2x2 Hermitian），b = H^H y（2 复），x = G^-1 b。
 * 子核：mg(H+σ²→G) → mdet(G→det) → mb(H,y→b) → msolve(G,det,b→x)。
 * 每核都是小直线图，可单段编译。 */
void mg(const double *in, double *g) {
    double s2 = in[16];
    double G00 = s2, G11 = s2, G01r = 0.0, G01i = 0.0;
    for (int r = 0; r < 4; r++) {
        double a0r = in[r*4+0], a0i = in[r*4+1], a1r = in[r*4+2], a1i = in[r*4+3];
        G00 = G00 + a0r*a0r + a0i*a0i;
        G11 = G11 + a1r*a1r + a1i*a1i;
        G01r = G01r + a0r*a1r + a0i*a1i;
        G01i = G01i + a0r*a1i - a0i*a1r;
    }
    g[0] = G00; g[1] = G11; g[2] = G01r; g[3] = G01i;
}

void mdet(const double *g, double *o) {
    o[0] = g[0]*g[1] - (g[2]*g[2] + g[3]*g[3]);
}

void mb(const double *in, double *b) {
    /* in[24] = h16 + y8（y[r] 在 in[16 + r*2 + {re,im}]） */
    double b0r=0.0,b0i=0.0,b1r=0.0,b1i=0.0;
    for (int r = 0; r < 4; r++) {
        double a0r = in[r*4+0], a0i = in[r*4+1], a1r = in[r*4+2], a1i = in[r*4+3];
        double yr = in[16 + r*2 + 0], yi = in[16 + r*2 + 1];
        b0r = b0r + a0r*yr + a0i*yi;
        b0i = b0i + a0r*yi - a0i*yr;
        b1r = b1r + a1r*yr + a1i*yi;
        b1i = b1i + a1r*yi - a1i*yr;
    }
    b[0]=b0r; b[1]=b0i; b[2]=b1r; b[3]=b1i;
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