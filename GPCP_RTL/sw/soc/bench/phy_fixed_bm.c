/* phy_fixed_bm.c —— 定点 PHY 链路在 GPCP 上的运行验证（正式 bench）。
 *
 * ⚠ 当前不可构建：本台架调用 wl_phy_link_fx()（定点整链入口），该函数已随
 *   float/fixed 拆分从 wlbench/core/wl_phy_fixed.c 中移除，现只剩 wl_phy_fft_fx /
 *   wl_phy_init_fx。要恢复需按 wl_phy_link()/wl_phy_rx() 的新接口重写整链。
 *   因此已从 PROGS 移出，避免 make all 长期断在这一个文件上。
 *
 * 链路：CRC24 -> 卷积编码 -> 速率匹配 -> Gold 加扰 -> 16QAM
 *       -> IFFT -> CP -> TDL 三径 -> 噪声 -> FFT -> DMRS LS 估计
 *       -> MMSE 均衡 -> LLR -> 解扰 -> 解速率匹配 -> Viterbi -> CRC
 *
 * 结果区（8 字）：
 *   [0] magic "PXPF"        [1] 通过条数
 *   [2] 总条数              [3] 解码误比特
 *   [4] 解调误比特          [5] FFT 运算量
 *   [6] sigma2 ×1e6         [7] 每条链路周期
 */
#include <stdint.h>
#include <stddef.h>

/* Makefile 的规则只编译单个 .c，所以把定点实现直接包含进来（实现位于 wlbench/core/，
 * 变体 wlbench_cgra/core/ 下有逐字相同的副本）。
 * 它只依赖 wl_math.h（static inline），不需要 libm。 */
#include "../../../wlbench/core/wl_phy_fixed.c"

#define RESULT_BASE 0x80300000u
#define EXIT_ADDR   0x40010000u
#define EXIT_MAGIC  0x600Du

/* freestanding：GCC 会为大结构体赋值生成 memcpy/memset 调用，
 * SoC 裸机没有 libc，这里补最小实现（与 wlbench_bm 同）。 */
void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    size_t i;
    for (i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    size_t i;
    for (i = 0; i < n; i++) d[i] = (unsigned char)c;
    return dst;
}

static wl_phy_ctx_fx g_px;

static inline uint64_t rdcycle_now(void)
{
    uint64_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

int main(void)
{
    volatile uint32_t *res = (volatile uint32_t *)RESULT_BASE;
    wl_phy_cfg_fx c;
    int i, ok = 0;
    const int trials = 4;
    uint64_t t0, t1;

    memset(&c, 0, sizeof c);
    c.enable = 1;
    c.max_prb = 6;
    c.target_coded = 1024;
    c.n_sym = 14;
    c.ce_mode = 1;
    c.noise_fig_db = 7.0;
    c.ds_ns = 100.0;
    c.speed_kmh = 3.0;
    c.fc_ghz = 3.5;
    c.scs_khz = 15.0;

    wl_phy_init_fx(&g_px, &c);

    t0 = rdcycle_now();
    for (i = 0; i < trials; i++) {
        if (wl_phy_link_fx(&g_px, &c, 20.0, 4, 0.5, 0x1000u + (uint64_t)i))
            ok++;
    }
    t1 = rdcycle_now();

    res[0] = 0x46505850u;                                  /* "PXPF" */
    res[1] = (uint32_t)ok;
    res[2] = (uint32_t)trials;
    res[3] = (uint32_t)g_px.st.dec_err;
    res[4] = (uint32_t)g_px.st.raw_err;
    res[5] = (uint32_t)g_px.st.fft_ops;
    res[6] = (uint32_t)(int32_t)(g_px.st.sigma2 * 1e6);
    res[7] = (uint32_t)((t1 - t0) / (uint64_t)trials);

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
