/* 2x4 MIMO MMSE（per-receive 子核 + 主机归并）端到端对拍。 */
#include <math.h>
#include <stdio.h>

void mgr(const double *in, double *o);
void mbr(const double *in, double *o);
void mdet(const double *g, double *o);
void msolve(const double *in, double *x);

int main(void) {
    /* in[25]: h 16 (r*4+{t0r,t0i,t1r,t1i}) + y 8 (r*2+{re,im}) + sigma2 */
    const double cases[][25] = {
        {1,0.2, 0.3,-0.1, 0.15,0.1, 0.9,-0.2, 0.4,0.3, -0.5,0.2,
         1.0,0.5, -0.3,0.7, 0.2,-0.4, 0.6,0.1, 0.5,0.5, -0.5,-0.5, 0.3},
        {0.8,-0.3, -0.2,0.4, 0.25,0.05, 1.1,0.3, -0.4,0.2, 0.6,-0.1,
         -0.6,0.2, 0.9,-0.4, 0.3,0.3, -0.2,0.5, 0.1,-0.6, 0.7,0.2, 0.5},
    };
    int tests=0, fails=0;
    for (unsigned c=0;c<sizeof(cases)/sizeof(cases[0]);c++){
        double G[4]={cases[c][24],cases[c][24],0,0};   /* G00,G11 起 s2 */
        double b[4]={0,0,0,0};
        for (int r=0;r<4;r++){
            double gc[4], bc[4], hr[4]={cases[c][r*4+0],cases[c][r*4+1],cases[c][r*4+2],cases[c][r*4+3]};
            double hyr[6]={hr[0],hr[1],hr[2],hr[3], cases[c][16+r*2+0], cases[c][16+r*2+1]};
            mgr(hr, gc);
            G[0]+=gc[0]; G[1]+=gc[1]; G[2]+=gc[2]; G[3]+=gc[3];
            mbr(hyr, bc);
            b[0]+=bc[0]; b[1]+=bc[1]; b[2]+=bc[2]; b[3]+=bc[3];
        }
        double d[1], sin9[9], out[4];
        mdet(G, d);
        sin9[0]=G[0];sin9[1]=G[1];sin9[2]=G[2];sin9[3]=G[3];sin9[4]=d[0];
        sin9[5]=b[0];sin9[6]=b[1];sin9[7]=b[2];sin9[8]=b[3];
        msolve(sin9, out);

        /* 参考：C double 全算 */
        double G00=cases[c][24],G11=cases[c][24],G01r=0,G01i=0,b0r=0,b0i=0,b1r=0,b1i=0;
        for (int r=0;r<4;r++){
            double a0r=cases[c][r*4+0],a0i=cases[c][r*4+1],a1r=cases[c][r*4+2],a1i=cases[c][r*4+3];
            double yr=cases[c][16+r*2+0], yi=cases[c][16+r*2+1];
            G00+=a0r*a0r+a0i*a0i; G11+=a1r*a1r+a1i*a1i;
            G01r+=a0r*a1r+a0i*a1i; G01i+=a0r*a1i-a0i*a1r;
            b0r+=a0r*yr+a0i*yi; b0i+=a0r*yi-a0i*yr;
            b1r+=a1r*yr+a1i*yi; b1i+=a1r*yi-a1i*yr;
        }
        double det=G00*G11-(G01r*G01r+G01i*G01i), inv=1.0/det;
        double ga=-(G01r)*inv, gb=-(G01i)*inv, g11d=G11*inv, g00d=G00*inv;
        double exp[4];
        exp[0]=g11d*b0r+(ga*b1r-gb*b1i);
        exp[1]=g11d*b0i+(ga*b1i+gb*b1r);
        exp[2]=(ga*b0r+gb*b0i)+g00d*b1r;
        exp[3]=(ga*b0i-gb*b0r)+g00d*b1i;
        for (int i=0;i<4;i++){ tests++; double tol=1e-4*(fabs(exp[i])+1.0);
            if (fabs(out[i]-exp[i])>tol){ fails++; if(fails<=20)
                printf("FAIL c%u i%d got=%.6g exp=%.6g\n",c,i,out[i],exp[i]); } }
    }
    printf("%s: %d tests, %d failures\n", fails?"FAIL":"PASS", tests, fails);
    return fails?1:0;
}