/* 合并版：96 子载波一次调用。
 * 关键设计：4 个输入数组（h_re/h_im/g_re/g_im）合并成 1 个交错数组 hg，
 * 避免 cgracc 的段间 spad 中转区爆掉（4 个输入区会占满 64 字中转区）。
 * 布局：hg[0..191] = h_re/h_im 交错，hg[192..383] = g_re/g_im 交错。
 */
#define NMAX 96
typedef int fx_t;

void eq_llr_kernel(const fx_t *hg, fx_t *out)
{
    int i;
    for (i = 0; i < NMAX; i++) {
        fx_t hr = hg[2*i] >> 8;
        fx_t hi = hg[2*i+1] >> 8;
        fx_t gr = hg[2*NMAX+2*i] >> 8;
        fx_t gi = hg[2*NMAX+2*i+1] >> 8;
        out[i] = hr * gr + hi * gi;
    }
}
