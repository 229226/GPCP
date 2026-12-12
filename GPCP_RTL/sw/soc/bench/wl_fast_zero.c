/* SoC 侧「清零原语」强符号覆写 —— wl_memzero / ph_zero
 *
 * 为什么需要这个文件
 * ------------------
 * wlbench core 里有两个清零点，热路径上被整段 struct 调用：
 *   - wl_memzero()（wlbench/core/wl_rng.c）：wl_state_init 清 ~12.5 MB .bss、
 *     wl_config_validate 清整个 wl_config、wl_result_pack 清结果区；
 *   - ph_zero()（wlbench/core/wl_phy.c）：wl_phy_init 清 ~3 MB 的 PHY 上下文。
 * 两者都是朴素的逐字节 `b[i] = 0`。
 *
 * 在 CVA6 上这不是小事：D-cache 是 write-through，**每个字节 store 都要发一次
 * AXI 写**，于是逐字节清零退化成 store 风暴。对一次 wlbench smoke 做 PC 直方图
 * 采样（sim/soc/tb_soc.cpp --pc-hist，60.4M 拍）得到的时间归属：
 *     wl_memzero              37.8M 拍  (62.7%)
 *     wl_phy_init -> ph_zero  12.7M 拍  (21.0%)
 *     _start（清 .bss）        3.1M 拍  ( 5.2%)
 *   真正的 PHY 计算             ~6M 拍  ( 11%)
 * 也就是说 ~89% 的仿真时间在搬 0。把同一段内存改成 8 字节一批写（64 B 展开），
 * store 数直接降到 1/8，实测 60.4M -> 12.8M 拍。
 *
 * 为什么不直接改 core
 * -------------------
 * wlbench / wlbench_cgra 的 core 是「主尺子」：host 参考、VP 校准、门禁口径都以
 * 它为基准，改它会牵动所有平台的数值基线。所以清零优化只落在 SoC 镜像里：本
 * 文件定义同名的**强符号**，链接期覆盖掉 core 里的弱符号版本（与仓库既有的
 * CGRACC_WEAK / ph_viterbi 弱化替换是同一条路径，见 sw/soc/Makefile）。
 * host 与 VP 仍用 core 的逐字节实现，因此它们的口径完全不受影响。
 *
 * 语义等价性
 * ----------
 * 两个函数的唯一职责都是「把从 p 开始的 n 个字节写成 0」。本实现只是把这段
 * 内存分成 头部（对齐到 8 B）→ 8 B×8 展开的主体 → 尾部字节 三段写，写入的
 * 地址区间与写出的值都和逐字节版**逐个字节相同**，没有读写之外的副作用，
 * 也不依赖原内存内容。故对任何调用者都是可观察行为等价（观察窗口 = 函数返回
 * 之后的那段内存）。
 *
 * 别名安全
 * --------
 * 这里用 uint64_t 指针写一段「任意类型」的对象。若在 -O2 下存在同地址的
 * 窄类型访问，严格的类型别名规则可能让编译器认为两次访问不相关。用
 * __attribute__((may_alias)) 声明别名类型（GCC / clang 都支持）把这条路径标成
 * 可别名；非 GNUC 编译器退回普通 uint64_t。
 *
 * 未对齐安全
 * ----------
 * 先按字节把头部推到 8 字节边界再走 uint64 写，主体长度按 (n - i) / 8 向下取整，
 * 剩余字节一律走尾部字节循环，因此不需要目标机支持非对齐 64 位 store。
 * （CVA6 上非对齐 sd 会走 misaligned 异常路径，裸机无处理器会很慢甚至挂死，
 * 所以这里必须自己对齐，不能依赖硬件。）
 */

#include <stdint.h>

/* core 里的原始声明（wlbench/core/wl_internal.h 与 wlbench/core/wl_phy.c）。
 * 这里重复声明而不 include 内部头，是为了让本文件只依赖公开的整数类型，
 * 不会因为 core 内部头变动而编译失败；签名若被改动，链接期会以
 * "conflicting types" 直接报错。 */
void wl_memzero(void *p, uint64_t n);
void ph_zero(void *p, uint32_t n);

#if defined(__GNUC__) || defined(__clang__)
typedef uint64_t wl_fz_word __attribute__((may_alias));
#else
typedef uint64_t wl_fz_word;
#endif

/* 默认走 8 字节批量；WL_ZERO_FAST=0 时给出逐字节 A/B 参考实现。 */
#ifndef WL_FZ_BYTEWISE
#define WL_FZ_BYTEWISE 0
#endif

/* 8 字节一批、64 B 展开的清零主体。
 * b 指向待清区间起点，n 为字节数。内部自行处理头/尾。
 *
 * WL_FZ_BYTEWISE=1 时退回逐字节实现（与 core 完全一致的参考版）。这不是
 * "另一条产品路径"，而是给门禁留的一条 A/B 对照：当 SoC 结果与 host 参考
 * 出现极小数值差时，可以直接把清零实现换回逐字节、其余一切不变地重跑一次，
 * 用"结果是否变化"来判定差异是否与本优化有关，避免把归因靠推理。
 * 由 sw/soc/Makefile 的 WL_ZERO_FAST=0 打开。 */
static void wl_fz_zero_bytes(uint8_t *b, uint64_t n)
{
#if WL_FZ_BYTEWISE
    uint64_t i;
    for (i = 0; i < n; i++) b[i] = 0;
#else
    uint64_t i = 0;

    /* 头部：逐字节推到 8 B 边界（最多 7 字节）。 */
    while (i < n && ((uintptr_t)(b + i) & 7u) != 0u) b[i++] = 0;

    {
        wl_fz_word *w = (wl_fz_word *)(void *)(b + i);
        uint64_t nw = (n - i) / 8u;      /* 可用的 8 B 字数 */
        uint64_t k = 0;

        /* 主体：每次 64 B（8 个 sd），让循环开销摊到 8 条 store 上。 */
        for (; k + 8u <= nw; k += 8u) {
            w[k + 0] = 0; w[k + 1] = 0; w[k + 2] = 0; w[k + 3] = 0;
            w[k + 4] = 0; w[k + 5] = 0; w[k + 6] = 0; w[k + 7] = 0;
        }
        for (; k < nw; k++) w[k] = 0;    /* 不足 64 B 的整字收尾 */
        i += nw * 8u;
    }

    /* 尾部：不足 8 B 的余数字节。 */
    for (; i < n; i++) b[i] = 0;
#endif
}

/* 强符号覆写 wlbench/core/wl_rng.c 的同名函数。 */
void wl_memzero(void *p, uint64_t n)
{
    if (p == (void *)0 || n == 0u) return;
    wl_fz_zero_bytes((uint8_t *)p, n);
}

/* 强符号覆写 wlbench/core/wl_phy.c 的同名函数。
 * core 的签名是 uint32_t，保持逐字节一致，转发到同一实现。 */
void ph_zero(void *p, uint32_t n)
{
    if (p == (void *)0 || n == 0u) return;
    wl_fz_zero_bytes((uint8_t *)p, (uint64_t)n);
}
