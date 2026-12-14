/* 4x4 复数 MMSE（4 层）——2x2 块 Schur 补，核心求逆/矩阵向量乘跑 fp32 CGRA。
 * CGRA 子核：inv2（2x2 复求逆，调 2 次）、mul2v（2x2·向量，调 4 次）。
 * 主机：Gram G=H^H H+σ²I、b=H^H y、2x2 复矩阵乘与块加减/共轭（廉价标量）。
 * in[41]: H 16 复（(r*4+t)*2+{re,im}）+ y 4 复 + sigma2；out[8]: x 4 复。 */
#include <math.h>
#include <stdio.h>

void inv2(const double *m, double *o);
void mul2v(const double *M, const double *v, double *x);

/* ---- 主机 2x2 复数辅助（m[8] 布局；v[4]） ---- */
static void h_mul22(const double *A, const double *B, double *C) {
    double a0r=A[0],a0i=A[1],a1r=A[2],a1i=A[3],a2r=A[4],a2i=A[5],a3r=A[6],a3i=A[7];
    double b0r=B[0],b0i=B[1],b1r=B[2],b1i=B[3],b2r=B[4],b2i=B[5],b3r=B[6],b3i=B[7];
    C[0]=(a0r*b0r-a0i*b0i)+(a1r*b2r-a1i*b2i); C[1]=(a0r*b0i+a0i*b0r)+(a1r*b2i+a1i*b2r);
    C[2]=(a0r*b1r-a0i*b1i)+(a1r*b3r-a1i*b3i); C[3]=(a0r*b1i+a0i*b1r)+(a1r*b3i+a1i*b3r);
    C[4]=(a2r*b0r-a2i*b0i)+(a3r*b2r-a3i*b2i); C[5]=(a2r*b0i+a2i*b0r)+(a3r*b2i+a3i*b2r);
    C[6]=(a2r*b1r-a2i*b1i)+(a3r*b3r-a3i*b3i); C[7]=(a2r*b1i+a2i*b1r)+(a3r*b3i+a3i*b3r);
}
static void h_inv2(const double *m, double *o) { /* 参考用（double 版） */
    double a00r=m[0],a00i=m[1],a01r=m[2],a01i=m[3],a10r=m[4],a10i=m[5],a11r=m[6],a11i=m[7];
    double p00r=a00r*a11r-a00i*a11i,p00i=a00r*a11i+a00i*a11r;
    double p01r=a01r*a10r-a01i*a10i,p01i=a01r*a10i+a01i*a10r;
    double detr=p00r-p01r,deti=p00i-p01i,d2=detr*detr+deti*deti,ir=detr/d2,ii=-deti/d2;
    o[0]=ir*a11r-ii*a11i;o[1]=ir*a11i+ii*a11r;
    o[2]=ir*(-a01r)-ii*(-a01i);o[3]=ir*(-a01i)+ii*(-a01r);
    o[4]=ir*(-a10r)-ii*(-a10i);o[5]=ir*(-a10i)+ii*(-a10r);
    o[6]=ir*a00r-ii*a00i;o[7]=ir*a00i+ii*a00r;
}
static void h_mul2v(const double *M,const double *v,double *x){
    double m0r=M[0],m0i=M[1],m1r=M[2],m1i=M[3],m2r=M[4],m2i=M[5],m3r=M[6],m3i=M[7];
    double v0r=v[0],v0i=v[1],v1r=v[2],v1i=v[3];
    x[0]=(m0r*v0r-m0i*v0i)+(m1r*v1r-m1i*v1i); x[1]=(m0r*v0i+m0i*v0r)+(m1r*v1i+m1i*v1r);
    x[2]=(m2r*v0r-m2i*v0i)+(m3r*v1r-m3i*v1i); x[3]=(m2r*v0i+m2i*v0r)+(m3r*v1i+m3i*v1r);
}
static void add8(double*o,const double*a,const double*b){for(int i=0;i<8;i++)o[i]=a[i]+b[i];}
static void sub8(double*o,const double*a,const double*b){for(int i=0;i<8;i++)o[i]=a[i]-b[i];}
static void neg8(double*o,const double*a){for(int i=0;i<8;i++)o[i]=-a[i];}
/* conjT 2x2: [a00,a01,a10,a11] -> [conj a00, conj a10, conj a01, conj a11] */
static void conjT8(double*o,const double*a){
    o[0]=a[0];o[1]=-a[1]; o[2]=a[4];o[3]=-a[5]; o[4]=a[2];o[5]=-a[3]; o[6]=a[6];o[7]=-a[7];
}
static void add4(double*o,const double*a,const double*b){for(int i=0;i<4;i++)o[i]=a[i]+b[i];}

/* 从 H/y 构造 G(4x4 复=32)、b(4 复=8) */
static void gram(const double *in, double *G, double *b) {
    double s2 = in[40];
    for (int i=0;i<4;i++) for (int j=0;j<4;j++) {
        double gr=0,gi=0;
        for (int r=0;r<4;r++){
            double hir=in[(r*4+i)*2], hii=in[(r*4+i)*2+1];
            double hjr=in[(r*4+j)*2], hji=in[(r*4+j)*2+1];
            gr += hir*hjr + hii*hji;           /* conj(hi)*hj re */
            gi += hir*hji - hii*hjr;           /* im */
        }
        if (i==j) gr += s2;
        G[(i*4+j)*2]=gr; G[(i*4+j)*2+1]=gi;
    }
    for (int i=0;i<4;i++){
        double br=0,bi=0;
        for (int r=0;r<4;r++){
            double hir=in[(r*4+i)*2], hii=in[(r*4+i)*2+1];
            double yr=in[32+r*2], yi=in[32+r*2+1];
            br += hir*yr + hii*yi;
            bi += hir*yi - hii*yr;
        }
        b[i*2]=br; b[i*2+1]=bi;
    }
}

static void extract(const double*G,const double*b,double*A,double*Bm,double*D,double*b1,double*b2){
    A[0]=G[0];A[1]=G[1];A[2]=G[2];A[3]=G[3];A[4]=G[8];A[5]=G[9];A[6]=G[10];A[7]=G[11];
    Bm[0]=G[4];Bm[1]=G[5];Bm[2]=G[6];Bm[3]=G[7];Bm[4]=G[12];Bm[5]=G[13];Bm[6]=G[14];Bm[7]=G[15];
    D[0]=G[16];D[1]=G[17];D[2]=G[18];D[3]=G[19];D[4]=G[24];D[5]=G[25];D[6]=G[26];D[7]=G[27];
    b1[0]=b[0];b1[1]=b[1];b1[2]=b[2];b1[3]=b[3];
    b2[0]=b[4];b2[1]=b[5];b2[2]=b[6];b2[3]=b[7];
}

/* 用 CGRA 子核(inv2,mul2v) + 主机块运算 求 x=G^-1 b */
static void solve_cgra(const double*A,const double*Bm,const double*D,
                       const double*b1,const double*b2,double*out){
    double Ai[8],Aib[8],BH[8],BHAi[8],S[8],Si[8],M1[8],top[8],TR[8],BL[8];
    double x1a[4],x1b[4],x2a[4],x2b[4],x1[4],x2[4];
    inv2(A,Ai); h_mul22(Ai,Bm,Aib); conjT8(BH,Bm); h_mul22(BH,Ai,BHAi);
    { double t[8]; h_mul22(BH,Aib,t); sub8(S,D,t); }
    inv2(S,Si); h_mul22(Aib,Si,M1); { double t[8]; h_mul22(M1,BHAi,t); add8(top,Ai,t); }
    neg8(TR,M1); conjT8(BL,TR);
    mul2v(top,b1,x1a); mul2v(TR,b2,x1b); add4(x1,x1a,x1b);
    mul2v(BL,b1,x2a); mul2v(Si,b2,x2b); add4(x2,x2a,x2b);
    for(int i=0;i<4;i++){ out[i]=x1[i]; out[4+i]=x2[i]; }
}

/* 参考：全 double 块 Schur */
static void solve_ref(const double*A,const double*Bm,const double*D,
                      const double*b1,const double*b2,double*out){
    double Ai[8],Aib[8],BH[8],BHAi[8],S[8],Si[8],M1[8],top[8],TR[8],BL[8];
    double x1a[4],x1b[4],x2a[4],x2b[4],x1[4],x2[4];
    h_inv2(A,Ai); h_mul22(Ai,Bm,Aib); conjT8(BH,Bm); h_mul22(BH,Ai,BHAi);
    { double t[8]; h_mul22(BH,Aib,t); sub8(S,D,t); }
    h_inv2(S,Si); h_mul22(Aib,Si,M1); { double t[8]; h_mul22(M1,BHAi,t); add8(top,Ai,t); }
    neg8(TR,M1); conjT8(BL,TR);
    h_mul2v(top,b1,x1a); h_mul2v(TR,b2,x1b); add4(x1,x1a,x1b);
    h_mul2v(BL,b1,x2a); h_mul2v(Si,b2,x2b); add4(x2,x2a,x2b);
    for(int i=0;i<4;i++){ out[i]=x1[i]; out[4+i]=x2[i]; }
}

int main(void){
    double cases[2][41];
    /* case0 */
    { double h[32]={1,0.1, 0.2,-0.15, 0.3,0.05, -0.1,0.2,
                    0.15,0.05, 0.9,-0.2, 0.1,0.3, 0.2,-0.1,
                    -0.2,0.1, 0.05,0.2, 1.1,0.0, 0.3,-0.3,
                    0.1,-0.05, 0.2,0.15, -0.1,0.2, 0.8,0.1};
      double y[8]={1.0,0.5, -0.3,0.7, 0.2,-0.4, 0.6,0.1};
      for(int i=0;i<32;i++)cases[0][i]=h[i]; for(int i=0;i<8;i++)cases[0][32+i]=y[i]; cases[0][40]=0.2; }
    /* case1 */
    { double h[32]={0.8,-0.2, 0.1,0.3, -0.2,0.1, 0.3,0.0,
                    0.2,0.1, 1.0,0.1, 0.2,-0.1, -0.2,0.3,
                    0.1,-0.2, 0.2,0.1, 0.7,0.2, 0.1,-0.1,
                    -0.1,0.2, 0.1,-0.2, 0.2,0.1, 0.9,0.0};
      double y[8]={-0.5,0.2, 0.4,0.3, 0.1,-0.6, -0.2,0.5};
      for(int i=0;i<32;i++)cases[1][i]=h[i]; for(int i=0;i<8;i++)cases[1][32+i]=y[i]; cases[1][40]=0.5; }

    int tests=0, fails=0;
    for(int c=0;c<2;c++){
        double G[32],b[8],A[8],Bm[8],D[8],b1[4],b2[4];
        gram(cases[c],G,b); extract(G,b,A,Bm,D,b1,b2);
        double out[8],exp[8];
        solve_cgra(A,Bm,D,b1,b2,out);
        solve_ref(A,Bm,D,b1,b2,exp);
        for(int i=0;i<8;i++){ tests++; double tol=1e-3*(fabs(exp[i])+1.0);
            if(fabs(out[i]-exp[i])>tol){ fails++; if(fails<=20)
                printf("FAIL c%d i%d got=%.6g exp=%.6g\n",c,i,out[i],exp[i]); } }
    }
    printf("%s: %d tests, %d failures\n", fails?"FAIL":"PASS", tests, fails);
    return fails?1:0;
}