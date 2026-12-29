/* 生成物：cgracc.layout 从 `wlbench_cgra/core/wl_tslice.c` 的 `wl_tslice_fft8_tw` 自动生成布局变体
 * （im 字 8..15 → SPAD 逻辑字 64..71，即 bank1 word 0..7）。
 * 勿手改；重生成：
 *   python3 -m cgracc.layout --src wlbench_cgra/core/wl_tslice.c --func wl_tslice_fft8_tw --name wl_tslice_fft8_tw_b1 --out <此文件>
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
