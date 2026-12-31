/* 生成物：cgracc.layout 从 `wlbench_cgra/core/wl_tslice.c` 的 `wl_tslice_fft8_tw` 自动生成布局变体（8..15 → 64..71）。
 * 勿手改；重生成：
 *   python3 -m cgracc.layout --src wlbench_cgra/core/wl_tslice.c --func wl_tslice_fft8_tw --name wl_tslice_fft8_tw_b1 --map "8-15:+56" --out <此文件>
 */
void wl_tslice_fft8_tw_b1(int32_t *data)
{
    int32_t ur, ui, vr, vi, dr, di;
    int32_t or0, oi0, or1, oi1, or2, oi2, or3, oi3;
    int32_t or4, oi4, or5, oi5, or6, oi6, or7, oi7;

    /* 第 1 级：len=8，蝶形对 (n, n+4)，输出各 /2 */
    ur = data[0]; ui = data[64]; vr = data[4]; vi = data[68];
    data[0] = (ur + vr) >> 1; data[64] = (ui + vi) >> 1;
    data[4] = (ur - vr) >> 1; data[68] = (ui - vi) >> 1;

    ur = data[1]; ui = data[65]; vr = data[5]; vi = data[69];
    data[1] = (ur + vr) >> 1; data[65] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[5] = (dr * 11585 + di * 11585) >> 15;
    data[69] = (di * 11585 - dr * 11585) >> 15;

    ur = data[2]; ui = data[66]; vr = data[6]; vi = data[70];
    data[2] = (ur + vr) >> 1; data[66] = (ui + vi) >> 1;
    data[6] = (ui - vi) >> 1; data[70] = (vr - ur) >> 1;

    ur = data[3]; ui = data[67]; vr = data[7]; vi = data[71];
    data[3] = (ur + vr) >> 1; data[67] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[7] = (di * 11585 - dr * 11585) >> 15;
    data[71] = (-(dr * 11585 + di * 11585)) >> 15;

    /* 第 2 级：len=4 */
    ur = data[0]; ui = data[64]; vr = data[2]; vi = data[66];
    data[0] = (ur + vr) >> 1; data[64] = (ui + vi) >> 1;
    data[2] = (ur - vr) >> 1; data[66] = (ui - vi) >> 1;
    ur = data[1]; ui = data[65]; vr = data[3]; vi = data[67];
    data[1] = (ur + vr) >> 1; data[65] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[3] = di >> 1; data[67] = (-dr) >> 1;

    ur = data[4]; ui = data[68]; vr = data[6]; vi = data[70];
    data[4] = (ur + vr) >> 1; data[68] = (ui + vi) >> 1;
    data[6] = (ur - vr) >> 1; data[70] = (ui - vi) >> 1;
    ur = data[5]; ui = data[69]; vr = data[7]; vi = data[71];
    data[5] = (ur + vr) >> 1; data[69] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[7] = di >> 1; data[71] = (-dr) >> 1;

    /* 第 3 级：len=2，输出按自然序 */
    ur = data[0]; ui = data[64]; vr = data[1]; vi = data[65];
    or0 = (ur + vr) >> 1; oi0 = (ui + vi) >> 1;
    or4 = (ur - vr) >> 1; oi4 = (ui - vi) >> 1;

    ur = data[2]; ui = data[66]; vr = data[3]; vi = data[67];
    or2 = (ur + vr) >> 1; oi2 = (ui + vi) >> 1;
    or6 = (ur - vr) >> 1; oi6 = (ui - vi) >> 1;

    ur = data[4]; ui = data[68]; vr = data[5]; vi = data[69];
    or1 = (ur + vr) >> 1; oi1 = (ui + vi) >> 1;
    or5 = (ur - vr) >> 1; oi5 = (ui - vi) >> 1;

    ur = data[6]; ui = data[70]; vr = data[7]; vi = data[71];
    or3 = (ur + vr) >> 1; oi3 = (ui + vi) >> 1;
    or7 = (ur - vr) >> 1; oi7 = (ui - vi) >> 1;

#define TW8_STORE(k, xr, xi) do {                                            \
        int32_t wr_ = data[16 + (k)];                                        \
        int32_t wi_ = data[24 + (k)];                                        \
        int32_t zr_ = (xr), zi_ = (xi);                                      \
        data[(k)] = (zr_ * wr_ - zi_ * wi_ + 16384) >> 15;                   \
        data[64 + (k)] = (zr_ * wi_ + zi_ * wr_ + 16384) >> 15;               \
    } while (0)
    TW8_STORE(0, or0, oi0);
    TW8_STORE(1, or1, oi1);
    TW8_STORE(2, or2, oi2);
    TW8_STORE(3, or3, oi3);
    TW8_STORE(4, or4, oi4);
    TW8_STORE(5, or5, oi5);
    TW8_STORE(6, or6, oi6);
    TW8_STORE(7, or7, oi7);
#undef TW8_STORE
}
/* 生成物：cgracc.layout 从 `wlbench_cgra/core/wl_tslice.c` 的 `wl_tslice_fft4x2` 自动生成布局变体（0..7 → 8..15, 8..15 → 72..79, 16..23 → 0..7, 24..31 → 64..71）。
 * 勿手改；重生成：
 *   python3 -m cgracc.layout --src wlbench_cgra/core/wl_tslice.c --func wl_tslice_fft4x2 --name wl_tslice_fft4x2_b1 --map "0-7:+8,8-15:+64,16-23:-16,24-31:+40" --out <此文件>
 */
void wl_tslice_fft4x2_b1(int32_t *data)
{
    int32_t ar0 = (data[0] + 16) >> 5, ar1 = (data[1] + 16) >> 5;
    int32_t ar2 = (data[2] + 16) >> 5, ar3 = (data[3] + 16) >> 5;
    int32_t br0 = (data[4] + 16) >> 5, br1 = (data[5] + 16) >> 5;
    int32_t br2 = (data[6] + 16) >> 5, br3 = (data[7] + 16) >> 5;
    int32_t ai0 = (data[64] + 16) >> 5, ai1 = (data[65] + 16) >> 5;
    int32_t ai2 = (data[66] + 16) >> 5, ai3 = (data[67] + 16) >> 5;
    int32_t bi0 = (data[68] + 16) >> 5, bi1 = (data[69] + 16) >> 5;
    int32_t bi2 = (data[70] + 16) >> 5, bi3 = (data[71] + 16) >> 5;
    int32_t t0r, t0i, t1r, t1i, t2r, t2i, t3r, t3i;
    int32_t a0r, a0i, a1r, a1i, a2r, a2i, a3r, a3i;
    int32_t b0r, b0i, b1r, b1i, b2r, b2i, b3r, b3i;

    t0r = ar0 + ar2; t0i = ai0 + ai2;
    t1r = ar0 - ar2; t1i = ai0 - ai2;
    t2r = ar1 + ar3; t2i = ai1 + ai3;
    t3r = ar1 - ar3; t3i = ai1 - ai3;
    a0r = (t0r + t2r) >> 2; a0i = (t0i + t2i) >> 2;
    a1r = (t1r + t3i) >> 2; a1i = (t1i - t3r) >> 2;
    a2r = (t0r - t2r) >> 2; a2i = (t0i - t2i) >> 2;
    a3r = (t1r - t3i) >> 2; a3i = (t1i + t3r) >> 2;

    t0r = br0 + br2; t0i = bi0 + bi2;
    t1r = br0 - br2; t1i = bi0 - bi2;
    t2r = br1 + br3; t2i = bi1 + bi3;
    t3r = br1 - br3; t3i = bi1 - bi3;
    b0r = (t0r + t2r) >> 2; b0i = (t0i + t2i) >> 2;
    b1r = (t1r + t3i) >> 2; b1i = (t1i - t3r) >> 2;
    b2r = (t0r - t2r) >> 2; b2i = (t0i - t2i) >> 2;
    b3r = (t1r - t3i) >> 2; b3i = (t1i + t3r) >> 2;

    data[8] = a0r; data[9] = a1r; data[10] = a2r; data[11] = a3r;
    data[12] = b0r; data[13] = b1r; data[14] = b2r; data[15] = b3r;
    data[72] = a0i; data[73] = a1i; data[74] = a2i; data[75] = a3i;
    data[76] = b0i; data[77] = b1i; data[78] = b2i; data[79] = b3i;
}
/* 生成物：cgracc.layout 从 `wlbench_cgra/core/wl_tslice.c` 的 `wl_tslice_cmul16x8` 自动生成布局变体（0..7 → 8..15, 8..15 → 72..79, 16..23 → 0..7, 24..31 → 64..71）。
 * 勿手改；重生成：
 *   python3 -m cgracc.layout --src wlbench_cgra/core/wl_tslice.c --func wl_tslice_cmul16x8 --name wl_tslice_cmul16x8_b1 --map "0-7:+8,8-15:+64,16-23:-16,24-31:+40" --out <此文件>
 */
void wl_tslice_cmul16x8_b1(int32_t *data)
{
    int i;
    for (i = 0; i < 8; i++) {
        int32_t zr = data[8 + i], zi = data[72 + i];
        int32_t wr = data[0 + i], wi = data[64 + i];
        data[8 + i]     = (zr * wr - zi * wi + 16384) >> 15;
        data[72 + i] = (zr * wi + zi * wr + 16384) >> 15;
    }
}
/* 生成物：cgracc.layout 从 `wlbench_cgra/core/wl_tslice.c` 的 `wl_tslice_fft8_tw` 自动生成布局变体（8..15 → 64..71, 16..23 → 8..15, 24..31 → 72..79）。
 * 勿手改；重生成：
 *   python3 -m cgracc.layout --src wlbench_cgra/core/wl_tslice.c --func wl_tslice_fft8_tw --name wl_tslice_fft8_tw_b3 --map "8-15:+56,16-23:-8,24-31:+48" --out <此文件>
 */
void wl_tslice_fft8_tw_b3(int32_t *data)
{
    int32_t ur, ui, vr, vi, dr, di;
    int32_t or0, oi0, or1, oi1, or2, oi2, or3, oi3;
    int32_t or4, oi4, or5, oi5, or6, oi6, or7, oi7;

    /* 第 1 级：len=8，蝶形对 (n, n+4)，输出各 /2 */
    ur = data[0]; ui = data[64]; vr = data[4]; vi = data[68];
    data[0] = (ur + vr) >> 1; data[64] = (ui + vi) >> 1;
    data[4] = (ur - vr) >> 1; data[68] = (ui - vi) >> 1;

    ur = data[1]; ui = data[65]; vr = data[5]; vi = data[69];
    data[1] = (ur + vr) >> 1; data[65] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[5] = (dr * 11585 + di * 11585) >> 15;
    data[69] = (di * 11585 - dr * 11585) >> 15;

    ur = data[2]; ui = data[66]; vr = data[6]; vi = data[70];
    data[2] = (ur + vr) >> 1; data[66] = (ui + vi) >> 1;
    data[6] = (ui - vi) >> 1; data[70] = (vr - ur) >> 1;

    ur = data[3]; ui = data[67]; vr = data[7]; vi = data[71];
    data[3] = (ur + vr) >> 1; data[67] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[7] = (di * 11585 - dr * 11585) >> 15;
    data[71] = (-(dr * 11585 + di * 11585)) >> 15;

    /* 第 2 级：len=4 */
    ur = data[0]; ui = data[64]; vr = data[2]; vi = data[66];
    data[0] = (ur + vr) >> 1; data[64] = (ui + vi) >> 1;
    data[2] = (ur - vr) >> 1; data[66] = (ui - vi) >> 1;
    ur = data[1]; ui = data[65]; vr = data[3]; vi = data[67];
    data[1] = (ur + vr) >> 1; data[65] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[3] = di >> 1; data[67] = (-dr) >> 1;

    ur = data[4]; ui = data[68]; vr = data[6]; vi = data[70];
    data[4] = (ur + vr) >> 1; data[68] = (ui + vi) >> 1;
    data[6] = (ur - vr) >> 1; data[70] = (ui - vi) >> 1;
    ur = data[5]; ui = data[69]; vr = data[7]; vi = data[71];
    data[5] = (ur + vr) >> 1; data[69] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[7] = di >> 1; data[71] = (-dr) >> 1;

    /* 第 3 级：len=2，输出按自然序 */
    ur = data[0]; ui = data[64]; vr = data[1]; vi = data[65];
    or0 = (ur + vr) >> 1; oi0 = (ui + vi) >> 1;
    or4 = (ur - vr) >> 1; oi4 = (ui - vi) >> 1;

    ur = data[2]; ui = data[66]; vr = data[3]; vi = data[67];
    or2 = (ur + vr) >> 1; oi2 = (ui + vi) >> 1;
    or6 = (ur - vr) >> 1; oi6 = (ui - vi) >> 1;

    ur = data[4]; ui = data[68]; vr = data[5]; vi = data[69];
    or1 = (ur + vr) >> 1; oi1 = (ui + vi) >> 1;
    or5 = (ur - vr) >> 1; oi5 = (ui - vi) >> 1;

    ur = data[6]; ui = data[70]; vr = data[7]; vi = data[71];
    or3 = (ur + vr) >> 1; oi3 = (ui + vi) >> 1;
    or7 = (ur - vr) >> 1; oi7 = (ui - vi) >> 1;

#define TW8_STORE(k, xr, xi) do {                                            \
        int32_t wr_ = data[8 + (k)];                                        \
        int32_t wi_ = data[72 + (k)];                                        \
        int32_t zr_ = (xr), zi_ = (xi);                                      \
        data[(k)] = (zr_ * wr_ - zi_ * wi_ + 16384) >> 15;                   \
        data[64 + (k)] = (zr_ * wi_ + zi_ * wr_ + 16384) >> 15;               \
    } while (0)
    TW8_STORE(0, or0, oi0);
    TW8_STORE(1, or1, oi1);
    TW8_STORE(2, or2, oi2);
    TW8_STORE(3, or3, oi3);
    TW8_STORE(4, or4, oi4);
    TW8_STORE(5, or5, oi5);
    TW8_STORE(6, or6, oi6);
    TW8_STORE(7, or7, oi7);
#undef TW8_STORE
}
/* 生成物：cgracc.layout 从 `wlbench_cgra/core/wl_tslice.c` 的 `wl_tslice_viterbi_acs` 自动生成布局变体（0 → 0, 1 → 64, 2 → 1, 3 → 65, 4 → 2, 5 → 66, 6 → 3, 7 → 67, 8 → 4, 9 → 68, 10 → 5, 11 → 6, 12 → 7, 13 → 8, 14 → 9, 15 → 69）。
 * 勿手改；重生成：
 *   python3 -m cgracc.layout --src wlbench_cgra/core/wl_tslice.c --func wl_tslice_viterbi_acs --name wl_tslice_viterbi_acs_b1 --map "0=0,1=64,2=1,3=65,4=2,5=66,6=3,7=67,8=4,9=68,10=5,11=6,12=7,13=8,14=9,15=69" --out <此文件>
 */
void wl_tslice_viterbi_acs_b1(int32_t *data)
{
    int32_t l0 = data[4];
    int32_t l1 = data[68];
    uint32_t fl = (uint32_t)data[5];
    uint32_t dec = 0;
    int k;

    for (k = 0; k < 4; k++) {
        int32_t pm0 = data[0 + (k)];
        int32_t pm1 = data[64 + (k)];
        uint32_t f = (fl >> (4 * k)) & 15u;
        int32_t a0 = (f & 1u) ? -l0 : l0;
        int32_t a1 = (f & 2u) ? -l1 : l1;
        int32_t b0 = (f & 4u) ? -l0 : l0;
        int32_t b1 = (f & 8u) ? -l1 : l1;
        int32_t m0 = pm0 + a0 + a1;
        int32_t m1 = pm1 + b0 + b1;
        int32_t dd = m1 - m0;
        uint32_t u = (uint32_t)dd;
        int32_t neg = (int32_t)(u >> 31);
        int32_t nz = (int32_t)((u | (0u - u)) >> 31);
        int32_t bit = nz & (neg ^ 1);
        data[6 + (k)] = m0 + (dd & (-bit));
        dec |= (uint32_t)bit << k;
    }
    data[69] = (int32_t)dec;
}
/* 生成物：cgracc.layout 从 `wlbench_cgra/core/wl_tslice.c` 的 `wl_tslice_fft4x2` 自动生成布局变体（0 → 8, 1 → 10, 2 → 12, 3 → 14, 4 → 9, 5 → 11, 6 → 13, 7 → 15, 8 → 72, 9 → 74, 10 → 76, 11 → 78, 12 → 73, 13 → 75, 14 → 77, 15 → 79, 16..23 → 0..7, 24..31 → 64..71）。
 * 勿手改；重生成：
 *   python3 -m cgracc.layout --src wlbench_cgra/core/wl_tslice.c --func wl_tslice_fft4x2 --name wl_tslice_fft4x2_b2 --map "0=8,1=10,2=12,3=14,4=9,5=11,6=13,7=15,8=72,9=74,10=76,11=78,12=73,13=75,14=77,15=79,16-23:-16,24-31:+40" --out <此文件>
 */
void wl_tslice_fft4x2_b2(int32_t *data)
{
    int32_t ar0 = (data[0] + 16) >> 5, ar1 = (data[1] + 16) >> 5;
    int32_t ar2 = (data[2] + 16) >> 5, ar3 = (data[3] + 16) >> 5;
    int32_t br0 = (data[4] + 16) >> 5, br1 = (data[5] + 16) >> 5;
    int32_t br2 = (data[6] + 16) >> 5, br3 = (data[7] + 16) >> 5;
    int32_t ai0 = (data[64] + 16) >> 5, ai1 = (data[65] + 16) >> 5;
    int32_t ai2 = (data[66] + 16) >> 5, ai3 = (data[67] + 16) >> 5;
    int32_t bi0 = (data[68] + 16) >> 5, bi1 = (data[69] + 16) >> 5;
    int32_t bi2 = (data[70] + 16) >> 5, bi3 = (data[71] + 16) >> 5;
    int32_t t0r, t0i, t1r, t1i, t2r, t2i, t3r, t3i;
    int32_t a0r, a0i, a1r, a1i, a2r, a2i, a3r, a3i;
    int32_t b0r, b0i, b1r, b1i, b2r, b2i, b3r, b3i;

    t0r = ar0 + ar2; t0i = ai0 + ai2;
    t1r = ar0 - ar2; t1i = ai0 - ai2;
    t2r = ar1 + ar3; t2i = ai1 + ai3;
    t3r = ar1 - ar3; t3i = ai1 - ai3;
    a0r = (t0r + t2r) >> 2; a0i = (t0i + t2i) >> 2;
    a1r = (t1r + t3i) >> 2; a1i = (t1i - t3r) >> 2;
    a2r = (t0r - t2r) >> 2; a2i = (t0i - t2i) >> 2;
    a3r = (t1r - t3i) >> 2; a3i = (t1i + t3r) >> 2;

    t0r = br0 + br2; t0i = bi0 + bi2;
    t1r = br0 - br2; t1i = bi0 - bi2;
    t2r = br1 + br3; t2i = bi1 + bi3;
    t3r = br1 - br3; t3i = bi1 - bi3;
    b0r = (t0r + t2r) >> 2; b0i = (t0i + t2i) >> 2;
    b1r = (t1r + t3i) >> 2; b1i = (t1i - t3r) >> 2;
    b2r = (t0r - t2r) >> 2; b2i = (t0i - t2i) >> 2;
    b3r = (t1r - t3i) >> 2; b3i = (t1i + t3r) >> 2;

    data[8] = a0r; data[10] = a1r; data[12] = a2r; data[14] = a3r;
    data[9] = b0r; data[11] = b1r; data[13] = b2r; data[15] = b3r;
    data[72] = a0i; data[74] = a1i; data[76] = a2i; data[78] = a3i;
    data[73] = b0i; data[75] = b1i; data[77] = b2i; data[79] = b3i;
}
/* 生成物：cgracc.layout 从 `wlbench_cgra/core/wl_tslice.c` 的 `wl_tslice_cmul16x8` 自动生成布局变体（0 → 8, 1 → 10, 2 → 12, 3 → 14, 4 → 9, 5 → 11, 6 → 13, 7 → 15, 8 → 72, 9 → 74, 10 → 76, 11 → 78, 12 → 73, 13 → 75, 14 → 77, 15 → 79, 16..23 → 0..7, 24..31 → 64..71）。
 * 勿手改；重生成：
 *   python3 -m cgracc.layout --src wlbench_cgra/core/wl_tslice.c --func wl_tslice_cmul16x8 --name wl_tslice_cmul16x8_b2 --map "0=8,1=10,2=12,3=14,4=9,5=11,6=13,7=15,8=72,9=74,10=76,11=78,12=73,13=75,14=77,15=79,16-23:-16,24-31:+40" --out <此文件>
 */
void wl_tslice_cmul16x8_b2(int32_t *data)
{
    int i;
    {

        int32_t zr = data[8], zi = data[72];
        int32_t wr = data[0], wi = data[64];
        data[8]     = (zr * wr - zi * wi + 16384) >> 15;
        data[72] = (zr * wi + zi * wr + 16384) >> 15;
    
}
{

        int32_t zr = data[10], zi = data[74];
        int32_t wr = data[1], wi = data[65];
        data[10]     = (zr * wr - zi * wi + 16384) >> 15;
        data[74] = (zr * wi + zi * wr + 16384) >> 15;
    
}
{

        int32_t zr = data[12], zi = data[76];
        int32_t wr = data[2], wi = data[66];
        data[12]     = (zr * wr - zi * wi + 16384) >> 15;
        data[76] = (zr * wi + zi * wr + 16384) >> 15;
    
}
{

        int32_t zr = data[14], zi = data[78];
        int32_t wr = data[3], wi = data[67];
        data[14]     = (zr * wr - zi * wi + 16384) >> 15;
        data[78] = (zr * wi + zi * wr + 16384) >> 15;
    
}
{

        int32_t zr = data[9], zi = data[73];
        int32_t wr = data[4], wi = data[68];
        data[9]     = (zr * wr - zi * wi + 16384) >> 15;
        data[73] = (zr * wi + zi * wr + 16384) >> 15;
    
}
{

        int32_t zr = data[11], zi = data[75];
        int32_t wr = data[5], wi = data[69];
        data[11]     = (zr * wr - zi * wi + 16384) >> 15;
        data[75] = (zr * wi + zi * wr + 16384) >> 15;
    
}
{

        int32_t zr = data[13], zi = data[77];
        int32_t wr = data[6], wi = data[70];
        data[13]     = (zr * wr - zi * wi + 16384) >> 15;
        data[77] = (zr * wi + zi * wr + 16384) >> 15;
    
}
{

        int32_t zr = data[15], zi = data[79];
        int32_t wr = data[7], wi = data[71];
        data[15]     = (zr * wr - zi * wi + 16384) >> 15;
        data[79] = (zr * wi + zi * wr + 16384) >> 15;
    
}
}
