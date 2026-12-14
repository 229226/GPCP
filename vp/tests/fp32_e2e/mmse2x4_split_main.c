/* 2x4 MIMO MMSE（4 接收 × 2 层，子核串联）端到端对拍。 */
#include <math.h>
#include <stdio.h>

void mg(const double *in, double *g);
void mdet(const double *g, double *o);
void mb(const double *in, double *b);
void msolve(const double *in, double *x);

static void ref(const double *in, double *x) {
    double G00=in[16], G11=in[16], G01r=0, G01i=0;
    double b0r=0,b0i=0,b1r=0,b1i=0;
    for (int r=0;r<4;r++){
        double a0r=in[r*4+0],a0i=in[r*4+1],a1r=in[r*4+2],a1i=in[r*4+3];
        G00+=a0r*a0r+a0i*a0i; G11+=a1r*a1r+a1i*a1i;
        G01r+=a0r*a1r+a0i*a1i; G01i+=a0r*a1i-a0i*a1r;
    }
    for (int r=0;r<4;r++){
        double a0r=in[r*4+0],a0i=in[r*4+1],a1r=in[r*4+2],a1i=in[r*4+3];
        double yr=in[16+r*2+0], yi=in[16+r*2+1];
        b0r+=a0r*yr+a0i*yi; b0i+=a0r*yi-a0i*yr;
        b1r+=a1r*yr+a1i*yi; b1i+=a1r*yi-a1i*yr;
    }
    double det=G00*G11-(G01r*G01r+G01i*G01i), inv=1.0/det;
    double ga=-(G01r)*inv, gb=-(G01i)*inv, g11d=G11*inv, g00d=G00*inv;
    x[0]=g11d*b0r+(ga*b1r-gb*b1i);
    x[1]=g11d*b0i+(ga*b1i+gb*b1r);
    x[2]=(ga*b0r+gb*b0i)+g00d*b1r;
    x[3]=(ga*b0i-gb*b0r)+g00d*b1i;
}

int main(void) {
    /* in[25]: h 16 (r*4+{t0r,t0i,t1r,t1i}) + y 8 (r*2+{re,im}) + sigma2 */
    const double cases[][25] = {
        {1,0.2, 0.3,-0.1,  0.15,0.1, 0.9,-0.2,  0.4,0.3, -0.5,0.2,
         1.0,0.5, -0.3,0.7,  0.2,-0.4, 0.6,0.1, 0.5,0.5, -0.5,-0.5, 0.3},
        {0.8,-0.3, -0.2,0.4,  0.25,0.05, 1.1,0.3, -0.4,0.2, 0.6,-0.1,
         -0.6,0.2, 0.9,-0.4,  0.3,0.3, -0.2,0.5, 0.1,-0.6, 0.7,0.2, 0.5},
    };
    int tests=0, fails=0;
    for (unsigned c=0;c<sizeof(cases)/sizeof(cases[0]);c++){
        double h17[17], hy24[24];
        for (int i=0;i<16;i++){ h17[i]=cases[c][i]; hy24[i]=cases[c][i]; }
        h17[16]=cases[c][24];
        for (int i=0;i<8;i++) hy24[16+i]=cases[c][16+i];
        double g[4], d[1], b[4], sin9[9], out[4], exp[4];
        mg(h17, g); mdet(g, d); mb(hy24, b);
        sin9[0]=g[0];sin9[1]=g[1];sin9[2]=g[2];sin9[3]=g[3];sin9[4]=d[0];
        sin9[5]=b[0];sin9[6]=b[1];sin9[7]=b[2];sin9[8]=b[3];
        msolve(sin9, out);
        ref(cases[c], exp);
        for (int i=0;i<4;i++){ tests++; double tol=1e-4*(fabs(exp[i])+1.0);
            if (fabs(out[i]-exp[i])>tol){ fails++; if(fails<=20)
                printf("FAIL c%u i%d got=%.6g exp=%.6g\n",c,i,out[i],exp[i]); } }
    }
    printf("%s: %d tests, %d failures\n", fails?"FAIL":"PASS", tests, fails);
    return fails?1:0;
}