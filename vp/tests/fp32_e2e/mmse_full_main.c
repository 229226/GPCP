/* 2x2 复数 MMSE（mmse_full，cgracc 生成的 fp32 主机桩）端到端对拍。 */
#include <math.h>
#include <stdio.h>

void mmse_full(const double *in, double *out);

static void ref(const double *in, double *out) {
    double h00r=in[0],h00i=in[1],h01r=in[2],h01i=in[3];
    double h10r=in[4],h10i=in[5],h11r=in[6],h11i=in[7];
    double y0r=in[8],y0i=in[9],y1r=in[10],y1i=in[11], s2=in[12];
    double G00=h00r*h00r+h00i*h00i+h10r*h10r+h10i*h10i+s2;
    double G11=h01r*h01r+h01i*h01i+h11r*h11r+h11i*h11i+s2;
    double G01r=h00r*h01r+h00i*h01i+h10r*h11r+h10i*h11i;
    double G01i=h00r*h01i-h00i*h01r+h10r*h11i-h10i*h11r;
    double det=G00*G11-(G01r*G01r+G01i*G01i), inv=1.0/det;
    double ga=-(G01r)*inv, gb=-(G01i)*inv;
    double b0r=h00r*y0r+h00i*y0i+h10r*y1r+h10i*y1i;
    double b0i=h00r*y0i-h00i*y0r+h10r*y1i-h10i*y1r;
    double b1r=h01r*y0r+h01i*y0i+h11r*y1r+h11i*y1i;
    double b1i=h01r*y0i-h01i*y0r+h11r*y1i-h11i*y1r;
    double g11d=G11*inv, g00d=G00*inv;
    out[0]=g11d*b0r+(ga*b1r-gb*b1i);
    out[1]=g11d*b0i+(ga*b1i+gb*b1r);
    out[2]=(ga*b0r+gb*b0i)+g00d*b1r;
    out[3]=(ga*b0i-gb*b0r)+g00d*b1i;
}

int main(void) {
    const double cases[][13] = {
        {1.0,0.2,0.3,-0.1,0.15,0.1,0.9,-0.2, 1.0,0.5,-0.3,0.7, 0.1},
        {0.8,-0.3,-0.2,0.4,0.25,0.05,1.1,0.3, -0.6,0.2,0.9,-0.4, 0.5},
        {2.0,0.0,0.5,0.5,-0.5,0.5,1.5,0.0, 1.2,-0.8,0.4,0.3, 0.2},
        {1.1,0.4,0.2,-0.6,0.3,0.2,0.7,0.1, 0.5,0.5,-0.5,-0.5, 1.0},
    };
    int tests=0, fails=0;
    for (unsigned c=0;c<sizeof(cases)/sizeof(cases[0]);c++){
        double out[4]={0,0,0,0}, exp[4];
        mmse_full(cases[c], out); ref(cases[c], exp);
        for (int i=0;i<4;i++){ tests++; double tol=1e-4*(fabs(exp[i])+1.0);
            if (fabs(out[i]-exp[i])>tol){ fails++; if(fails<=20)
                printf("FAIL c%u i%d got=%.6g exp=%.6g\n",c,i,out[i],exp[i]); } }
    }
    printf("%s: %d tests, %d failures\n", fails?"FAIL":"PASS", tests, fails);
    return fails?1:0;
}