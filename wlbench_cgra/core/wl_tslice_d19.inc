/* wl_tslice_d19.inc —— 自动生成（tools/gen_ldpc_bg1_d19.py），勿手改。
 * BG1/Zc=80 四行 deg19 的两相位切片核（5 block x 4 edge，块 i 基址 11*i）：
 *   stats 链：d19st0..4 -> mg01 -> mg23 -> mg0123 -> mg4（全局 stats 落 block0 8..10）
 *   apply 链：d19ap0..4（都读 data[8..10] 全局 stats）
 */


void wl_tslice_d19st0(int32_t *data)
{
    int32_t min1 = 0x7fffffff, min2 = 0x7fffffff, sm = 0;
    int32_t x, n_, a;
    x = data[0] - data[4];
    data[0] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[4] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[1] - data[5];
    data[1] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[5] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[2] - data[6];
    data[2] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[6] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[3] - data[7];
    data[3] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[7] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    data[8] = min1;
    data[9] = min2;
    data[10] = sm;
}

void wl_tslice_d19st1(int32_t *data)
{
    int32_t min1 = 0x7fffffff, min2 = 0x7fffffff, sm = 0;
    int32_t x, n_, a;
    x = data[11] - data[15];
    data[11] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[15] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[12] - data[16];
    data[12] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[16] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[13] - data[17];
    data[13] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[17] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[14] - data[18];
    data[14] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[18] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    data[19] = min1;
    data[20] = min2;
    data[21] = sm;
}

void wl_tslice_d19st2(int32_t *data)
{
    int32_t min1 = 0x7fffffff, min2 = 0x7fffffff, sm = 0;
    int32_t x, n_, a;
    x = data[22] - data[26];
    data[22] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[26] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[23] - data[27];
    data[23] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[27] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[24] - data[28];
    data[24] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[28] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[25] - data[29];
    data[25] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[29] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    data[30] = min1;
    data[31] = min2;
    data[32] = sm;
}

void wl_tslice_d19st3(int32_t *data)
{
    int32_t min1 = 0x7fffffff, min2 = 0x7fffffff, sm = 0;
    int32_t x, n_, a;
    x = data[33] - data[37];
    data[33] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[37] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[34] - data[38];
    data[34] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[38] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[35] - data[39];
    data[35] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[39] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[36] - data[40];
    data[36] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[40] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    data[41] = min1;
    data[42] = min2;
    data[43] = sm;
}

void wl_tslice_d19st4(int32_t *data)
{
    int32_t min1 = 0x7fffffff, min2 = 0x7fffffff, sm = 0;
    int32_t x, n_, a;
    x = data[44] - data[48];
    data[44] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[48] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[45] - data[49];
    data[45] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[49] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[46] - data[50];
    data[46] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[50] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[47] - data[51];
    data[47] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[51] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    data[52] = min1;
    data[53] = min2;
    data[54] = sm;
}

void wl_tslice_d19ap0(int32_t *data)
{
    int32_t min1 = data[8], min2 = data[9], sm = data[10];
    int32_t x, n_, a, out, mag, mask, m;
    a = data[4];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[0];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[0] = x + m;
    data[4] = m;
    a = data[5];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[1];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[1] = x + m;
    data[5] = m;
    a = data[6];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[2];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[2] = x + m;
    data[6] = m;
    a = data[7];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[3];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[3] = x + m;
    data[7] = m;
}

void wl_tslice_d19ap1(int32_t *data)
{
    int32_t min1 = data[8], min2 = data[9], sm = data[10];
    int32_t x, n_, a, out, mag, mask, m;
    a = data[15];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[11];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[11] = x + m;
    data[15] = m;
    a = data[16];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[12];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[12] = x + m;
    data[16] = m;
    a = data[17];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[13];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[13] = x + m;
    data[17] = m;
    a = data[18];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[14];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[14] = x + m;
    data[18] = m;
}

void wl_tslice_d19ap2(int32_t *data)
{
    int32_t min1 = data[8], min2 = data[9], sm = data[10];
    int32_t x, n_, a, out, mag, mask, m;
    a = data[26];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[22];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[22] = x + m;
    data[26] = m;
    a = data[27];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[23];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[23] = x + m;
    data[27] = m;
    a = data[28];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[24];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[24] = x + m;
    data[28] = m;
    a = data[29];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[25];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[25] = x + m;
    data[29] = m;
}

void wl_tslice_d19ap3(int32_t *data)
{
    int32_t min1 = data[8], min2 = data[9], sm = data[10];
    int32_t x, n_, a, out, mag, mask, m;
    a = data[37];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[33];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[33] = x + m;
    data[37] = m;
    a = data[38];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[34];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[34] = x + m;
    data[38] = m;
    a = data[39];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[35];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[35] = x + m;
    data[39] = m;
    a = data[40];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[36];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[36] = x + m;
    data[40] = m;
}

void wl_tslice_d19ap4(int32_t *data)
{
    int32_t min1 = data[8], min2 = data[9], sm = data[10];
    int32_t x, n_, a, out, mag, mask, m;
    a = data[48];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[44];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[44] = x + m;
    data[48] = m;
    a = data[49];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[45];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[45] = x + m;
    data[49] = m;
    a = data[50];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[46];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[46] = x + m;
    data[50] = m;
    a = data[51];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[47];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[47] = x + m;
    data[51] = m;
}

void wl_tslice_d19mg01(int32_t *data)
{
    int32_t m1a = data[8], m2a = data[9], sa = data[10];
    int32_t m1b = data[19], m2b = data[20], sb = data[21];
    int32_t m1, m2, ss;
    if (m1a <= m1b) { m1 = m1a; m2 = (m2a < m1b) ? m2a : m1b; }
    else { m1 = m1b; m2 = (m2b < m1a) ? m2b : m1a; }
    ss = sa ^ sb;
    data[8] = m1; data[9] = m2; data[10] = ss;
}

void wl_tslice_d19mg23(int32_t *data)
{
    int32_t m1a = data[30], m2a = data[31], sa = data[32];
    int32_t m1b = data[41], m2b = data[42], sb = data[43];
    int32_t m1, m2, ss;
    if (m1a <= m1b) { m1 = m1a; m2 = (m2a < m1b) ? m2a : m1b; }
    else { m1 = m1b; m2 = (m2b < m1a) ? m2b : m1a; }
    ss = sa ^ sb;
    data[30] = m1; data[31] = m2; data[32] = ss;
}

void wl_tslice_d19mg0123(int32_t *data)
{
    int32_t m1a = data[8], m2a = data[9], sa = data[10];
    int32_t m1b = data[30], m2b = data[31], sb = data[32];
    int32_t m1, m2, ss;
    if (m1a <= m1b) { m1 = m1a; m2 = (m2a < m1b) ? m2a : m1b; }
    else { m1 = m1b; m2 = (m2b < m1a) ? m2b : m1a; }
    ss = sa ^ sb;
    data[8] = m1; data[9] = m2; data[10] = ss;
}

void wl_tslice_d19mg4(int32_t *data)
{
    int32_t m1a = data[8], m2a = data[9], sa = data[10];
    int32_t m1b = data[52], m2b = data[53], sb = data[54];
    int32_t m1, m2, ss;
    if (m1a <= m1b) { m1 = m1a; m2 = (m2a < m1b) ? m2a : m1b; }
    else { m1 = m1b; m2 = (m2b < m1a) ? m2b : m1a; }
    ss = sa ^ sb;
    data[8] = m1; data[9] = m2; data[10] = ss;
}
