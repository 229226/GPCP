/* 段 5 均衡 core 的可编译子集：复数乘 + 功率和。
 *
 * 这是 cgracc 能接受的形态：所有乘法操作数都是 Q16 输入（区间由 cases 给出），
 * 没有嵌套乘法、没有除法、循环上界是常量。
 * 倒数/去偏等标量部分留在主机侧（每符号一次，代价小）。
 */
#define NMAX 24
typedef int fx_t;

void eq_llr_kernel(
    const fx_t *h_re, const fx_t *h_im,
    const fx_t *g_re, const fx_t *g_im,
    fx_t *eq_re, fx_t *eq_im,
    fx_t *pow_sum)
{
    int i;
    fx_t acc = 0;
    for (i = 0; i < NMAX; i++) {
        fx_t hr = h_re[i] >> 8;     /* Q24 -> Q16 */
        fx_t hi = h_im[i] >> 8;
        fx_t gr = g_re[i] >> 8;
        fx_t gi = g_im[i] >> 8;
        /* eq = conj(h) * g，Q16 乘 */
        fx_t er = hr * gr + hi * gi;
        fx_t ei = hr * gi - hi * gr;
        eq_re[i] = er;
        eq_im[i] = ei;
        acc += hr * hr + hi * hi;   /* |h|^2 之和 */
    }
    *pow_sum = acc;
}
