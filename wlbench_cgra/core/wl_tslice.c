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

/* P1.0a CPU 对照构建专用：把 fft8 的 CPU 实现改名为 *_cpu，避免被同名
 * host 桩强符号遮蔽（其余核仍由桩接管）。默认构建不定义该宏，符号不变。 */
#ifdef WL_TSLICE_CPU_ALIAS
#define wl_tslice_fft8 wl_tslice_fft8_cpu
#endif

/* P1.2 C1：scrllr16 由 tools/gen_slice_kernel.py 生成（保持原文件位置）。 */
#include "wl_tslice_scrllr.inc"

/* 16 元素/片的解扰（与 wl_scr_llr_mask_blk 逐位一致）：
 *   data[0..15]   = LLR（int16 符号扩展成 int32）
 *   data[16]      = 16 位掩码（bit i = 元素 i 的掩码）
 *   data[17]      = 补齐到 18 字：切片按 18 字对齐，上传/下载的源地址
 *                   （s*18 字 = 72 字节）才能 8 字节对齐走 DMA
 * 掩码置位处取反；-32768 钳到 32767（与主机 int16 语义一致：
 * -v 在 int16 值域内唯一可能溢出 32767 的只有 v=-32768）。
 * 16 元素/片 → 16 tile × 16 = 256 元素/调用；单 PE 串行约 263 行，
 * 在每 tile IMEM 512 行以内（32 元素/片会到 804 行装不下）。 */
/* wl_tslice_ldpc6 —— tiled 切片核：DEG<=6 的单列 min-sum（每 tile 1 列）。
 * data[0..5]=post（已按 (r+sh)%80 重排），data[6..11]=msg；与宏版
 * wl_ldpc_layer_*_cgra 的 pass1/pass2 逐位一致：
 *   pass1: x=post-msg，a=min(|x|,32000)，累积符号 sm；x 回写 data[0..5]
 *   pass2: out_k = 其余 5 条边 a 的最小值（等价 idx1 选 min2、其余 min1），
 *          mag=floor(3*out/4)，按 sm^n 定符号；data[k]=x+e、data[6+k]=e。
 * DEG<6 的层由 host 把多余边填成 post=+32000,msg=0（x=+32000，不改变
 * min1/min2 与符号奇偶）。min 用 `a < b ? a : b` 写：clang 生成
 * select(icmp)+操作数同源的形态，cgracc 识别为硬件 OP_MIN（原版嵌套 if
 * 的掩码 select 展开成 58 xor/23 and，346 拍 → 这里 160 拍）。 */
static inline int32_t wl_mn(int32_t a, int32_t b)
{
    return a < b ? a : b;
}

void wl_tslice_ldpc6(int32_t *data)
{
    int32_t a0, a1, a2, a3, a4, a5;
    int32_t o0, o1, o2, o3, o4, o5;
    int32_t sm = 0, x, n, a, mask, mag, e;

#define WL_P1(K) do {                                   \
        x = data[K] - data[6 + (K)];                    \
        data[K] = x;                                    \
        n = x >> 31;                                    \
        a = (x + n) ^ n;                                \
        a = wl_mn(a, 32000);                            \
        sm ^= n;                                        \
        a##K = a;                                       \
    } while (0)
    WL_P1(0); WL_P1(1); WL_P1(2); WL_P1(3); WL_P1(4); WL_P1(5);
#undef WL_P1

    /* out_k = 其余 5 条边 a 的最小值（共享子式由编译器合并）。 */
    o0 = wl_mn(wl_mn(a1, a2), wl_mn(wl_mn(a3, a4), a5));
    o1 = wl_mn(a0, wl_mn(wl_mn(a2, wl_mn(a3, a4)), a5));
    o2 = wl_mn(wl_mn(a0, a1), wl_mn(wl_mn(a3, a4), a5));
    o3 = wl_mn(wl_mn(wl_mn(a0, a1), a2), wl_mn(a4, a5));
    o4 = wl_mn(wl_mn(wl_mn(a0, a1), a2), wl_mn(a3, a5));
    o5 = wl_mn(wl_mn(wl_mn(a0, a1), a2), wl_mn(a3, a4));

#define WL_P2(K) do {                                   \
        x = data[K];                                    \
        n = x >> 31;                                    \
        mask = sm ^ n;                                  \
        mag = o##K - ((o##K + 3) >> 2);                 \
        e = (mag ^ mask) - mask;                        \
        data[K] = x + e;                                \
        data[6 + (K)] = e;                              \
    } while (0)
    WL_P2(0); WL_P2(1); WL_P2(2); WL_P2(3); WL_P2(4); WL_P2(5);
#undef WL_P2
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

/* wl_tslice_signpack —— 硬判决符号位打包（tiled 切片核，32-bit 打包字）。
 *
 * 每 tile 输入 data[0..95]（96 个 int32 = 24 个 32-bit 字，原地处理），
 * 输出写到 data[4*i]（i=0..23）：该组的 4 个输入符号位按小端打包成 1 个
 * 字（byte0=elem0 … byte3=elem3，每字节 0/1），与主机硬判决
 * `cw[j] = post[j] < 0` 的输出字节逐位一致。
 *
 * 输出复写每组自己的第一个输入字：每个输出只依赖本组 4 个输入（数据依赖
 * 保证写在该组 4 个 ld 之后），与其它组地址不相交，调度重排也安全。
 * 4 个掩码常量（1 / 256 / 65536 / 16777216）由 hostgen 常量池放在动态区
 * 之后（spad[96..109]），所以主机只需上传/维护 data[0..95]。
 * 24*16 + 4 = 388 拍（单 PE 顺序调度）；数据区 0..95 + 常量区 < 128 字。 */
void wl_tslice_signpack(int32_t *data)
{
    int i;
    for (i = 0; i < 24; i++) {
        int32_t w0 = data[4 * i + 0];
        int32_t w1 = data[4 * i + 1];
        int32_t w2 = data[4 * i + 2];
        int32_t w3 = data[4 * i + 3];
        data[4 * i] = ((w0 >> 31) & 1)
                    | ((w1 >> 31) & 256)
                    | ((w2 >> 31) & 65536)
                    | ((w3 >> 31) & 16777216);
    }
}

/* wl_tslice_ldpc6_i0 —— 首迭代（旧 msg 恒 0）专用：与 wl_tslice_ldpc6 逐位一致，
 * 但 pass1 直接 x = post（不读 data[6..11]，也不需要先写回 data[0..5]；
 * pass2 仍从 data[0..5] 取 post 并写回 data[K]=post+e、data[6+K]=e，供
 * 多迭代时继续 scatter msg）。用于 iter0 免去每 chunk 的 const-0 msg gather。 */
void wl_tslice_ldpc6_i0(int32_t *data)
{
    int32_t a0, a1, a2, a3, a4, a5;
    int32_t o0, o1, o2, o3, o4, o5;
    int32_t sm = 0, x, n, a, mask, mag, e;

#define WL_P1(K) do {                                   \
        x = data[K];                                    \
        n = x >> 31;                                    \
        a = (x + n) ^ n;                                \
        a = wl_mn(a, 32000);                            \
        sm ^= n;                                        \
        a##K = a;                                       \
    } while (0)
    WL_P1(0); WL_P1(1); WL_P1(2); WL_P1(3); WL_P1(4); WL_P1(5);
#undef WL_P1

    /* 旧的 min 树组合在无 msg 负载时调度器寄存器压力偏大（198 拍）；
     * 换成左深链共享子树后 148 拍（实测，语义为其余 5 条边最小）。 */
    o0 = wl_mn(a1, wl_mn(a2, wl_mn(a3, wl_mn(a4, a5))));
    o1 = wl_mn(a0, wl_mn(a2, wl_mn(a3, wl_mn(a4, a5))));
    o2 = wl_mn(wl_mn(a0, a1), wl_mn(a3, wl_mn(a4, a5)));
    o3 = wl_mn(wl_mn(wl_mn(a0, a1), a2), wl_mn(a4, a5));
    o4 = wl_mn(wl_mn(wl_mn(a0, a1), a2), wl_mn(a3, a5));
    o5 = wl_mn(wl_mn(wl_mn(a0, a1), a2), wl_mn(a3, a4));

#define WL_P2(K) do {                                   \
        x = data[K];                                    \
        n = x >> 31;                                    \
        mask = sm ^ n;                                  \
        mag = o##K - ((o##K + 3) >> 2);                 \
        e = (mag ^ mask) - mask;                        \
        data[K] = x + e;                                \
        data[6 + (K)] = e;                              \
    } while (0)
    WL_P2(0); WL_P2(1); WL_P2(2); WL_P2(3); WL_P2(4); WL_P2(5);
#undef WL_P2
}

/* wl_tslice_ldpc4_i0 / ldpc3_i0 / ldpc5_i0 —— 首迭代（旧 msg 恒 0）按小层
 * 度数特化：只处理 deg 条有效边，padding lane 不读不写。语义与 ldpc6_i0 的
 * 前 deg 路完全一致（padding a=32000 本是 min 恒等元），但微码从 148 拍
 * 降到 95/48/121 拍（实测 2/1/2 段）。仅 iter0 使用；iter>=1 仍需 ldpc6
 * 读取真实 msg。 */
void wl_tslice_ldpc4_i0(int32_t *data)
{
    int32_t a0, a1, a2, a3, o0, o1, o2, o3;
    int32_t sm = 0, x, n, a, mask, mag, e;
#define WL_P1(K) do {                                   \
        x = data[K];                                    \
        n = x >> 31;                                    \
        a = (x + n) ^ n;                                \
        a = wl_mn(a, 32000);                            \
        sm ^= n;                                        \
        a##K = a;                                       \
    } while (0)
    WL_P1(0); WL_P1(1); WL_P1(2); WL_P1(3);
#undef WL_P1
    o0 = wl_mn(a1, wl_mn(a2, a3));
    o1 = wl_mn(a0, wl_mn(a2, a3));
    o2 = wl_mn(wl_mn(a0, a1), a3);
    o3 = wl_mn(wl_mn(a0, a1), a2);
#define WL_P2(K) do {                                   \
        x = data[K];                                    \
        n = x >> 31;                                    \
        mask = sm ^ n;                                  \
        mag = o##K - ((o##K + 3) >> 2);                 \
        e = (mag ^ mask) - mask;                        \
        data[K] = x + e;                                \
        data[6 + (K)] = e;                              \
    } while (0)
    WL_P2(0); WL_P2(1); WL_P2(2); WL_P2(3);
#undef WL_P2
}

void wl_tslice_ldpc3_i0(int32_t *data)
{
    int32_t a0, a1, a2, o0, o1, o2;
    int32_t sm = 0, x, n, a, mask, mag, e;
#define WL_P1(K) do {                                   \
        x = data[K];                                    \
        n = x >> 31;                                    \
        a = (x + n) ^ n;                                \
        a = wl_mn(a, 32000);                            \
        sm ^= n;                                        \
        a##K = a;                                       \
    } while (0)
    WL_P1(0); WL_P1(1); WL_P1(2);
#undef WL_P1
    o0 = wl_mn(a1, a2);
    o1 = wl_mn(a0, a2);
    o2 = wl_mn(a0, a1);
#define WL_P2(K) do {                                   \
        x = data[K];                                    \
        n = x >> 31;                                    \
        mask = sm ^ n;                                  \
        mag = o##K - ((o##K + 3) >> 2);                 \
        e = (mag ^ mask) - mask;                        \
        data[K] = x + e;                                \
        data[6 + (K)] = e;                              \
    } while (0)
    WL_P2(0); WL_P2(1); WL_P2(2);
#undef WL_P2
}

void wl_tslice_ldpc5_i0(int32_t *data)
{
    int32_t a0, a1, a2, a3, a4, o0, o1, o2, o3, o4;
    int32_t sm = 0, x, n, a, mask, mag, e;
#define WL_P1(K) do {                                   \
        x = data[K];                                    \
        n = x >> 31;                                    \
        a = (x + n) ^ n;                                \
        a = wl_mn(a, 32000);                            \
        sm ^= n;                                        \
        a##K = a;                                       \
    } while (0)
    WL_P1(0); WL_P1(1); WL_P1(2); WL_P1(3); WL_P1(4);
#undef WL_P1
    o0 = wl_mn(a1, wl_mn(a2, wl_mn(a3, a4)));
    o1 = wl_mn(a0, wl_mn(a2, wl_mn(a3, a4)));
    o2 = wl_mn(wl_mn(a0, a1), wl_mn(a3, a4));
    o3 = wl_mn(wl_mn(wl_mn(a0, a1), a2), a4);
    o4 = wl_mn(wl_mn(wl_mn(a0, a1), a2), a3);
#define WL_P2(K) do {                                   \
        x = data[K];                                    \
        n = x >> 31;                                    \
        mask = sm ^ n;                                  \
        mag = o##K - ((o##K + 3) >> 2);                 \
        e = (mag ^ mask) - mask;                        \
        data[K] = x + e;                                \
        data[6 + (K)] = e;                              \
    } while (0)
    WL_P2(0); WL_P2(1); WL_P2(2); WL_P2(3); WL_P2(4);
#undef WL_P2
}

/* ============================================================================
 * 非 LDPC 通信算子（同一条 tiled 切片通道）：
 *   wl_tslice_fft8 —— 8 点定点 FFT 蝶形块（每 tile 1 块，16 tile = 128 点/调用）
 *   wl_tslice_fir8 —— 8 抽头 FIR 块（每 tile 8 个输出，16 tile = 128 输出/调用）
 *
 * 这两个核专门覆盖 LDPC min-sum 之外的两类访存/计算形态：
 *   FFT8：跨位置置换 + 复数乘旋转因子（Q14 op 常量 + OP_MUL + 硬移位）
 *   FIR8：滑窗重叠读 + 8 抽头乘加累加（系数随数据传入，Q12 定标）
 * 全部运算落在有符号 16 位乘法操作数域内（PE 只有 sx16×sx16），
 * 用 --outline-bound 把动态数据区间钉死（Makefile WLKB_EMIT_ARGS），
 * 与 host 参考 C 逐位一致，不需要容差。
 * ========================================================================== */

/* wl_tslice_fft8 —— 8 点 radix-2 DIF 定点 FFT（每 tile 1 块，原地）。
 *
 * data[0..7] = re[0..7]，data[8..15] = im[0..7]（输入自然序）；
 * 输出写回同一 16 字，为自然序 X[k] = sum_n x[n] W8^{nk}，每级 >>1（整体 /8）。
 *
 * 旋转因子 Q14：c = round(cos(pi/4) * 2^14) = 11585。
 *   W8^0 = 1、W8^2 = -j（只交换/取负，不消耗乘法）；
 *   W8^1 = c - jc、W8^3 = -c - jc 都用 (x*c)>>14 实现；级内 >>1 合并成 >>15。
 *
 * 动态范围：Makefile 声明 %0 ∈ [-8192, 8192]。第一级差 ≤ 16384（进 sx16
 * 乘法不越界），逐级 /2 后中间量 ≤ 11585 < 16384；乘积和 ≤ 3.8e8 < INT32_MAX。
 * 输出为 bit-reversed 位置的骶部按自然序回写：out[0]=pos0, out[1]=pos4,
 * out[2]=pos2, out[3]=pos6, out[4]=pos1, out[5]=pos5, out[6]=pos3, out[7]=pos7。
 * 编译结果：2 段共 172 拍，输入 16 字 @0，常量池 spad[16..22)。 */
void wl_tslice_fft8(int32_t *data)
{
    int32_t ur, ui, vr, vi, dr, di;
    int32_t or0, oi0, or1, oi1, or2, oi2, or3, oi3;
    int32_t or4, oi4, or5, oi5, or6, oi6, or7, oi7;

    /* 第 1 级：len=8，蝶形对 (n, n+4)，旋转因子 W8^n，输出各 /2 */
    ur = data[0]; ui = data[8]; vr = data[4]; vi = data[12];
    data[0] = (ur + vr) >> 1; data[8] = (ui + vi) >> 1;
    data[4] = (ur - vr) >> 1; data[12] = (ui - vi) >> 1;

    ur = data[1]; ui = data[9]; vr = data[5]; vi = data[13];
    data[1] = (ur + vr) >> 1; data[9] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[5] = (dr * 11585 + di * 11585) >> 15;
    data[13] = (di * 11585 - dr * 11585) >> 15;

    ur = data[2]; ui = data[10]; vr = data[6]; vi = data[14];
    data[2] = (ur + vr) >> 1; data[10] = (ui + vi) >> 1;
    data[6] = (ui - vi) >> 1; data[14] = (vr - ur) >> 1;

    ur = data[3]; ui = data[11]; vr = data[7]; vi = data[15];
    data[3] = (ur + vr) >> 1; data[11] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[7] = (di * 11585 - dr * 11585) >> 15;
    data[15] = (-(dr * 11585 + di * 11585)) >> 15;

    /* 第 2 级：len=4，两组 {0..3}/{4..7}，对 (g,g+2)、(g+1,g+3)，W4^0=1 / W4^1=-j */
    ur = data[0]; ui = data[8]; vr = data[2]; vi = data[10];
    data[0] = (ur + vr) >> 1; data[8] = (ui + vi) >> 1;
    data[2] = (ur - vr) >> 1; data[10] = (ui - vi) >> 1;
    ur = data[1]; ui = data[9]; vr = data[3]; vi = data[11];
    data[1] = (ur + vr) >> 1; data[9] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[3] = di >> 1; data[11] = (-dr) >> 1;

    ur = data[4]; ui = data[12]; vr = data[6]; vi = data[14];
    data[4] = (ur + vr) >> 1; data[12] = (ui + vi) >> 1;
    data[6] = (ur - vr) >> 1; data[14] = (ui - vi) >> 1;
    ur = data[5]; ui = data[13]; vr = data[7]; vi = data[15];
    data[5] = (ur + vr) >> 1; data[13] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[7] = di >> 1; data[15] = (-dr) >> 1;

    /* 第 3 级：len=2，四对 (2m,2m+1)，输出按自然序回写（见上面置换） */
    ur = data[0]; ui = data[8]; vr = data[1]; vi = data[9];
    or0 = (ur + vr) >> 1; oi0 = (ui + vi) >> 1;
    or4 = (ur - vr) >> 1; oi4 = (ui - vi) >> 1;

    ur = data[2]; ui = data[10]; vr = data[3]; vi = data[11];
    or2 = (ur + vr) >> 1; oi2 = (ui + vi) >> 1;
    or6 = (ur - vr) >> 1; oi6 = (ui - vi) >> 1;

    ur = data[4]; ui = data[12]; vr = data[5]; vi = data[13];
    or1 = (ur + vr) >> 1; oi1 = (ui + vi) >> 1;
    or5 = (ur - vr) >> 1; oi5 = (ui - vi) >> 1;

    ur = data[6]; ui = data[14]; vr = data[7]; vi = data[15];
    or3 = (ur + vr) >> 1; oi3 = (ui + vi) >> 1;
    or7 = (ur - vr) >> 1; oi7 = (ui - vi) >> 1;

    data[0] = or0; data[8] = oi0;
    data[1] = or1; data[9] = oi1;
    data[2] = or2; data[10] = oi2;
    data[3] = or3; data[11] = oi3;
    data[4] = or4; data[12] = oi4;
    data[5] = or5; data[13] = oi5;
    data[6] = or6; data[14] = oi6;
    data[7] = or7; data[15] = oi7;
}

/* P4.70a：fft8 的 bank1 变体 —— re 在 bank0 word 0..7、im 在 bank1 word 0..7
 * （SPAD 逻辑 word 64..71）。配合 AGU tburst（CTRL[20]）64-bit beat 的
 * 低/高 32 位分别写 bank0/bank1 同 word，使 FFT256 stage3 的每 tile 64B
 * RAM 块一笔 8-beat burst 完成 gather/scatter（原 16 笔单拍 8B）。
 * 运算与 wl_tslice_fft8 逐位一致（仅数据布局不同）。 */
void wl_tslice_fft8_b1(int32_t *data)
{
    int32_t ur, ui, vr, vi, dr, di;
    int32_t or0, oi0, or1, oi1, or2, oi2, or3, oi3;
    int32_t or4, oi4, or5, oi5, or6, oi6, or7, oi7;

    /* 第 1 级：len=8，蝶形对 (n, n+4)，旋转因子 W8^n，输出各 /2 */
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

    /* 第 2 级：len=4，两组 {0..3}/{4..7}，对 (g,g+2)、(g+1,g+3)，W4^0=1 / W4^1=-j */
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

    /* 第 3 级：len=2，四对 (2m,2m+1)，输出按自然序回写（见上面置换） */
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

    data[0] = or0; data[64] = oi0;
    data[1] = or1; data[65] = oi1;
    data[2] = or2; data[66] = oi2;
    data[3] = or3; data[67] = oi3;
    data[4] = or4; data[68] = oi4;
    data[5] = or5; data[69] = oi5;
    data[6] = or6; data[70] = oi6;
    data[7] = or7; data[71] = oi7;
}

/* wl_tslice_fir8 —— 8 抽头 FIR 块（每 tile 8 个输出，原地）。
 *
 * data[0..14]  = x[0..14]（每输出 y[i] 用 x[i..i+7]）
 * data[16..23] = h[0..7]   （Q12 系数，落在 sx16 内）
 * data[0..7]   = y[0..7]   （写回覆盖 x[0..7]；y[i] 只依赖 x[i..i+7]，
 *                            按 i 升序写不会破坏后面输出所需的样本）
 *
 * 标量语义：y[i] = (sum_{t=0..7} x[i+t]*h[t]) >> 12（先累加再右移一次，
 * 不逐乘截断）。Makefile 声明 %0 ∈ [-8192, 8192]：单积 ≤ 2^26、8 项和
 * ≤ 2^29 不溢 int32。每 tile 8 输出 × 16 tile = 128 输出/调用。
 * 编译结果：2 段共 182 拍，输入 24 字 @0，常量池 spad[24..26)。 */
void wl_tslice_fir8(int32_t *data)
{
    int i;
    for (i = 0; i < 8; i++) {
        int32_t acc = 0;
        acc += data[i + 0] * data[16];
        acc += data[i + 1] * data[17];
        acc += data[i + 2] * data[18];
        acc += data[i + 3] * data[19];
        acc += data[i + 4] * data[20];
        acc += data[i + 5] * data[21];
        acc += data[i + 6] * data[22];
        acc += data[i + 7] * data[23];
        data[i] = acc >> 12;
    }
}

/* ============================================================================
 * wl_tslice_viterbi_acs —— K=7（64 状态）Viterbi 单步 ACS（第三类算子：控制/比较）
 *
 * 每 tile 4 个连续状态（tile t 负责 st=4t..4t+3），16 tile 覆盖 64 状态/调用。
 * 切片数据（16 字/tile）：
 *   data[0..7]  = 前驱状态路径度量 pm[8*(t&7) + j]（j=0..7）
 *   data[8]     = l0          data[9] = l1
 *   data[10]    = 16 位 trellis 符号标志（状态 k 占 4 位，bit 4k+0..3 =
 *                 O0[p0][b], O1[p0][b], O0[p1][b], O1[p1][b]；b=(t>=8)）
 *   data[11..14]= 新路径度量 npm[4t + k]
 *   data[15]    = 4 位判决（bit k = m1 > m0，对应状态 4t+k）
 *
 * 前驱：st 的 b=(st>>5)&1，p0=(st&31)<<1，p1=p0|1；每 tile 4 状态的 8 个前驱
 * 恰为 pm[8*(t&7) .. +7]。trellis 表由 host 按 wl_viterbi_tables 的
 * parity(reg&0x5B/0x79) 预计算进 data[10]，内核不做表加载。
 * 语义与 wl_viterbi_ref 的 ACS 内层逐位一致：m0=pm[p0]±l0±l1，m1=pm[p1]±l0±l1，
 * npm=max(m0,m1)，m1>m0 记 1（平局取 m0，与参考 `if (m1>m0)` 一致）。
 *
 * 无乘法，动态范围覆盖 WL_VIT_NULL(-1e9) 与 int16 LLR：%0 由 Makefile 声明为
 * [-1000000000,1000000000]。编译结果：2 段共 349 拍，输入 16 字 @0。 */
void wl_tslice_viterbi_acs(int32_t *data)
{
    int32_t l0 = data[8];
    int32_t l1 = data[9];
    uint32_t fl = (uint32_t)data[10];
    uint32_t dec = 0;
    int k;

    for (k = 0; k < 4; k++) {
        int32_t pm0 = data[2 * k + 0];
        int32_t pm1 = data[2 * k + 1];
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
        data[11 + k] = m0 + (dd & (-bit));
        dec |= (uint32_t)bit << k;
    }
    data[15] = (int32_t)dec;
}

/* QAM 映射（tiled 切片核，每 tile 1 个 RE）：
 *   data[0] = I 支路符号位组值（QPSK 1 bit / 16QAM 2 bit / 64QAM 3 bit）
 *   data[1] = Q 支路符号位组值
 *   data[2] = I 电平（Q15，即 level*32768）
 *   data[3] = Q 电平（Q15）
 * 表按 Gray 逆映射预置（与 wl_phy_map 的 ax2/ax4/ax8 同值）：
 *   QPSK  ±1/√2      → ±23170
 *   16QAM (2k-3)/√10 → -31086,-10362,31086,10362
 *   64QAM (2k-7)/√42 → -35393,-25286,-5057,-15171,25286,35393,15171,5057
 * 全部 qN-exact：host 侧 `(double)q15 * 2^-15` 是精确缩放。 */
/* wl_tslice_cmul16 —— Q15 复乘（FFT64 中间级旋转），每 tile 1 个复点：
 *   data[0] = zr, data[1] = zi   （stage1 输出，|z| <= 8192）
 *   data[2] = wr, data[3] = wi   （Q15 旋转因子，|w| <= 32767）
 *   data[4] = (zr*wr - zi*wi + 16384) >> 15
 *   data[5] = (zr*wi + zi*wr + 16384) >> 15
 * 算术与 wl_phy.c 中间级 PH_FXM_EL 逐位一致（含 +0.5LSB 舍入与算术右移）。
 * 积 ≤ 8192*32768 ≈ 2^28，两积之差 ≤ 2^29，int32 安全。 */
void wl_tslice_cmul16(int32_t *data)
{
    int32_t zr = data[0], zi = data[1];
    int32_t wr = data[2], wi = data[3];
    data[4] = (zr * wr - zi * wi + 16384) >> 15;
    data[5] = (zr * wi + zi * wr + 16384) >> 15;
}

/* ============================================================================
 * P1.2 C1：3 个 QAM 映射核由 tools/gen_slice_kernel.py 生成（放在文件末尾，
 * 保持 LDPC 大层链的 hostgen 固定基址布局不变）。
 */
#include "wl_tslice_map.inc"

/* ============================================================================
 * R1c：FFT64 中间级复乘（P2-RTL-SPEC §6 / P2.R1a 报告）
 *   wl_tslice_cmul16x8 —— 每 tile 8 复点 Q15 复乘
 *   data[0..7]=zr, data[8..15]=zi；data[16..23]=wr, data[24..31]=wi
 *   输出写回 data[0..15]；算术与 wl_phy.c 的 PH_FXM_EL 逐位一致。
 * 编译结果（R1a 探测）：129 节点 / 129 拍，输入 32 字 @0，微码 2064 字。
 * ========================================================================== */
void wl_tslice_cmul16x8(int32_t *data)
{
    int i;
    for (i = 0; i < 8; i++) {
        int32_t zr = data[i], zi = data[8 + i];
        int32_t wr = data[16 + i], wi = data[24 + i];
        data[i]     = (zr * wr - zi * wi + 16384) >> 15;
        data[8 + i] = (zr * wi + zi * wr + 16384) >> 15;
    }
}


/* ============================================================================
 * R2.0 预留内核变体（保持 cgracc kernel 布局稳定，不参与最终流水）
 *   wl_tslice_copy16_hi48：data[48..63] = data[0..15]
 *   wl_tslice_cmul16x8_w64hi：zr/zi 0..15，W64 常量 32..47
 * ========================================================================== */
void wl_tslice_copy16_hi48(int32_t *data)
{
    int i;
    for (i = 0; i < 16; i++)
        data[48 + i] = data[i];
}

void wl_tslice_cmul16x8_w64hi(int32_t *data)
{
    int i;
    for (i = 0; i < 8; i++) {
        int32_t zr = data[i], zi = data[8 + i];
        int32_t wr = data[32 + i], wi = data[40 + i];
        data[i]     = (zr * wr - zi * wi + 16384) >> 15;
        data[8 + i] = (zr * wi + zi * wr + 16384) >> 15;
    }
}

/* R2.1：中间级复乘（W64 放 48..63，避开 fft8 常驻区 16..21）。 */
void wl_tslice_cmul16x8_w64lo(int32_t *data)
{
    int i;
    for (i = 0; i < 8; i++) {
        int32_t zr = data[i], zi = data[8 + i];
        int32_t wr = data[48 + i], wi = data[56 + i];
        data[i]     = (zr * wr - zi * wi + 16384) >> 15;
        data[8 + i] = (zr * wi + zi * wr + 16384) >> 15;
    }
}

/* R2.1b：中间级复乘，W64 放 22..37、舍入常量放 38（避开 fft8 的
 * 常驻区 16..21 与 16 字 spill 区 39..54）。 */
void wl_tslice_cmul16x8_w64m(int32_t *data)
{
    int i;
    int32_t rnd = data[38];
    for (i = 0; i < 8; i++) {
        int32_t zr = data[i], zi = data[8 + i];
        int32_t wr = data[22 + i], wi = data[30 + i];
        data[i]     = (zr * wr - zi * wi + rnd) >> 15;
        data[8 + i] = (zr * wi + zi * wr + rnd) >> 15;
    }
}

/* P4.1b：BG1/Zc=80 deg19 行两相位切片核（脚本生成：tools/gen_ldpc_bg1_d19.py） */
#include "wl_tslice_d19.inc"

/* P4.2b：LTE Turbo 8 状态前向/后向递推切片核（脚本生成：tools/gen_turbo_tslice.py） */
#include "wl_tslice_turbo.inc"

/* P4.6：radix-4 DFT 蝶形 ×2（每 tile 2 个 4 点组，/4 缩放）。
 * 输入/输出区分开（避开 cgracc 调度对同址 load→store (WAR) 不建模）：
 *   输入 data[16..31]：16..19=A re, 20..23=B re, 24..27=A im, 28..31=B im
 *   （P4.6b：输入是原始 WiFi TD 采样，核内先做 (x+16)>>5 预缩）
 *   输出 data[0..15] ：0..3=A re(y0..3), 4..7=B re, 8..11=A im, 12..15=B im
 * 输出布局正好是 wl_tslice_cmul16x8 的 zr[0..7]/zi[8..15]。
 * 16 tile × 2 组 = 32 个 4 点组/调用；Y[k]=Σ_n x[n] W4^{nk}（W4=-j），每输出 >>2。 */
void wl_tslice_fft4x2(int32_t *data)
{
    int32_t ar0 = (data[16] + 16) >> 5, ar1 = (data[17] + 16) >> 5;
    int32_t ar2 = (data[18] + 16) >> 5, ar3 = (data[19] + 16) >> 5;
    int32_t br0 = (data[20] + 16) >> 5, br1 = (data[21] + 16) >> 5;
    int32_t br2 = (data[22] + 16) >> 5, br3 = (data[23] + 16) >> 5;
    int32_t ai0 = (data[24] + 16) >> 5, ai1 = (data[25] + 16) >> 5;
    int32_t ai2 = (data[26] + 16) >> 5, ai3 = (data[27] + 16) >> 5;
    int32_t bi0 = (data[28] + 16) >> 5, bi1 = (data[29] + 16) >> 5;
    int32_t bi2 = (data[30] + 16) >> 5, bi3 = (data[31] + 16) >> 5;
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

    data[0] = a0r; data[1] = a1r; data[2] = a2r; data[3] = a3r;
    data[4] = b0r; data[5] = b1r; data[6] = b2r; data[7] = b3r;
    data[8] = a0i; data[9] = a1i; data[10] = a2i; data[11] = a3i;
    data[12] = b0i; data[13] = b1i; data[14] = b2i; data[15] = b3i;
}

/* P4.8：fft8 + twiddle 融合核（fft8 完全相同的 /8 运算 + cmul16x8 的 Q15 复乘）。
 * 输入 data[0..7]=re, data[8..15]=im, data[16..23]=wr, data[24..31]=wi；
 * 输出 data[0..7]/[8..15] = ((y*w + 16384)>>15)，与 fft8 后接 cmul16x8 逐位一致。 */
void wl_tslice_fft8_tw(int32_t *data)
{
    int32_t ur, ui, vr, vi, dr, di;
    int32_t or0, oi0, or1, oi1, or2, oi2, or3, oi3;
    int32_t or4, oi4, or5, oi5, or6, oi6, or7, oi7;

    /* 第 1 级：len=8，蝶形对 (n, n+4)，输出各 /2 */
    ur = data[0]; ui = data[8]; vr = data[4]; vi = data[12];
    data[0] = (ur + vr) >> 1; data[8] = (ui + vi) >> 1;
    data[4] = (ur - vr) >> 1; data[12] = (ui - vi) >> 1;

    ur = data[1]; ui = data[9]; vr = data[5]; vi = data[13];
    data[1] = (ur + vr) >> 1; data[9] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[5] = (dr * 11585 + di * 11585) >> 15;
    data[13] = (di * 11585 - dr * 11585) >> 15;

    ur = data[2]; ui = data[10]; vr = data[6]; vi = data[14];
    data[2] = (ur + vr) >> 1; data[10] = (ui + vi) >> 1;
    data[6] = (ui - vi) >> 1; data[14] = (vr - ur) >> 1;

    ur = data[3]; ui = data[11]; vr = data[7]; vi = data[15];
    data[3] = (ur + vr) >> 1; data[11] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[7] = (di * 11585 - dr * 11585) >> 15;
    data[15] = (-(dr * 11585 + di * 11585)) >> 15;

    /* 第 2 级：len=4 */
    ur = data[0]; ui = data[8]; vr = data[2]; vi = data[10];
    data[0] = (ur + vr) >> 1; data[8] = (ui + vi) >> 1;
    data[2] = (ur - vr) >> 1; data[10] = (ui - vi) >> 1;
    ur = data[1]; ui = data[9]; vr = data[3]; vi = data[11];
    data[1] = (ur + vr) >> 1; data[9] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[3] = di >> 1; data[11] = (-dr) >> 1;

    ur = data[4]; ui = data[12]; vr = data[6]; vi = data[14];
    data[4] = (ur + vr) >> 1; data[12] = (ui + vi) >> 1;
    data[6] = (ur - vr) >> 1; data[14] = (ui - vi) >> 1;
    ur = data[5]; ui = data[13]; vr = data[7]; vi = data[15];
    data[5] = (ur + vr) >> 1; data[13] = (ui + vi) >> 1;
    dr = ur - vr; di = ui - vi;
    data[7] = di >> 1; data[15] = (-dr) >> 1;

    /* 第 3 级：len=2，输出按自然序 */
    ur = data[0]; ui = data[8]; vr = data[1]; vi = data[9];
    or0 = (ur + vr) >> 1; oi0 = (ui + vi) >> 1;
    or4 = (ur - vr) >> 1; oi4 = (ui - vi) >> 1;

    ur = data[2]; ui = data[10]; vr = data[3]; vi = data[11];
    or2 = (ur + vr) >> 1; oi2 = (ui + vi) >> 1;
    or6 = (ur - vr) >> 1; oi6 = (ui - vi) >> 1;

    ur = data[4]; ui = data[12]; vr = data[5]; vi = data[13];
    or1 = (ur + vr) >> 1; oi1 = (ui + vi) >> 1;
    or5 = (ur - vr) >> 1; oi5 = (ui - vi) >> 1;

    ur = data[6]; ui = data[14]; vr = data[7]; vi = data[15];
    or3 = (ur + vr) >> 1; oi3 = (ui + vi) >> 1;
    or7 = (ur - vr) >> 1; oi7 = (ui - vi) >> 1;

#define TW8_STORE(k, xr, xi) do {                                            \
        int32_t wr_ = data[16 + (k)];                                        \
        int32_t wi_ = data[24 + (k)];                                        \
        int32_t zr_ = (xr), zi_ = (xi);                                      \
        data[(k)] = (zr_ * wr_ - zi_ * wi_ + 16384) >> 15;                   \
        data[8 + (k)] = (zr_ * wi_ + zi_ * wr_ + 16384) >> 15;               \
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
