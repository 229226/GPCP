/* wl_tslice.c —— tiled 切片核（C-TSLICE@1）：16 个 tile 各跑同一份程序、
 * 各处理自己那份 128 字数据切片。
 *
 * 编译/发射约定（见 cgracc sched/list_sched.py、targets/gpcp_4x4_tiled/emitter.py、
 * hostgen.py 的 _is_tslice）：
 *   - 函数名以 wl_tslice_ 开头；
 *   - 调度器把整段程序排在 PE0（单 PE 顺序），tiled 发射器把 PE0 这一列广播
 *     到 16 个 tile 的 IMEM 列；
 *   - 主机侧按 `src + t*span` 把 16*span 字的数组切片上传到 tile t 的偏移 0，
 *     运行后同样按切片下载回来（in-place，void，单 int32_t* 参数）。
 *
 * 约束：单段程序必须 ≤512 行（每 tile IMEM 512 行），所以按 tile 元素数把
 * 工作切成小块（32 元素/片 → 512 元素/调用）。
 */
#include <stdint.h>

/* 16 元素/片的解扰（与 wl_scr_llr_mask_blk 逐位一致）：
 *   data[0..15]   = LLR（int16 符号扩展成 int32）
 *   data[16]      = 16 位掩码（bit i = 元素 i 的掩码）
 *   data[17]      = 补齐到 18 字：切片按 18 字对齐，上传/下载的源地址
 *                   （s*18 字 = 72 字节）才能 8 字节对齐走 DMA
 * 掩码置位处取反；-32768 钳到 32767（与主机 int16 语义一致：
 * -v 在 int16 值域内唯一可能溢出 32767 的只有 v=-32768）。
 * 16 元素/片 → 16 tile × 16 = 256 元素/调用；单 PE 串行约 263 行，
 * 在每 tile IMEM 512 行以内（32 元素/片会到 804 行装不下）。 */
void wl_tslice_scrllr16(int32_t *data)
{
    int i;
    for (i = 0; i < 16; i++) {
        int32_t v = data[i];
        int32_t nv = -v;
        if (nv > 32767)
            nv = 32767;
        if ((data[16] >> i) & 1)
            v = nv;
        data[i] = v;
    }
    data[17] = 0;
}

/* wl_tslice_ldpc6 —— tiled 切片核：DEG<=6 的单列 min-sum（每 tile 1 列）。
 * data[0..5]=post（已按 (r+sh)%80 重排），data[6..11]=msg；与宏版
 * wl_ldpc_layer_*_cgra 的 pass1/pass2 逐位一致：
 *   pass1: x=post-msg 钳 ±32000，a=|x| 夹 32000，累积符号 sm，求 min1/min2/idx1；
 *   pass2: out=(idx1==k?min2:min1)，mag=floor(3*out/4)，按 sm^n 定符号，
 *          回写 post=xc+mag_signed（xc 为钳位后的 x）、msg=mag_signed。
 * DEG<6 的层由 host 把多余边填成 post=+32000,msg=0（x=+32000，不改变
 * min1/min2 与符号奇偶）。 */
void wl_tslice_ldpc6(int32_t *data)
{
    int32_t min1 = 0x7fffffff, min2 = 0x7fffffff, idx1 = 0, sm = 0;
    int32_t x, n, a;
    x = data[0] - data[6];
    n = x >> 31;
    a = (x + n) ^ n;
    if (a > 32000) a = 32000;
    sm ^= n;
    if (a < min1) { min2 = min1; min1 = a; idx1 = 0; }
    else if (a < min2) min2 = a;
    x = data[1] - data[7];
    n = x >> 31;
    a = (x + n) ^ n;
    if (a > 32000) a = 32000;
    sm ^= n;
    if (a < min1) { min2 = min1; min1 = a; idx1 = 1; }
    else if (a < min2) min2 = a;
    x = data[2] - data[8];
    n = x >> 31;
    a = (x + n) ^ n;
    if (a > 32000) a = 32000;
    sm ^= n;
    if (a < min1) { min2 = min1; min1 = a; idx1 = 2; }
    else if (a < min2) min2 = a;
    x = data[3] - data[9];
    n = x >> 31;
    a = (x + n) ^ n;
    if (a > 32000) a = 32000;
    sm ^= n;
    if (a < min1) { min2 = min1; min1 = a; idx1 = 3; }
    else if (a < min2) min2 = a;
    x = data[4] - data[10];
    n = x >> 31;
    a = (x + n) ^ n;
    if (a > 32000) a = 32000;
    sm ^= n;
    if (a < min1) { min2 = min1; min1 = a; idx1 = 4; }
    else if (a < min2) min2 = a;
    x = data[5] - data[11];
    n = x >> 31;
    a = (x + n) ^ n;
    if (a > 32000) a = 32000;
    sm ^= n;
    if (a < min1) { min2 = min1; min1 = a; idx1 = 5; }
    else if (a < min2) min2 = a;
    {
        int32_t out = (idx1 == 0) ? min2 : min1;
        int32_t mag = out - ((out + 3) >> 2);
        x = data[0] - data[6];
        n = x >> 31;
        int32_t mask = sm ^ n;
        int32_t e = (mag ^ mask) - mask;
        data[0] = x + e;
        data[6] = e;
    }
    {
        int32_t out = (idx1 == 1) ? min2 : min1;
        int32_t mag = out - ((out + 3) >> 2);
        x = data[1] - data[7];
        n = x >> 31;
        int32_t mask = sm ^ n;
        int32_t e = (mag ^ mask) - mask;
        data[1] = x + e;
        data[7] = e;
    }
    {
        int32_t out = (idx1 == 2) ? min2 : min1;
        int32_t mag = out - ((out + 3) >> 2);
        x = data[2] - data[8];
        n = x >> 31;
        int32_t mask = sm ^ n;
        int32_t e = (mag ^ mask) - mask;
        data[2] = x + e;
        data[8] = e;
    }
    {
        int32_t out = (idx1 == 3) ? min2 : min1;
        int32_t mag = out - ((out + 3) >> 2);
        x = data[3] - data[9];
        n = x >> 31;
        int32_t mask = sm ^ n;
        int32_t e = (mag ^ mask) - mask;
        data[3] = x + e;
        data[9] = e;
    }
    {
        int32_t out = (idx1 == 4) ? min2 : min1;
        int32_t mag = out - ((out + 3) >> 2);
        x = data[4] - data[10];
        n = x >> 31;
        int32_t mask = sm ^ n;
        int32_t e = (mag ^ mask) - mask;
        data[4] = x + e;
        data[10] = e;
    }
    {
        int32_t out = (idx1 == 5) ? min2 : min1;
        int32_t mag = out - ((out + 3) >> 2);
        x = data[5] - data[11];
        n = x >> 31;
        int32_t mask = sm ^ n;
        int32_t e = (mag ^ mask) - mask;
        data[5] = x + e;
        data[11] = e;
    }
}

/* DEG 分块 stats4：data[0..3]=post，data[4..7]=msg；
 * 输出 data[0..3]=x_raw、data[4..7]=a=|x|夹32000、data[8..10]=min1,min2,sign。 */
void wl_tslice_ldpcst4(int32_t *data)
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

/* 与 wl_tslice_ldpcst4 相同，但数据基址=40（B 块），常量池在 51..56。 */
void wl_tslice_ldpcst4_b(int32_t *data)
{
    int32_t min1 = 0x7fffffff, min2 = 0x7fffffff, sm = 0;
    int32_t x, n_, a;
    x = data[40] - data[44];
    data[40] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[44] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[41] - data[45];
    data[41] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[45] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[42] - data[46];
    data[42] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[46] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[43] - data[47];
    data[43] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[47] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    data[48] = min1;
    data[49] = min2;
    data[50] = sm;
}

/* DEG 分块 stats2（C 块）：data[64..65]=post，data[66..67]=msg；
 * 输出 data[64..65]=x_raw、data[66..67]=a=|x|夹32000、data[68..70]=min1,min2,sign。 */
void wl_tslice_ldpcst2_c(int32_t *data)
{
    int32_t min1 = 0x7fffffff, min2 = 0x7fffffff, sm = 0;
    int32_t x, n_, a;
    x = data[64] - data[66];
    data[64] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[66] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    x = data[65] - data[67];
    data[65] = x;
    n_ = x >> 31;
    a = (x + n_) ^ n_;
    if (a > 32000) a = 32000;
    data[67] = a;
    sm ^= n_;
    if (a < min1) { min2 = min1; min1 = a; }
    else if (a < min2) min2 = a;
    data[68] = min1;
    data[69] = min2;
    data[70] = sm;
}



/* DEG 分块 apply4：data[0..3]=x_raw，data[4..7]=a，data[8..10]=min1,min2,sign；
 * 输出 data[0..3]=post_new、data[4..7]=m。 */
void wl_tslice_ldpcap4(int32_t *data)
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

/* 与 wl_tslice_ldpcap4 相同，但数据基址=40（B 块），常量池在 51..56。 */
void wl_tslice_ldpcap4_b(int32_t *data)
{
    int32_t min1 = data[48], min2 = data[49], sm = data[50];
    int32_t x, n_, a, out, mag, mask, m;
    a = data[44];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[40];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[40] = x + m;
    data[44] = m;
    a = data[45];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[41];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[41] = x + m;
    data[45] = m;
    a = data[46];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[42];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[42] = x + m;
    data[46] = m;
    a = data[47];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[43];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[43] = x + m;
    data[47] = m;
}

/* DEG 分块 apply2（C 块）：data[64..65]=x_raw，data[66..67]=a，
 * data[68..70]=min1,min2,sign；输出 data[64..65]=post_new、data[66..67]=m。 */
void wl_tslice_ldpcap2_c(int32_t *data)
{
    int32_t min1 = data[68], min2 = data[69], sm = data[70];
    int32_t x, n_, a, out, mag, mask, m;
    a = data[66];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[64];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[64] = x + m;
    data[66] = m;
    a = data[67];
    out = (a == min1) ? min2 : min1;
    mag = out - ((out + 3) >> 2);
    x = data[65];
    n_ = x >> 31;
    mask = sm ^ n_;
    m = (mag ^ mask) - mask;
    data[65] = x + m;
    data[67] = m;
}



/* 两组 (min1,min2,sign) 合并：data[0..2]=A、data[3..5]=B → data[6..8]=合并结果。 */
/* 两组 (min1,min2,sign) 合并并广播回 A/B 两个槽：
 * data[8..10]=A、data[48..50]=B → 两处都写合并结果。 */
void wl_tslice_ldpcmerge_ab(int32_t *data)
{
    int32_t m1a = data[8], m2a = data[9], sa = data[10];
    int32_t m1b = data[48], m2b = data[49], sb = data[50];
    int32_t m1, m2, ss;
    if (m1a <= m1b) { m1 = m1a; m2 = (m2a < m1b) ? m2a : m1b; }
    else { m1 = m1b; m2 = (m2b < m1a) ? m2b : m1a; }
    ss = sa ^ sb;
    data[8] = m1; data[9] = m2; data[10] = ss;
    data[48] = m1; data[49] = m2; data[50] = ss;
}

/* 再与 C 槽合并并广播回 A/B/C：data[8..10]=A+B、data[68..70]=C。 */
void wl_tslice_ldpcmerge_abc(int32_t *data)
{
    int32_t m1a = data[8], m2a = data[9], sa = data[10];
    int32_t m1b = data[68], m2b = data[69], sb = data[70];
    int32_t m1, m2, ss;
    if (m1a <= m1b) { m1 = m1a; m2 = (m2a < m1b) ? m2a : m1b; }
    else { m1 = m1b; m2 = (m2b < m1a) ? m2b : m1a; }
    ss = sa ^ sb;
    data[8] = m1; data[9] = m2; data[10] = ss;
    data[48] = m1; data[49] = m2; data[50] = ss;
    data[68] = m1; data[69] = m2; data[70] = ss;
}
