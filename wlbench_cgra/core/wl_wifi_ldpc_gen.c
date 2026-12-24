/* wl_wifi_ldpc_gen —— 通用 WiFi LDPC golden 解码器（基图表 + Z 驱动）。
 *
 * 与宏版 wl_wifi_ldpc.c 的叶核算子逐位一致：
 *   - 分层调度：按基图行块顺序，每层 r=0..Z-1 逐校验行更新；
 *   - PASS1: x = post[col*Z + (r+sh)%Z] - msg，x 钳 ±32000，|x| 求 min1/min2；
 *   - PASS2: m = sign * (kw==idx1 ? min2 : min1) * 3 / 4（整数截断），
 *            post = clip(post + m - old_msg, ±32000)，msg = m；
 *   - msg 自然序 [layer][row*deg + k]，层区间 lbase 按 deg*Z 累加。
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_compat.h"
#include "wl_wifi_ldpc_gen.h"

#define WG_MAX_DEG 24

static inline int32_t wg_clip(int32_t v)
{
    if (v > 32000)
        return 32000;
    if (v < -32000)
        return -32000;
    return v;
}

int wl_wifi_gen_syndrome_ok(const wl_wifi_code_t *c, const uint8_t *cw)
{
    int rb, k, r;
    const int z = c->zc;

    for (rb = 0; rb < c->mb; rb++) {
        const int8_t *row = c->base + rb * c->nb;
        int col[WG_MAX_DEG], sh[WG_MAX_DEG];
        int deg = 0;
        for (k = 0; k < c->nb; k++) {
            int s = row[k];
            if (s >= 0 && deg < WG_MAX_DEG) {
                col[deg] = k * z;
                sh[deg] = s % z;
                deg++;
            }
        }
        for (r = 0; r < z; r++) {
            int par = 0;
            for (k = 0; k < deg; k++) {
                int idx = r + sh[k];
                if (idx >= z)
                    idx -= z;
                par ^= cw[col[k] + idx];
            }
            if (par)
                return 0;
        }
    }
    return 1;
}

int wl_wifi_gen_decode(const wl_wifi_code_t *c, int32_t *llr, int32_t *msg,
                       int max_iter, uint8_t *cw)
{
    int32_t *post = llr;
    const int z = c->zc;
    int iter, v, ok = 0, lbase = 0, li;

    if (max_iter < 1)
        max_iter = 1;

    for (v = 0; v < c->e; v++)
        msg[v] = 0;

    for (iter = 0; iter < max_iter; iter++) {
        lbase = 0;
        for (li = 0; li < c->mb; li++) {
            const int8_t *row = c->base + li * c->nb;
            int col[WG_MAX_DEG], sh[WG_MAX_DEG];
            int deg = 0, k, r;
            for (k = 0; k < c->nb; k++) {
                int s = row[k];
                if (s >= 0 && deg < WG_MAX_DEG) {
                    col[deg] = k * z;
                    sh[deg] = s;        /* 移位值先存原始值 */
                    deg++;
                }
            }
            for (r = 0; r < z; r++) {
                int32_t v2c[WG_MAX_DEG];
                int32_t min1 = 0x7fffffff, min2 = 0x7fffffff;
                int idx1 = -1, sign = 1;
                for (k = 0; k < deg; k++) {
                    int var = col[k] + ((r + sh[k]) % z);
                    int32_t x = post[var] - msg[lbase + r * deg + k];
                    x = wg_clip(x);
                    v2c[k] = x;
                    {
                        int32_t a = x < 0 ? -x : x;
                        if (x < 0)
                            sign = -sign;
                        if (a < min1) {
                            min2 = min1;
                            min1 = a;
                            idx1 = k;
                        } else if (a < min2) {
                            min2 = a;
                        }
                    }
                }
                for (k = 0; k < deg; k++) {
                    int32_t a = (k == idx1) ? min2 : min1;
                    int32_t sg = (v2c[k] < 0) ? -1 : 1;
                    int32_t m = (sign * sg) * ((a * 3) / 4);
                    int var = col[k] + ((r + sh[k]) % z);
                    int32_t old = msg[lbase + r * deg + k];
                    post[var] = wg_clip(post[var] + m - old);
                    msg[lbase + r * deg + k] = m;
                }
            }
            lbase += deg * z;
        }
        for (v = 0; v < c->n; v++)
            cw[v] = (uint8_t)(post[v] < 0);
        if (iter + 1 < max_iter && wl_wifi_gen_syndrome_ok(c, cw)) {
            ok = 1;
            iter++;
            break;
        }
    }
    return ok ? iter : max_iter;
}
