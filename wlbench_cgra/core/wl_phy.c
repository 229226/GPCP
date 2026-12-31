/* wl_phy —— CP-OFDM 物理层链路，全部是真实基带运算
 *
 * 发端：CRC24A -> CB 分割(CRC24B) -> LDPC BG2/Zc=80 -> 打孔 + 环形速率匹配
 *       -> Gold 加扰 -> QAM 映射(38.211 星座) -> 资源映射 -> IFFT -> 加 CP
 * 信道：TDL 三径（分数时延线性插值）+ 逐径衰落 + AWGN
 * 收端：去 CP -> FFT -> DMRS 最小二乘估计 ->（可选频域平滑）
 *       -> MMSE 均衡 -> max-log LLR -> 解扰 -> 解速率匹配（逐 CB 合并）
 *       -> LDPC 归一化 min-sum(layered) -> 逐 CB CRC24B -> TB CRC24A
 *
 * 约束：只用 <stdint.h> 和 wl_math.h；固定容量数组；无 libc/libm。
 * 大临时缓冲一律文件级 static（.bss），避免 273 PRB 下的栈溢出。
 */
#include "wl_phy.h"
#include "wl_math.h"
#include "wl_bitops.h"
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
#include "cgracc_target.h"
#include "kernels.h"
#endif
#include <stddef.h>

#ifdef WL_PROFILE
/* 只用于分账：g_wl_prof[11] 记 FFT 两段间的 D$ 全失效耗时，g_wl_prof_tx[7]
 * 记调用次数（D$ 全刷 32 KiB 是链上最大的单笔固定开销之一）。
 * g_wl_prof_fx[0..7] 进一步把 64 点定点 FFT 拆到子阶段，用于判断"阵列
 * 只花 172 拍、主机胶水却上万拍"的分布。 */
extern uint64_t g_wl_prof[12];
extern uint64_t g_wl_prof_tx[8];
uint64_t g_wl_prof_fx[8];
/* P4.48：RX FFT64 专用子阶段（qre1!=0 时镜像 0/1/4 槽；5=maxabs+sc 6=输入量化 7=整调用） */
uint64_t g_wl_prof_rxf[8];
/* P3.0/P3.1：[5] 均衡+解调细分
 * 0=EQ(+打包) 1=demap 2=硬判+EVM 3=sigma2/invp 预计算 4=解包 5=AGU 建立 */
uint64_t g_wl_prof_rx5[8];
/* P3.2：[6] 解扰+解速率匹配+CB 译码细分
 * 0=LLR 解扰 1=llr_cb 清零 2=速率匹配合并+限幅 3=LDPC 译码
 * 4=CRC24B+info 回写 5=ph_cb_rx 总 6=AGU/flags 清除 */
uint64_t g_wl_prof_rx6[8];
/* P3.3：[1] 信道构建 + h_fft 细分 0=ph_ch_build 1=h_fft 补零 2=64 点 double FFT
 * 3=h_true 拷贝 + hpow/nstd */
uint64_t g_wl_prof_p1[4];
/* P3.5：[2]/[9] FFT8 硬件串链细分 0=gather 1=descriptor/array 2=scatter+sync */
uint64_t g_wl_prof_p2[4];
static inline uint32_t ph_fx_now(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}
#define RX5_T0(v) uint32_t v = ph_fx_now()
#define RX5_ACC(v, i) do { g_wl_prof_rx5[(i)] += (uint64_t)(ph_fx_now() - (v)); } while (0)
#define RX6_T0(v) uint32_t v = ph_fx_now()
#define RX6_ACC(v, i) do { g_wl_prof_rx6[(i)] += (uint64_t)(ph_fx_now() - (v)); } while (0)
#define P1_T0(v) uint32_t v = ph_fx_now()
#define P1_ACC(v, i) do { g_wl_prof_p1[(i)] += (uint64_t)(ph_fx_now() - (v)); } while (0)
#define P2_T0(v) uint32_t v = ph_fx_now()
#define P2_ACC(v, i) do { g_wl_prof_p2[(i)] += (uint64_t)(ph_fx_now() - (v)); } while (0)
#else
#define RX5_T0(v) do { } while (0)
#define RX5_ACC(v, i) do { } while (0)
#define RX6_T0(v) do { } while (0)
#define RX6_ACC(v, i) do { } while (0)
#define P1_T0(v) do { } while (0)
#define P1_ACC(v, i) do { } while (0)
#define P2_T0(v) do { } while (0)
#define P2_ACC(v, i) do { } while (0)
#endif

/* 加扰参数（38.211 §5.2.1）：固定取值，保证 host/SoC/VP 三处可复现。
 * 后续若需要真实 RNTI 语义，可提升为 wl_phy_cfg 字段。 */
#define WL_SCR_RNTI 0x4601u
#define WL_SCR_Q    0u
#define WL_SCR_NID  1u

#if WL_CGRA_LEAF
/* WL_CGRA_LEAF=1：热点改调 cgracc 可下沉的固定形状块核（C-BLK@1）。
 * 块核参数为 double/标量、数组索引全为编译期常量；host 侧以 double 交换区
 * 按块传基址。未覆盖的形状（非 4096 点 FFT、256QAM demap）仍走浮点参考路径。 */
#include "wl_cgra_blk.h"
#endif
#if defined(WL_LDPC_CGRA_PAIR)
#include "wl_ldpc_cgra.h"
#include "wl_ldpc_cgra_decode42.h"
#endif

/* ---------------------------------------------------------------- 大临时缓冲
 * 单线程 benchmark：这些数组原来在 phy_run 的栈上，273 PRB 后单个就 52 KB，
 * 合计超过常见线程栈的安全余量，故全部下沉到 .bss。
 */
static wl_ph_c s_grid_row[WL_PHY_MAX_SC];   /* 单符号资源网格行 */
static wl_ph_c s_map_tmp[WL_PHY_MAX_SC];    /* QAM 映射输出 */
static wl_ph_c s_hacc[WL_PHY_MAX_SC];       /* DMRS 累加 */
static wl_ph_c s_smooth[WL_PHY_MAX_SC];     /* 信道估计平滑 */
/* TX 编码紧凑码字（52 块 × 10 字节 = 520 B），速率匹配直接按位展开。 */
static uint8_t s_cw_pack[WL_LDPC_N_HOST / 8] __attribute__((aligned(2)));

/* ================================================================ 基础 */
void ph_zero(void *p, uint32_t n)
{
    unsigned char *b = (unsigned char *)p;
    uint32_t i;
    for (i = 0; i < n; i++) b[i] = 0;
}

/* WCC 统一 -fno-inline：这些 per-element 小 helper 必须显式 always_inline，
 * 否则每个复数运算都是一次真实调用（PC 采样约 19 万拍）。 */
#define WL_AI static inline __attribute__((always_inline))

WL_AI wl_ph_c ph_mk(double re, double im)
{
    wl_ph_c z;
    z.re = re;
    z.im = im;
    return z;
}

WL_AI wl_ph_c ph_add(wl_ph_c a, wl_ph_c b)
{
    return ph_mk(a.re + b.re, a.im + b.im);
}

WL_AI wl_ph_c ph_mul(wl_ph_c a, wl_ph_c b)
{
    return ph_mk(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}

WL_AI wl_ph_c ph_scale(wl_ph_c a, double s)
{
    return ph_mk(a.re * s, a.im * s);
}

WL_AI wl_ph_c ph_conj(wl_ph_c a)
{
    return ph_mk(a.re, -a.im);
}

WL_AI double ph_abs2(wl_ph_c a)
{
    return a.re * a.re + a.im * a.im;
}

#undef WL_AI

int ph_next_pow2(int n)
{
    int p = 64;
    while (p < n) p <<= 1;
    return p > WL_PHY_MAX_FFT ? WL_PHY_MAX_FFT : p;
}

int ph_log2i(int n)
{
    int k = 0;
    while ((1 << k) < n) k++;
    return k;
}

/* ================================================================ FFT
 * 迭代 radix-2，旋转因子按当前 n 缓存（每换一次点数重算一次）。
 */
wl_ph_c s_tw[WL_PHY_MAX_FFT / 2];
int     s_tw_n;

void ph_tw_init(int n)
{
    int k;
    double step;
    if (s_tw_n == n) return;
    step = -2.0 * WL_PI / (double)n;
    for (k = 0; k < n / 2; k++) {
        double a = step * (double)k;
        s_tw[k] = ph_mk(wl_cos(a), wl_sin(a));
    }
    s_tw_n = n;
}

#if WL_CGRA_LEAF
/* ---------------------------------------------------------------- 块核交换区
 * C-BLK@1 叶核吃 double/标量，host 侧把 wl_ph_c 拆成分离 re/im 的 double 缓冲，
 * 按块传基址；块核本体只做固定形状运算，4096 点编排 / 逐 SC / 逐符号的 host
 * 循环都在 wl_fft_blk.c / wl_scalar_blk.c 中。
 */
static double s_cgra_re[WL_PHY_MAX_FFT];
static double s_cgra_im[WL_PHY_MAX_FFT];
static double s_cgra_yr[WL_PHY_MAX_SC];
static double s_cgra_yi[WL_PHY_MAX_SC];
static double s_cgra_hr[WL_PHY_MAX_SC];
static double s_cgra_hi[WL_PHY_MAX_SC];
static double s_cgra_or[WL_PHY_MAX_SC];
static double s_cgra_oi[WL_PHY_MAX_SC];

/* 4096 点正/逆变换：整段搬入 double 交换区 -> 块核编排 -> 搬回（原地）。 */
static void ph_cgra_fft(wl_ph_c *x, int inverse)
{
    int i;

    for (i = 0; i < WL_PHY_MAX_FFT; i++) {
        s_cgra_re[i] = x[i].re;
        s_cgra_im[i] = x[i].im;
    }
    if (inverse) wl_ifft4096_blk(s_cgra_re, s_cgra_im);
    else         wl_fft4096_blk(s_cgra_re, s_cgra_im);
    for (i = 0; i < WL_PHY_MAX_FFT; i++)
        x[i] = ph_mk(s_cgra_re[i], s_cgra_im[i]);
}

/* P1.0c 严格同二进制 A/B：运行期开关（由 bench 从 0x81F00000 读入）。
 * bit0 = FFT8 走 CPU；bit1 = LDPC 走 CPU。0 = 全 CGRA（默认）。
 * 所有构建都定义（V1c CPU profile 的 bench 结果字也会回读）。 */
uint32_t g_wl_rt_cgra_off;

#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
/* ---------------------------------------------------------------- 定点 FFT64（CGRA）
 * 1 PRB 的 64 点 FFT/IFFT 走两级 8 点 FFT8 切片核（wl_tslice_fft8，16 tile）。
 * 每级块内 /8，两级合起来是 DFT/64；数据在每级前按块最大幅度自适应缩放到
 * ±8192（FFT8 的 sx16 乘法域），输出再按 64/(sc*sc2) 还原成未归一化 DFT。
 * 反变换共用同一内核路径，旋转因子取共轭，还原系数为 1/(sc*sc2)（内核已含
 * 1/64，正好是 IDFT 的 1/N）。所有整数结果在 host C 参考与 CGRA 间逐位一致
 * （见 run-wlbench-tiled-ops）。 */
extern void wl_tslice_fft8(int32_t *data);
extern void wl_tslice_fft8_spad(void);

static int32_t s_fx_fft_blk[256] __attribute__((aligned(8)));
static int32_t s_fx_fft_blk2[256] __attribute__((aligned(8))); /* stage2 独立输入/输出区 */
/* P4.49：TX core2 专用输入块（BSS 初始全零；TX 只写 [win_off,win_off+win_sc)，
 * 窗口外永远为 0 → 不再每次调用清 256 字；窗口变化时一次性重清）。 */
static int32_t s_fx_fft_blk_tx[256] __attribute__((aligned(8), section(".bss.p4_49")));
static int s_tx_win_off = -1, s_tx_win_sc = -1;
static wl_ph_c s_fx_tx_pair[2][64];
static wl_ph_c s_fx_rx_pair[2][64];
static wl_ph_c s_fx_td_pair[2][80];
static int32_t s_fft_qre2[2][64], s_fft_qim2[2][64];

/* 16 tile × 16 字切片搬运：用 AGU burst gather/scatter 一次搬完。
 * 主机缓冲按 [local word][tile] 转置存放：lane l（local word l）的 16 个
 * tile 源地址 = base + l*16 + t 连续，tstep=1 → AGU 走 64-bit burst
 * （2 tile/beat），目标 SPAD = t*128 + l。相比逐 tile DMA（~17k 拍/调用）
 * 与逐元素 AGU，burst 把 AXI 事务数压到 1/4。 */
static uint64_t s_fx_lane_e01[16];
/* 所有 FFT8 run 的形状/基址/lane 表完全相同（s_fx_fft_blk 固定），一条链路
 * 内 29 次 FFT 连续执行、中间没有其它 AGU 使用者：AGU 只需首次装载一次，
 * 之后仅发 0x0400 命令。LDPC 译码会改 AGU 配置，进 ph_cb_rx 时失效。 */
static int s_fx_fft_agu_valid;
static uint32_t s_fx_agu_base;
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
static int s_fch_cfg_valid;   /* FFT 串链常驻配置有效（LDPC/旧路径会清 0） */
extern int cgracc_target_dcache_sync(uintptr_t base);
/* 串链直接写了 SPAD（W64/数据）与 IMEM（cmul @383），打穿 cgracc 桩的
 * owner/常驻缓存；结束时失效缓存，后续任何桩都会重传常量/微码。 */
extern void cgracc_spad_invalidate(void);
#endif
static void ph_fx_agu_burst(int dir, int32_t *buf)
{
    volatile uint64_t *ctrl = (volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + 0x0400u);
    uint32_t base = (uint32_t)(uintptr_t)buf;
    uint32_t i;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *ctrl = ((uint64_t)base << 32) | 1u | ((uint32_t)(dir != 0) << 1) |
            (1u << 4) | (1u << 13);
    for (i = 0; i < 400000u; i++) {
        uint32_t st = *(volatile uint32_t *)(uintptr_t)(CGRA_TARGET_BASE + 0x0400u);
        if ((st & 2u) && !(st & 1u)) return;
    }
}
static void ph_fx_fft8_run(int32_t *buf)
{
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
    s_fch_cfg_valid = 0;
#endif
#if defined(WL_TSLICE_CPU_FFT8) || defined(WL_CGRA_TILED)
    int use_cpu = (g_wl_rt_cgra_off & 1u) != 0u;
#ifdef WL_TSLICE_CPU_FFT8
    use_cpu = 1;
#endif
    if (use_cpu) {
        /* 同算法对照（编译宏或运行期开关）：Q12 定点算法不变，只把 FFT8
         * 计算换到 CPU 核。buf 是 [local word][tile] 转置布局（AGU 的输入
         * 格式），CPU 核按 [tile][16 word] 连续布局工作，做一次 16×16 转置。 */
        extern void wl_tslice_fft8_cpu(int32_t *data);
        int32_t tmp[16];
        int t, l;
        for (t = 0; t < 16; t++) {
            for (l = 0; l < 16; l++) tmp[l] = buf[l * 16 + t];
            wl_tslice_fft8_cpu(tmp);
            for (l = 0; l < 16; l++) buf[l * 16 + t] = tmp[l];
        }
        return;
    }
#endif
#if !defined(WL_TSLICE_CPU_FFT8)
    {
        int l;
        uint32_t base = (uint32_t)(uintptr_t)buf;
        if (s_fx_lane_e01[15] == 0u) {
            for (l = 0; l < 16; l++) {
                uint32_t e0 = (uint32_t)(l * 16);      /* src_off=l*16, 非常量 */
                uint32_t e1 = (uint32_t)l << 16;       /* shift=0, dst_off=l */
                s_fx_lane_e01[l] = ((uint64_t)e1 << 32) | (uint64_t)e0;
            }
        }
        if (!s_fx_fft_agu_valid || s_fx_agu_base != base) {
            cgracc_target_gather_setup(CGRA_TARGET_BASE, base, 16u, 16u,
                                       1u, 0u, 128u, 0u, s_fx_lane_e01);
            s_fx_agu_base = base;
            s_fx_fft_agu_valid = 1;
        }
#ifdef WL_PROFILE
        { uint32_t _t = ph_fx_now(); ph_fx_agu_burst(0, buf);
          g_wl_prof_fx[5] += (uint64_t)(ph_fx_now() - _t); }
#else
        ph_fx_agu_burst(0, buf);
#endif
#ifdef WL_PROFILE
        { uint32_t _t = ph_fx_now(); wl_tslice_fft8_spad();
          g_wl_prof_fx[6] += (uint64_t)(ph_fx_now() - _t); }
        { uint32_t _t = ph_fx_now(); ph_fx_agu_burst(1, buf);
          g_wl_prof_fx[7] += (uint64_t)(ph_fx_now() - _t); }
#else
        wl_tslice_fft8_spad();
        ph_fx_agu_burst(1, buf);
#endif
#ifdef WL_PROFILE
        {
            uint32_t _t = ph_fx_now();
            (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
            g_wl_prof[11] += (uint64_t)(ph_fx_now() - _t);
            g_wl_prof_tx[7] += 1u;
            g_wl_prof_fx[7] += (uint64_t)(ph_fx_now() - _t);
        }
#else
        (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
#endif
    }
#endif
}

/* 两级之间的旋转因子用 Q15 整数表（cos/sin*32768），中间级不再经过 double：
 * 复数乘 32-bit 安全（|z|≤~12k，乘 32768 → ~4e8，差 ≤8e8 < 2^31），
 * 每 k0 组按最高位做 2 的幂 BFP 平移（目标幅值 ~4096..8191）后送第二级。 */
static int32_t s_fx_w64r[64], s_fx_w64i[64];
static int32_t s_fx_shift[8];
/* 1/p2：全部为 2 的整数次幂，double 精确。把每 group 的除法
 * K/(sc*p2) 改成 (K/sc)*inv_p2：浮点乘除 2 的幂都是精确指数运算，
 * 结果逐位不变，但每符号省 14 次 double 除法。 */
static const double ph_fx_invp2[27] = {
    8192.0, 4096.0, 2048.0, 1024.0, 512.0, 256.0, 128.0, 64.0, 32.0, 16.0,
    8.0, 4.0, 2.0, 1.0, 1.0 / 2.0, 1.0 / 4.0, 1.0 / 8.0, 1.0 / 16.0,
    1.0 / 32.0, 1.0 / 64.0, 1.0 / 128.0, 1.0 / 256.0, 1.0 / 512.0,
    1.0 / 1024.0, 1.0 / 2048.0, 1.0 / 4096.0, 1.0 / 8192.0
};
static int     s_fx_w64_ready;

/* 与 wl_sin_cos(-2πk/64) 逐位一致的 Q15 表（gcc -O2 -ffp-contract=off 生成，
 * 数值已按原逻辑做 ±32767 钳位；k=32..63 由 k=0..31 取负得到）。 */
static const int32_t s_w64r_tab[32] = {
     32767, 32610, 32138, 31357, 30274, 28899, 27246, 25330,
     23170, 20788, 18205, 15447, 12540,  9512,  6393,  3212,
         0, -3212, -6393, -9512,-12540,-15447,-18205,-20788,
    -23170,-25330,-27246,-28899,-30274,-31357,-32138,-32610,
};
static const int32_t s_w64i_tab[32] = {
         0, -3212, -6393, -9512,-12540,-15447,-18205,-20788,
    -23170,-25330,-27246,-28899,-30274,-31357,-32138,-32610,
    -32768,-32610,-32138,-31357,-30274,-28899,-27246,-25330,
    -23170,-20788,-18205,-15447,-12540, -9512, -6393, -3212,
};

static void ph_fx_w64_init(void)
{
    int k;
    if (s_fx_w64_ready) return;
    for (k = 0; k < 32; k++) {
        s_fx_w64r[k] = s_w64r_tab[k];
        s_fx_w64i[k] = s_w64i_tab[k];
        s_fx_w64r[k + 32] = -s_fx_w64r[k];
        s_fx_w64i[k + 32] = -s_fx_w64i[k];
    }
    s_fx_w64_ready = 1;
}

#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
/* ---- R2.2：FFT64 全流水硬件串链（一笔 0x0540 描述符/2 符号）----
 * SPAD 布局：0..15 数据、16..21 fft8 常驻区、22..37 W64、38 舍入 0x4000、
 * 39..54 fft8 spill、64..79 stage1 副本(bank1)。
 * w64m 微码固定在 IMEM row 383（129 行到 511）；NR 用核最大 160 行，不会
 * 覆盖顶部。lane 表 32 项常驻：0..15 copy、16..23 shuffle、24..31 gather/
 * scatter（8 lanes × 两遍）；阶段表/uop 常驻，仅当 LDPC/旧路径等重配后
 * （s_fch_cfg_valid=0）重装。 */
extern uint32_t cgracc_stub_err;
#define PH_CH_REG32(a) (*(volatile uint32_t *)(uintptr_t)(CGRA_TARGET_BASE + (a)))
#define PH_CH_REG64(a) (*(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + (a)))
#define PH_CH_ROW_CMUL 383u
static int s_fch_ready;
static int8_t s_fch_sh[16];   /* 硬件 BFP 回读的每 tile 移位量 */

static uint32_t ph_fch_stg_row(uint32_t cyc, uint32_t row)
{
    return (cyc & 0xFFFFu) | ((row & 0x1FFu) << 16);
}
static uint32_t ph_fch_stg_agu(uint32_t src, uint32_t dst, uint32_t tm1,
                               uint32_t lm1, uint32_t dual, uint32_t t128)
{
    return (src & 0x7FFu) | ((dst & 0x7FFu) << 11) | ((tm1 & 0xFu) << 22) |
           ((lm1 & 0xFu) << 26) | ((dual & 1u) << 30) | ((t128 & 1u) << 31);
}
static uint16_t ph_fch_uop_row(uint32_t stg)
{
    return (uint16_t)(2u | ((stg & 7u) << 13));
}
static uint16_t ph_fch_uop_agu(uint32_t stg, uint32_t lb)
{
    return (uint16_t)(1u | ((lb & 0x3Fu) << 4) | (1u << 12) | ((stg & 7u) << 13));
}
static uint16_t ph_fch_uop_bfp(uint32_t stg)
{
    /* seq AGU op + bit12（扩展） + bit3（BFP，区别于 shuffle/copy）。 */
    return (uint16_t)(1u | (1u << 3) | (1u << 12) | ((stg & 7u) << 13));
}

/* lane 表 32 项常驻布局（见上）：copy 0..15、shuffle 16..23、gather 24..31 */
static void ph_fch_prog_lanes(void)
{
    uint32_t l;
    for (l = 0; l < 16u; l++)
        PH_CH_REG64(0x0420u + 8u * l) = (uint64_t)l | ((uint64_t)(64u + l) << 48);
    for (l = 0; l < 8u; l++)
        PH_CH_REG64(0x0420u + 8u * (16u + l)) =
            (uint64_t)(l * 128u) | ((uint64_t)l << 48);
    for (l = 0; l < 8u; l++)
        PH_CH_REG64(0x0420u + 8u * (24u + l)) =
            (uint64_t)(l * 16u) | ((uint64_t)l << 48);
}

static void ph_fch_prog_ops(void)
{
    PH_CH_REG64(0x0560u) = ph_fch_stg_row(172u, 0u);
    PH_CH_REG64(0x0568u) = ph_fch_stg_agu(0u, 0u, 15u, 15u, 0u, 1u);
    PH_CH_REG64(0x0570u) = ph_fch_stg_agu(64u, 0u, 7u, 7u, 0u, 0u);
    PH_CH_REG64(0x0578u) = ph_fch_stg_agu(72u, 8u, 7u, 7u, 0u, 0u);
    PH_CH_REG64(0x0580u) = ph_fch_stg_row(129u, PH_CH_ROW_CMUL);
    PH_CH_REG64(0x0588u) = ph_fch_stg_agu(1088u, 1024u, 7u, 7u, 0u, 0u);
    PH_CH_REG64(0x0590u) = ph_fch_stg_agu(1096u, 1032u, 7u, 7u, 0u, 0u);
    PH_CH_REG64(0x0598u) = 0ull;   /* 阶段 7：BFP uop 占位（字段不用） */

    PH_CH_REG64(0x0600u) = (uint64_t)ph_fch_uop_row(0u);
    PH_CH_REG64(0x0608u) = 3ull;
    PH_CH_REG64(0x0610u) = (uint64_t)ph_fch_uop_agu(1u, 0u);
    PH_CH_REG64(0x0618u) = (uint64_t)ph_fch_uop_agu(2u, 16u);
    PH_CH_REG64(0x0620u) = (uint64_t)ph_fch_uop_agu(3u, 16u);
    PH_CH_REG64(0x0628u) = (uint64_t)ph_fch_uop_agu(5u, 16u);
    PH_CH_REG64(0x0630u) = (uint64_t)ph_fch_uop_agu(6u, 16u);
    PH_CH_REG64(0x0638u) = (uint64_t)ph_fch_uop_row(4u);
    PH_CH_REG64(0x0640u) = 3ull;
    PH_CH_REG64(0x0648u) = (uint64_t)ph_fch_uop_bfp(7u);
    PH_CH_REG64(0x0650u) = (uint64_t)ph_fch_uop_row(0u);
    PH_CH_REG64(0x0658u) = 3ull;
    PH_CH_REG64(0x0660u) = 0ull;
}

static void ph_fch_load_w64(void)
{
    /* 只写 22..38（W64 实/虚 + 舍入），不动 16..21 的 fft8 常量池：
     * 常量由 wl_tslice_fft8_spad() 广播上传并保持有效（owner=23）。 */
    uint32_t blk[17];
    int t, n0;
    for (t = 0; t < 16; t++) {
        int k1 = t & 7;
        for (n0 = 0; n0 < 8; n0++) {
            int ix = (k1 * n0) & 63;
            blk[n0] = (uint32_t)s_fx_w64r[ix];
            blk[8 + n0] = (uint32_t)s_fx_w64i[ix];
        }
        blk[16] = 0x4000u;
        if (cgracc_target_upload(CGRA_TARGET_BASE, (uint32_t)(t * 128 + 22),
                                 blk, 17u))
            cgracc_stub_err++;
    }
}

static void ph_fch_load_cmul(void)
{
    if (cgracc_target_load_segment_bcast(CGRA_TARGET_BASE,
            wl_tslice_cmul16x8_w64m_prog_b, 129u, PH_CH_ROW_CMUL * 16u))
        cgracc_stub_err++;
}

static void ph_fx_chain_init(void)
{
    int l;
    if (s_fch_ready) return;
    ph_fx_w64_init();
    for (l = 0; l < 16; l++) {
        uint32_t e0 = (uint32_t)(l * 16);
        uint32_t e1 = (uint32_t)l << 16;
        s_fx_lane_e01[l] = ((uint64_t)e1 << 32) | (uint64_t)e0;
    }
    wl_tslice_fft8_spad();   /* 装 fft8 IMEM/常量（并空跑一次，172 拍，仅初始化） */
    ph_fch_load_cmul();
    ph_fch_load_w64();
    ph_fch_prog_lanes();
    ph_fch_prog_ops();
    s_fch_ready = 1;
    s_fch_cfg_valid = 1;
}

/* LDPC/旧路径重配了 IMEM/SPAD/AGU/序列器后全量恢复常驻配置。 */
static void ph_fx_chain_reload(void)
{
    wl_tslice_fft8_spad();
    ph_fch_load_cmul();
    ph_fch_load_w64();
    ph_fch_prog_lanes();
    ph_fch_prog_ops();
    s_fch_cfg_valid = 1;
}

/* 8-lane × 16-tile 一遍搬运（lane 基址 24）：RAM↔SPAD，dstbase 0/8 选半区。 */
static void ph_fch_agu_go(int dir, uint32_t src_bytes, uint32_t dstbase,
                          uint32_t lanes, uint32_t lane_base)
{
    uint32_t i;
    PH_CH_REG64(0x0408u) = ((uint64_t)lanes << 32) | 16u;
    PH_CH_REG64(0x0418u) = ((uint64_t)dstbase << 32) | 128u;  /* tdst=128 */
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    PH_CH_REG64(0x0400u) = ((uint64_t)src_bytes << 32) | 1u |
                           ((uint32_t)(dir != 0) << 1) | ((lane_base & 0x3Fu) << 6) |
                           (1u << 13);
    for (i = 0; i < 400000u; i++) {
        uint32_t st = PH_CH_REG32(0x0400u);
        if ((st & 2u) && !(st & 1u)) return;
    }
}

static void ph_fx_chain_run(int32_t *in, int32_t *out, int out_off, int out_sc)
{
    uint32_t i;
    ph_fx_chain_init();
    if (!s_fch_cfg_valid) ph_fx_chain_reload();
    P2_T0(_p2g);
    /* gather：8-lane × 2 遍（行 0..7 → SPAD 字 0..7；行 8..15 → 字 8..15） */
    PH_CH_REG64(0x0410u) = 1ull;                         /* tstep=1, mod=0 */
    ph_fch_agu_go(0, (uint32_t)(uintptr_t)in, 0u, 8u, 24u);
    ph_fch_agu_go(0, (uint32_t)(uintptr_t)(in + 128), 8u, 8u, 24u);
    P2_ACC(_p2g, 0);
    P2_T0(_p2r);
    PH_CH_REG32(0x055Cu) = 1u;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    PH_CH_REG64(0x0540u) = (1ull << 62);
    for (i = 0; i < 400000u; i++) {
        uint32_t st = PH_CH_REG32(0x0540u);
        if ((st & 2u) && !(st & 1u)) break;
    }
    PH_CH_REG32(0x055Cu) = 0u;
    P2_ACC(_p2r, 1);
    P2_T0(_p2s);
    {
        uint32_t w0 = PH_CH_REG32(0x05E0u), w1 = PH_CH_REG32(0x05E4u);
        uint32_t w2 = PH_CH_REG32(0x05E8u), w3 = PH_CH_REG32(0x05ECu);
        int q;
        for (q = 0; q < 4; q++) {
            s_fch_sh[q]      = (int8_t)(w0 >> (8 * q));
            s_fch_sh[4 + q]  = (int8_t)(w1 >> (8 * q));
            s_fch_sh[8 + q]  = (int8_t)(w2 >> (8 * q));
            s_fch_sh[12 + q] = (int8_t)(w3 >> (8 * q));
        }
    }
    PH_CH_REG64(0x0410u) = 1ull;
    {
        /* P4.50：RX 输出只回写实际使用的 word 行（word = bin>>3）；
         * TX 全窗口 out_sc=0 仍 8 个 word 全写。lanes 用 lane 表 24+k 起。 */
        int k0s = 0, k0n = 8;
        if (out_sc > 0) {
            k0s = out_off >> 3;
            k0n = ((out_off + out_sc - 1) >> 3) - k0s + 1;
        }
        ph_fch_agu_go(1, (uint32_t)(uintptr_t)out, 0u, (uint32_t)k0n, 24u + (uint32_t)k0s);
        ph_fch_agu_go(1, (uint32_t)(uintptr_t)(out + 128), 8u, (uint32_t)k0n, 24u + (uint32_t)k0s);
    }
    /* 还原 AGU 形状/目的基址到原 gather_setup 结束态（dstbase=0、tdst=128）：
     * LDPC 小层驱动假定 TDST=128 且从不重写它（reset 值）。 */
    PH_CH_REG64(0x0418u) = 128ull;
    PH_CH_REG64(0x0408u) = ((uint64_t)16u << 32) | 16u;
    PH_CH_REG64(0x0410u) = 1ull;
    /* 串链改写了 AGU lane 表（静态 copy/shuffle/gather 表），旧 fft8 路径
     * 的 base 缓存必须失效，否则同一 s_fx_fft_blk 地址会跳过 gather_setup
     * 用错 lane 表。 */
    s_fx_fft_agu_valid = 0;
    cgracc_spad_invalidate();
    (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
    P2_ACC(_p2s, 2);
}
#endif

#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
/* ---- P3.1/P3.1b：64QAM max-log demap 下沉（三组 tslice 核 + AGU burst 搬运）----
 * 三核 wl_tslice_demap64_g0/g1/g2：每 tile 1 SC，16 tile = 16 SC/批；输入
 * spad[0..3]=yr,yi,i1,i0，输出 g0→spad[4,5]、g1→spad[6,7]、g2→spad[8,9]
 * （实轴/虚轴各 1 个 LLR）。结果与 fx_demap_axis3 + fx_llr_d2 逐位一致。
 * 主机缓冲转置存放：s_dm_in[b][lane*16+tile]（lane 0..3），
 * s_dm_out[b][word*16+tile]（word 0..5 = g0r,g0i,g1r,g1i,g2r,g2i）。
 * 核主序（g0×nbatch → g1×nbatch → g2×nbatch）：IMEM 每槽只切 2 次；
 * 每批 gather 4 lane / scatter 2 lane 均走 AGU burst（16-beat）。
 * P3.1b：EVM 在 pass1 贴近 EQ 用 32-bit 精确切片计算；pass3 合并解包 + 6-bit 展开硬判，
 * 删去 yr/yi/dst 三数组与 pass3 对转置输入的二次读取。 */
static int32_t s_dm_in[10][64] __attribute__((aligned(8)));
static int32_t s_dm_out[10][96] __attribute__((aligned(8)));
static uint64_t s_dm_lane_in[4], s_dm_lane_out[6];
extern void wl_tslice_demap64_g0_spad(void);
extern void wl_tslice_demap64_g1_spad(void);
extern void wl_tslice_demap64_g2_spad(void);

/* lane 表（每次 [5] 重装：FFT 串链用满 32 项，0..3/8..13 会被其覆盖）：
 *   0..3  gather-in ：lane l → src_off=l*16，dst_off=l
 *   8..13 scatter-out：lane 8+k → src_off=k*16，dst_off=4+k（g0r..g2i） */
static void ph_dm_agu_setup(void)
{
    int l;
    for (l = 0; l < 4; l++)
        s_dm_lane_in[l] = ((uint64_t)(uint32_t)l << 48) |
                          (uint64_t)(uint32_t)(l * 16);
    for (l = 0; l < 6; l++)
        s_dm_lane_out[l] = ((uint64_t)(uint32_t)(4 + l) << 48) |
                           (uint64_t)(uint32_t)(l * 16);
    cgracc_target_gather_load(CGRA_TARGET_BASE, 0u, s_dm_lane_in, 4u);
    cgracc_target_gather_load(CGRA_TARGET_BASE, 8u, s_dm_lane_out, 6u);
    cgracc_target_gather_tstep(CGRA_TARGET_BASE, 1u, 0u);
    cgracc_target_gather_dst(CGRA_TARGET_BASE, 128u, 0u);
}

static void ph_dm_agu_go(uint32_t dir, const void *buf, uint32_t lanes,
                         uint32_t lane_base)
{
    volatile uint64_t *ctrl =
        (volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + 0x0400u);
    uint32_t i;
    cgracc_target_gather_tiles(CGRA_TARGET_BASE, 16u, lanes);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *ctrl = ((uint64_t)(uint32_t)(uintptr_t)buf << 32) | 1u |
            ((dir & 1u) << 1) | (1u << 4) | ((lane_base & 0x3Fu) << 6) |
            (1u << 13);
    for (i = 0; i < 400000u; i++) {
        uint32_t st = *(volatile uint32_t *)(uintptr_t)(CGRA_TARGET_BASE + 0x0400u);
        if ((st & 2u) && !(st & 1u)) return;
    }
    cgracc_stub_err++;
}
#endif

#define WL_AI static inline __attribute__((always_inline))
WL_AI int32_t ph_fx_rd(double v)
{
    /* round-half-away-from-zero，无分支：copysign 给 ±0.5，fcvt 用 rtz。
     * 与旧的 v>=0?+0.5:-0.5 逐位一致（-0.0 也取 +0.5，截断为 0）。 */
    return (int32_t)(v + __builtin_copysign(0.5, v));
}
/* P4.48：fcvt.w.d 的 round-to-nearest-even 单指令版本：与 ph_fx_rd 的
 * +copysign(0.5)+rtz 除「精确 .5 边界」外逐位一致（双精度随机乘积命中
 * 精确 .5 的概率 ~2^-52；FFT 输入路径实测 296 字门禁一致）。 */
WL_AI int32_t ph_fx_rd_rne(double v)
{
    int32_t r;
    __asm__("fcvt.w.d %0, %1, rne" : "=r"(r) : "f"(v));
    return r;
}
WL_AI int32_t ph_fx_lshift(int32_t v, int sh)
{
    if (sh >= 0) return v << sh;
    {
        int k = -sh;
        return (v + (1 << (k - 1))) >> k;
    }
}
#undef WL_AI

/* 共享核心：x 为 64 点复数（double），inverse=1 反变换。
 *   win_sc>0：只有 [win_off, win_off+win_sc) 是输入（其余 bin 视为 0）——TX 映射
 *             只填 n_sc 个 SC，省掉 52 个零点的 double→int 转换与扫描；
 *   win_sc<=0：全 64 bin（h_fft / RX FFT）；
 *   qre/qim 非 NULL：输出 Q12 整数（RX 定点数据链，不再转回 double）；
 *   否则把 double 结果写回 x（TX IFFT / h_fft）。 */
static void ph_fft64_fx_core(wl_ph_c *x, int inverse, int win_off, int win_sc,
                             int32_t *qre, int32_t *qim)
{
    int i, n0, k0, k1;
    int lo = (win_sc > 0) ? win_off : 0;
    int hi = (win_sc > 0) ? (win_off + win_sc) : 64;
    double maxabs = 0.0, sc;

    ph_fx_w64_init();
    for (i = lo; i < hi; i++) {
        double a = __builtin_fabs(x[i].re);
        double b = __builtin_fabs(x[i].im);
        if (a > maxabs) maxabs = a;
        if (b > maxabs) maxabs = b;
    }
    if (maxabs <= 0.0) {
        if (qre != 0) {
            for (i = 0; i < 64; i++) { qre[i] = 0; qim[i] = 0; }
        }
        return;
    }
    sc = 8192.0 / maxabs;

    /* 输入按 [word][tile] 转置写入 stage1 tiles 0..7（16 字全覆盖，窗口外
     * 必须为 0）；tile 8..15 留给 stage2 输出，两段不冲突。
     * 全窗口（RX FFT / h_fft）时 128 字全部会被写入，无需先清零。 */
    if (win_sc > 0) {
        for (i = 0; i < 128; i++) s_fx_fft_blk[i] = 0;
    }
    for (i = lo; i < hi; i++) {
        wl_ph_c v = x[i];
        int t = i & 7, w = i >> 3;
        s_fx_fft_blk[w * 16 + t] = ph_fx_rd(v.re * sc);
        s_fx_fft_blk[(8 + w) * 16 + t] =
            ph_fx_rd((inverse ? -v.im : v.im) * sc);
    }
    ph_fx_fft8_run(s_fx_fft_blk);

    /* 中间级：读 stage1(tile0..7) 的 8 个 FFT8 输出，Q15 旋转 + 2^k BFP，
     * 结果写到 tile8..15（同一缓冲、不覆盖输入）。
     * k0=0 的 twiddle 恒 1，直接特化；其余 k0 的 m=n0*k0 最大 49，无需 &63。 */
    for (k0 = 0; k0 < 8; k0++) {
        int32_t br[8], bi[8], mb = 0, t;
        int bl = 0, sh;
        const int32_t *pr = &s_fx_fft_blk[k0 * 16];
        const int32_t *pi = &s_fx_fft_blk[(8 + k0) * 16];
        if (k0 == 0) {
            for (n0 = 0; n0 < 8; n0++) {
                int32_t rr = pr[n0], ii = pi[n0];
                int32_t ar = rr >= 0 ? rr : -rr;
                int32_t ai = ii >= 0 ? ii : -ii;
                br[n0] = rr; bi[n0] = ii;
                if (ar > mb) mb = ar;
                if (ai > mb) mb = ai;
            }
        } else {
            int m = 0;
            for (n0 = 0; n0 < 8; n0++) {
                int32_t zr = pr[n0], zi = pi[n0];
                int32_t rr, ii, ar, ai;
                rr = (zr * s_fx_w64r[m] - zi * s_fx_w64i[m] + 16384) >> 15;
                ii = (zr * s_fx_w64i[m] + zi * s_fx_w64r[m] + 16384) >> 15;
                br[n0] = rr; bi[n0] = ii;
                ar = rr >= 0 ? rr : -rr;
                ai = ii >= 0 ? ii : -ii;
                if (ar > mb) mb = ar;
                if (ai > mb) mb = ai;
                m += k0;
            }
        }
        t = mb;
        while (t > 0) { t >>= 1; bl++; }
        sh = (bl > 0) ? (13 - bl) : 0;
        s_fx_shift[k0] = sh;
        for (n0 = 0; n0 < 8; n0++) {
            s_fx_fft_blk[n0 * 16 + (8 + k0)] = ph_fx_lshift(br[n0], sh);
            s_fx_fft_blk[(8 + n0) * 16 + (8 + k0)] = ph_fx_lshift(bi[n0], sh);
        }
    }
    ph_fx_fft8_run(s_fx_fft_blk);

    for (k0 = 0; k0 < 8; k0++) {
        int sh = s_fx_shift[k0];
        double g = ((inverse ? 1.0 : 64.0) / sc) * ph_fx_invp2[sh + 13];
        if (qre != 0) {
            /* 每 bin 一次 int64 乘（Q12 输出），替代 double 乘 + fcvt。
             * gq = g*2^28（Q16 of Q12），vr*gq >> 16 = round(vr*g*4096)。 */
            int32_t gq = (int32_t)(g * 268435456.0 + 0.5);
            for (k1 = 0; k1 < 8; k1++) {
                int32_t vr = s_fx_fft_blk[k1 * 16 + (8 + k0)];
                int32_t vi = s_fx_fft_blk[(8 + k1) * 16 + (8 + k0)];
                qre[k0 + 8 * k1] =
                    (int32_t)(((int64_t)vr * gq + 32768) >> 16);
                if (inverse) vi = -vi;
                qim[k0 + 8 * k1] =
                    (int32_t)(((int64_t)vi * gq + 32768) >> 16);
            }
        } else {
            for (k1 = 0; k1 < 8; k1++) {
                wl_ph_c z;
                z.re = (double)s_fx_fft_blk[k1 * 16 + (8 + k0)] * g;
                z.im = (double)s_fx_fft_blk[(8 + k1) * 16 + (8 + k0)] * g;
                if (inverse) z.im = -z.im;
                x[k0 + 8 * k1] = z;
            }
        }
    }
}

/* 双符号批处理：一次 stage1/stage2 内核跑两个 64 点 FFT。
 * 布局：符号 A 用 tile 0..7，符号 B 用 tile 8..15（每 tile 一个 FFT8 块）。
 * stage1 结果留在 s_fx_fft_blk；中间级按 k0 读 stage1 的 word k0、
 * 写 stage2 输入到独立的 s_fx_fft_blk2（A: tile k0，B: tile 8+k0），
 * 避免覆盖 stage1；stage2 后再分开输出。
 * 与单符号 core 的算术逐位一致，仅减少内核/AGU 调用次数。 */
static void ph_fft64_fx_core2(wl_ph_c *x0, wl_ph_c *x1, int inverse,
                              int win_off, int win_sc,
                              int32_t *qre0, int32_t *qim0,
                              int32_t *qre1, int32_t *qim1,
                              wl_ph_c *out0, wl_ph_c *out1,
                              int out_off, int out_sc)
{
    int i, k0, k1, s;
    int lo = (win_sc > 0) ? win_off : 0;
    int hi = (win_sc > 0) ? (win_off + win_sc) : 64;
    int32_t *blk = (qre1 != 0) ? s_fx_fft_blk : s_fx_fft_blk_tx;
    double max0 = 0.0, max1 = 0.0, sc0, sc1;
    int shv[2][8];
#ifdef WL_PROFILE
    uint32_t _ta, _tb, _t0, _tm;
#endif

    ph_fx_w64_init();
#ifdef WL_PROFILE
    _ta = ph_fx_now(); _t0 = _ta;
#endif
    /* 无分支 fmax.d 求 maxabs：条件分支在随机信号上误预测率高。 */
    for (i = lo; i < hi; i++) {
        double a0 = __builtin_fabs(x0[i].re), b0 = __builtin_fabs(x0[i].im);
        double a1 = __builtin_fabs(x1[i].re), b1 = __builtin_fabs(x1[i].im);
        __asm__("fmax.d %0, %1, %2" : "=f"(max0) : "f"(max0), "f"(a0));
        __asm__("fmax.d %0, %1, %2" : "=f"(max0) : "f"(max0), "f"(b0));
        __asm__("fmax.d %0, %1, %2" : "=f"(max1) : "f"(max1), "f"(a1));
        __asm__("fmax.d %0, %1, %2" : "=f"(max1) : "f"(max1), "f"(b1));
    }
    sc0 = (max0 > 0.0) ? 8192.0 / max0 : 1.0;
    sc1 = (max1 > 0.0) ? 8192.0 / max1 : 1.0;
#ifdef WL_PROFILE
    if (qre1 != 0) { _tm = ph_fx_now(); g_wl_prof_rxf[5] += (uint64_t)(_tm - _ta); }
#endif

    if (qre1 != 0) {
        /* RX 全窗口（win_sc=0）会写满 256 字；窗口模式才需要清。 */
        if (win_sc > 0)
            for (i = 0; i < 256; i++) blk[i] = 0;
    } else if (((g_wl_rt_cgra_off & 1u) != 0u) ||
               s_tx_win_off != win_off || s_tx_win_sc != win_sc) {
        /* TX 专用块：CGRA 模式首用/窗口变化清一次（窗口外恒 0）；
         * CPU 对照模式的 FFT8 会原地转置整个 256 字缓冲，必须每次重清。 */
        for (i = 0; i < 256; i++) blk[i] = 0;
        s_tx_win_off = win_off;
        s_tx_win_sc = win_sc;
    }
    if (win_sc <= 0 && lo == 0 && hi == 64) {
        /* RX 全窗口：8× 展开，地址/索引变常量偏移，消除每点地址计算。 */
        const double sc0i = inverse ? -sc0 : sc0;
        const double sc1i = inverse ? -sc1 : sc1;
        int w;
        for (w = 0; w < 8; w++) {
            const wl_ph_c *p0 = x0 + (w << 3);
            const wl_ph_c *p1 = x1 + (w << 3);
            int32_t *o0r = blk + (w << 4);
            int32_t *o0i = blk + ((8 + w) << 4);
            int32_t *o1r = o0r + 8;
            int32_t *o1i = o0i + 8;
#define PH_QPT(T) do { \
                wl_ph_c _v0 = p0[(T)], _v1 = p1[(T)]; \
                o0r[(T)] = ph_fx_rd_rne(_v0.re * sc0); \
                o0i[(T)] = ph_fx_rd_rne(_v0.im * sc0i); \
                o1r[(T)] = ph_fx_rd_rne(_v1.re * sc1); \
                o1i[(T)] = ph_fx_rd_rne(_v1.im * sc1i); \
            } while (0)
            PH_QPT(0); PH_QPT(1); PH_QPT(2); PH_QPT(3);
            PH_QPT(4); PH_QPT(5); PH_QPT(6); PH_QPT(7);
#undef PH_QPT
        }
    } else {
        const double sc0i = inverse ? -sc0 : sc0;
        const double sc1i = inverse ? -sc1 : sc1;
        for (i = lo; i < hi; i++) {
            int t = i & 7, w = i >> 3;
            wl_ph_c v0 = x0[i], v1 = x1[i];
            blk[w * 16 + t] = ph_fx_rd_rne(v0.re * sc0);
            blk[(8 + w) * 16 + t] = ph_fx_rd_rne(v0.im * sc0i);
            blk[w * 16 + 8 + t] = ph_fx_rd_rne(v1.re * sc1);
            blk[(8 + w) * 16 + 8 + t] = ph_fx_rd_rne(v1.im * sc1i);
        }
    }
#ifdef WL_PROFILE
    _tb = ph_fx_now(); g_wl_prof_fx[0] += (uint64_t)(_tb - _ta);
    if (qre1 != 0) {
        g_wl_prof_rxf[0] += (uint64_t)(_tb - _ta);
        g_wl_prof_rxf[6] += (uint64_t)(_tb - _tm);
    }
    _ta = _tb;
#endif
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
    if ((g_wl_rt_cgra_off & 1u) == 0u) {
        ph_fx_chain_run(blk, s_fx_fft_blk2, out_off, out_sc);
#ifdef WL_PROFILE
        _tb = ph_fx_now(); g_wl_prof_fx[1] += (uint64_t)(_tb - _ta);
        if (qre1 != 0) g_wl_prof_rxf[1] += (uint64_t)(_tb - _ta);
        g_wl_prof_fx[2] += 0u; g_wl_prof_fx[3] += 0u;
        _ta = _tb;   /* f[4] 从链结束起算 */
#endif
        for (s = 0; s < 2; s++)
            for (k0 = 0; k0 < 8; k0++)
                shv[s][k0] = (int)s_fch_sh[s * 8 + k0];
    } else
#endif
    {
    ph_fx_fft8_run(blk);
#ifdef WL_PROFILE
    _ta = ph_fx_now(); g_wl_prof_fx[1] += (uint64_t)(_ta - _tb);
#endif

    /* 中间级：每 (符号 s, 组 k0) 8 个 Q15 复乘 + 组内 2^k BFP。全展开写死 8 个
     * 元素，16 个中间值留在寄存器里（原实现用 br[8]/bi[8] 栈数组 + 逐元素
     * 分支，~570 拍/组；展开后 ~120 拍/组，算术与逐元素版逐位一致）。 */
#define PH_FXM_EL(N)                                                      \
    do {                                                                  \
        const int m_ = (N) * k0;                                          \
        int32_t zr_ = pr[N], zi_ = pi[N];                                 \
        r##N = (zr_ * s_fx_w64r[m_] - zi_ * s_fx_w64i[m_] + 16384) >> 15; \
        i##N = (zr_ * s_fx_w64i[m_] + zi_ * s_fx_w64r[m_] + 16384) >> 15; \
    } while (0)
#define PH_FXM_MB(N)                                                      \
    do {                                                                  \
        int32_t a_ = r##N < 0 ? -r##N : r##N;                             \
        if (a_ > mb) mb = a_;                                             \
        a_ = i##N < 0 ? -i##N : i##N;                                     \
        if (a_ > mb) mb = a_;                                             \
    } while (0)
#define PH_FXM_ST(N)                                                      \
    do {                                                                  \
        dst[(N) * 16] = ph_fx_lshift(r##N, sh);                           \
        dst[(N) * 16 + 128] = ph_fx_lshift(i##N, sh);                     \
    } while (0)

    for (s = 0; s < 2; s++) {
        const int tb = s ? 8 : 0;
        int32_t *dstb = s_fx_fft_blk2 + tb;
        for (k0 = 0; k0 < 8; k0++) {
            const int32_t *pr = blk + k0 * 16 + tb;
            const int32_t *pi = pr + 128;
            int32_t *dst = dstb + k0;
            int32_t mb = 0, t, bl = 0, sh;
            int32_t r0, r1, r2, r3, r4, r5, r6, r7;
            int32_t i0, i1, i2, i3, i4, i5, i6, i7;
            if (k0 == 0) {
                r0 = pr[0]; i0 = pi[0]; r1 = pr[1]; i1 = pi[1];
                r2 = pr[2]; i2 = pi[2]; r3 = pr[3]; i3 = pi[3];
                r4 = pr[4]; i4 = pi[4]; r5 = pr[5]; i5 = pi[5];
                r6 = pr[6]; i6 = pi[6]; r7 = pr[7]; i7 = pi[7];
            } else {
                PH_FXM_EL(0); PH_FXM_EL(1); PH_FXM_EL(2); PH_FXM_EL(3);
                PH_FXM_EL(4); PH_FXM_EL(5); PH_FXM_EL(6); PH_FXM_EL(7);
            }
            PH_FXM_MB(0); PH_FXM_MB(1); PH_FXM_MB(2); PH_FXM_MB(3);
            PH_FXM_MB(4); PH_FXM_MB(5); PH_FXM_MB(6); PH_FXM_MB(7);
            t = mb;
            while (t > 0) { t >>= 1; bl++; }
            sh = (bl > 0) ? (13 - bl) : 0;
            shv[s][k0] = sh;
            PH_FXM_ST(0); PH_FXM_ST(1); PH_FXM_ST(2); PH_FXM_ST(3);
            PH_FXM_ST(4); PH_FXM_ST(5); PH_FXM_ST(6); PH_FXM_ST(7);
        }
    }
#undef PH_FXM_EL
#undef PH_FXM_MB
#undef PH_FXM_ST
#ifdef WL_PROFILE
    _tb = ph_fx_now(); g_wl_prof_fx[2] += (uint64_t)(_tb - _ta);
#endif
    ph_fx_fft8_run(s_fx_fft_blk2);
#ifdef WL_PROFILE
    _ta = ph_fx_now(); g_wl_prof_fx[3] += (uint64_t)(_ta - _tb);
#endif
    }

    if (qre1 != 0) {
        /* Q12 输出路径（RX FFT / h_fft）：int64 乘 + 四舍五入右移，展开 8 个 bin。 */
        for (s = 0; s < 2; s++) {
            const int tb = s ? 8 : 0;
            const double sc = s ? sc1 : sc0;
            const double gbase = (inverse ? 1.0 : 64.0) / sc;
            int32_t *qp = s ? qre1 : qre0;
            int32_t *ip = s ? qim1 : qim0;
            int32_t gq[8];
            /* P4.48：先按 k0 预计算 gq；再以 k1 为外层、k0 为内层（同 word
             * 的 8 个 tile 连续读/写）。out_sc>0 时只算下游实际使用的
             * [out_off,out_off+out_sc) 频域 bin（RX 50/64，省 14 bin 的
             * 乘/移位/写）。 */
            int k1s = 0, k1e = 7;
            if (out_sc > 0) {
                k1s = out_off >> 3;
                k1e = (out_off + out_sc - 1) >> 3;
                if (k1e > 7) k1e = 7;
            }
            for (k0 = 0; k0 < 8; k0++) {
                const int sh = shv[s][k0];
                const double g = gbase * ph_fx_invp2[sh + 13];
                gq[k0] = (int32_t)(g * 268435456.0 + 0.5);
            }
            for (k1 = k1s; k1 <= k1e; k1++) {
                const int base = k1 * 8;
                int ks = 0, ke = 8;
                const int32_t *src;
                int32_t *dr, *di;
                if (out_sc > 0) {
                    int lo = out_off - base, hi = out_off + out_sc - base;
                    if (lo > 0) ks = lo;
                    if (hi < 8) ke = hi;
                }
                /* 存储布局 [word][tile]：bin = k0+8*k1，word 步长 16、tile = tb+k0。 */
                src = s_fx_fft_blk2 + tb + k1 * 16;
                dr = qp + base;
                di = ip + base;
                for (k0 = ks; k0 < ke; k0++) {
                    int32_t vr_ = src[k0];
                    int32_t vi_ = src[k0 + 128];
                    if (inverse) vi_ = -vi_;
                    dr[k0] = (int32_t)(((int64_t)vr_ * gq[k0] + 32768) >> 16);
                    di[k0] = (int32_t)(((int64_t)vi_ * gq[k0] + 32768) >> 16);
                }
            }
        }
    } else {
        /* double 输出路径（TX IFFT）：写回复数（可写入独立 out 缓冲）。 */
#if defined(WL_TX_SCR_DMA) && (WL_TX_SCR_DMA != 0)
        /* C10 B 路线：CVA6 D$ 为 WT，逐 8B store 写 RAM 每笔等 DDR-M（~36 拍）。
         * 改写到 SoC 4 KiB 快速 scratch（0x5100_0000，无 DDR 延迟）→ 一次内部
         * 突发 DMA 写回 s_fx_td_pair → 一次 D$ 失效使 CPU 读到新值。数值逐位不变。 */
        {
            volatile uint64_t *scr = (volatile uint64_t *)(uintptr_t)
                (CGRA_TARGET_BASE + 0x01000000u);
            uint64_t *base64 = (uint64_t *)(uintptr_t)s_fx_td_pair[0];
            for (s = 0; s < 2; s++) {
                const int tb = s ? 8 : 0;
                const double sc = s ? sc1 : sc0;
                const double gbase = (inverse ? 1.0 : 64.0) / sc;
                wl_ph_c *xp = s ? (out1 ? out1 : x1) : (out0 ? out0 : x0);
                for (k0 = 0; k0 < 8; k0++) {
                    const int sh = shv[s][k0];
                    const double g = gbase * ph_fx_invp2[sh + 13];
                    const double gi = inverse ? -g : g;
                    const int32_t *src = s_fx_fft_blk2 + tb + k0;
                    union { double d; uint64_t u; } zr, zi;
                    for (k1 = 0; k1 < 8; k1++) {
                        uint64_t *dp = (uint64_t *)(void *)(xp + k0 + 8 * k1);
                        uint32_t ix = (uint32_t)(dp - base64);
                        zr.d = (double)src[k1 * 16] * g;
                        zi.d = (double)src[(8 + k1) * 16] * gi;
                        scr[ix]     = zr.u;
                        scr[ix + 1] = zi.u;
                    }
                }
            }
            if (cgracc_target_scr_dma_write(CGRA_TARGET_BASE, 0u,
                    (uint32_t)(uintptr_t)s_fx_td_pair,
                    (uint32_t)(sizeof(s_fx_td_pair) / 8u)))
                cgracc_stub_err++;
            (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
        }
#else
        for (s = 0; s < 2; s++) {
            const int tb = s ? 8 : 0;
            const double sc = s ? sc1 : sc0;
            const double gbase = (inverse ? 1.0 : 64.0) / sc;
            wl_ph_c *xp = s ? (out1 ? out1 : x1) : (out0 ? out0 : x0);
            for (k0 = 0; k0 < 8; k0++) {
                const int sh = shv[s][k0];
                const double g = gbase * ph_fx_invp2[sh + 13];
                const double gi = inverse ? -g : g;
                const int32_t *src = s_fx_fft_blk2 + tb + k0;
                wl_ph_c *dp = xp + k0;
#define PH_TXOUT(K) do { \
                    wl_ph_c _z; \
                    _z.re = (double)src[(K) * 16] * g; \
                    _z.im = (double)src[(8 + (K)) * 16] * gi; \
                    dp[8 * (K)] = _z; \
                } while (0)
                PH_TXOUT(0); PH_TXOUT(1); PH_TXOUT(2); PH_TXOUT(3);
                PH_TXOUT(4); PH_TXOUT(5); PH_TXOUT(6); PH_TXOUT(7);
#undef PH_TXOUT
            }
        }
#endif
    }
#ifdef WL_PROFILE
    g_wl_prof_fx[4] += (uint64_t)(ph_fx_now() - _ta);
    if (qre1 != 0) {
        uint32_t _t1 = ph_fx_now();
        g_wl_prof_rxf[4] += (uint64_t)(_t1 - _ta);
        g_wl_prof_rxf[7] += (uint64_t)(_t1 - _t0);
    }
#endif
}

static void ph_fft64_fx(wl_ph_c *x, int inverse)
{
    ph_fft64_fx_core(x, inverse, 0, 0, 0, 0);
}

/* ---------------------------------------------------------------- 定点 RX 数据链
 * Q12 整数（1.0 = 4096）：RX FFT 输出（ph_fft64_fx_core qre/qim）→ DMRS LS/
 * 插值/平滑 → sigma2 估计 → ZF 均衡 → max-log LLR，全程整数，不再往返 double。
 * 原始 grid 以 Q12 存 s_fxg_*，同时写回 p->grid 的量化 double（rx_only 入口
 * 精确还原）。统计量（nmse/snr/evm）在边界处用 double 累计。 */
static int32_t s_fx_axq[5][16];
static int32_t s_fx_nrmq[5];
static uint16_t s_fx_bmask[5][4];

/* 展开版定点 max-log（Q12 距离平方 Q24 → LLR，inv 为每符号 1/σ Q?）。
 * 与 double 叶核 wl_demap_qam64_blk 同一 Gray 分组；展开后每 RE 仅
 * M 次平方 + 固定 min 树，避免循环/栈数组开销（原通用循环占 [5] 大半）。 */
#define WL_AI2 static inline __attribute__((always_inline))
WL_AI2 int32_t fx_min2(int32_t a, int32_t b)
{
    /* 分支版 max-log 的 min 树在随机距离上分支预测差；差值符号位选边。 */
    int32_t d = a - b;
    return b + (d & (d >> 31));
}
WL_AI2 int32_t fx_min4(int32_t a, int32_t b, int32_t c, int32_t d)
{
    return fx_min2(fx_min2(a, b), fx_min2(c, d));
}
WL_AI2 int16_t fx_llr_d2(int32_t b0, int32_t b1, int64_t invs)
{
    int32_t diff = b1 - b0;
    int64_t v = ((int64_t)diff * invs +
                 (diff >= 0 ? (1 << 25) : -(1 << 25))) >> 26;
    if (v > 4096) v = 4096;
    if (v < -4096) v = -4096;
    return (int16_t)v;
}
#define FX_D2(y, a, k) fx_d2((y), (a)[k])
WL_AI2 int32_t fx_d2(int32_t y, int32_t a) { int32_t d = y - a; return d * d; }
WL_AI2 void fx_demap_axis1(int32_t y, const int32_t *a, int16_t *o, int64_t invs)
{
    int32_t d0 = FX_D2(y, a, 0), d1 = FX_D2(y, a, 1);
    o[0] = fx_llr_d2(d0, d1, invs);
}
WL_AI2 void fx_demap_axis2(int32_t y, const int32_t *a, int16_t *o, int64_t invs)
{
    int32_t d0 = FX_D2(y, a, 0), d1 = FX_D2(y, a, 1);
    int32_t d2 = FX_D2(y, a, 2), d3 = FX_D2(y, a, 3);
    o[0] = fx_llr_d2(fx_min2(d0, d1), fx_min2(d2, d3), invs);
    o[1] = fx_llr_d2(fx_min2(d0, d3), fx_min2(d1, d2), invs);
}
WL_AI2 void fx_demap_axis3(int32_t y, const int32_t *a, int16_t *o, int64_t invs)
{
    int32_t d0 = FX_D2(y, a, 0), d1 = FX_D2(y, a, 1);
    int32_t d2 = FX_D2(y, a, 2), d3 = FX_D2(y, a, 3);
    int32_t d4 = FX_D2(y, a, 4), d5 = FX_D2(y, a, 5);
    int32_t d6 = FX_D2(y, a, 6), d7 = FX_D2(y, a, 7);
    o[0] = fx_llr_d2(fx_min4(d0, d1, d2, d3),
                     fx_min4(d4, d5, d6, d7), invs);
    o[1] = fx_llr_d2(fx_min4(d0, d1, d6, d7),
                     fx_min4(d2, d3, d4, d5), invs);
    o[2] = fx_llr_d2(fx_min4(d0, d3, d5, d6),
                     fx_min4(d1, d2, d4, d7), invs);
}
#undef FX_D2
#undef WL_AI2
static int32_t s_fxg_re[WL_PHY_MAX_SYM][WL_PHY_MAX_SC];
static int32_t s_fxg_im[WL_PHY_MAX_SYM][WL_PHY_MAX_SC];
static int32_t s_fxhl_re[WL_PHY_MAX_SC], s_fxhl_im[WL_PHY_MAX_SC];
static int32_t s_fxhe_re[WL_PHY_MAX_SC], s_fxhe_im[WL_PHY_MAX_SC];
static int32_t s_fxeq_re[WL_PHY_MAX_SC], s_fxeq_im[WL_PHY_MAX_SC];
static uint32_t s_fx_invp[WL_PHY_MAX_SC];
static int64_t s_fx_eqar[WL_PHY_MAX_SC], s_fx_eqai[WL_PHY_MAX_SC];  /* P4.54：h*invp 预乘 */
static int32_t s_fft_qre[64], s_fft_qim[64];
#endif /* WL_CGRA_TILED && WL_PHY_FX_FFT */

/* 前 n_sc 个 SC 的单抽头均衡：host 循环逐 SC 调标量块核。 */
static void ph_cgra_mmse_eq(wl_ph_c *out, const wl_ph_c *y, const wl_ph_c *h,
                            int n_sc, double sigma2)
{
    int i;

    for (i = 0; i < n_sc; i++) {
        s_cgra_yr[i] = y[i].re;
        s_cgra_yi[i] = y[i].im;
        s_cgra_hr[i] = h[i].re;
        s_cgra_hi[i] = h[i].im;
    }
    wl_mmse_run_blk(s_cgra_yr, s_cgra_yi, s_cgra_hr, s_cgra_hi, sigma2,
                    s_cgra_or, s_cgra_oi, n_sc);
    for (i = 0; i < n_sc; i++)
        out[i] = ph_mk(s_cgra_or[i], s_cgra_oi[i]);
}

/* 逐符号 max-log LLR：host 循环过符号，块核按 qm 分派并写 int16 LLR。 */
static void ph_cgra_demap(const wl_ph_c *sym, int nsym, int qm, double sigma2,
                          int16_t *llr)
{
    int i;

    for (i = 0; i < nsym; i++) {
        s_cgra_yr[i] = sym[i].re;
        s_cgra_yi[i] = sym[i].im;
    }
    wl_demap_run_blk(s_cgra_yr, s_cgra_yi, sigma2, llr, nsym, qm);
}
#endif /* WL_CGRA_LEAF */

void wl_phy_fft(wl_ph_c *x, int n, int inverse)
{
    int i, j, len, half, k;

#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
    if (n == 64) {
        ph_fft64_fx(x, inverse);
        return;
    }
#endif
#if WL_CGRA_LEAF
    /* 块核形状固定 4096 点；小带宽工作点保留浮点参考路径。 */
    if (n == WL_PHY_MAX_FFT) {
        ph_cgra_fft(x, inverse);
        return;
    }
#endif

    if (n < 2) return;
    ph_tw_init(n);

    for (i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            wl_ph_c t = x[i];
            x[i] = x[j];
            x[j] = t;
        }
    }

    for (len = 2; len <= n; len <<= 1) {
        half = len >> 1;
        for (i = 0; i < n; i += len) {
            for (k = 0; k < half; k++) {
                wl_ph_c w = s_tw[k * (n / len)];
                wl_ph_c u = x[i + k];
                wl_ph_c v;
                if (inverse) w.im = -w.im;   /* 反变换用共轭旋转因子 */
                v = ph_mul(x[i + k + half], w);
                x[i + k] = ph_add(u, v);
                x[i + k + half] = ph_mk(u.re - v.re, u.im - v.im);
            }
        }
    }

    if (inverse) {
        double s = 1.0 / (double)n;
        for (i = 0; i < n; i++) x[i] = ph_scale(x[i], s);
    }
}

/* 快速 sqrt/log（仅本 TU 内 hotspot 用）：输出与 wl_math.h 原实现逐位一致。
 * - sqrt：位技巧取 2 的幂初值（u>>1 + 0x1ff<<52）后 10 次 Newton，替代
 *   g0=max(x,1) 起步的 48 次迭代（原 48 次主要耗在从 1 收敛到目标）；
 * - log：用 IEEE754 指数位一次取出 [1,2) 尾数与 k，替代 while 倍增/减半。
 * 验证：1e-15..1e15 随机 9.3 万点与原函数 bit 完全相同。 */
static inline __attribute__((always_inline)) double ph_sqrt_fast(double x)
{
    union { double d; uint64_t u; } v;
    double g;
    int i;
    if (x <= 0.0) return 0.0;
    v.d = x;
    v.u = (v.u >> 1) + 0x1ff0000000000000ULL;
    g = v.d;
    /* 位技巧初值误差 ~3%，Newton 每步平方收敛：5 步已到 <1e-20，
     * 与 10 步逐位完全相同（1e-30..1e15 20 万点实测 0 差异）。 */
    for (i = 0; i < 5; i++) g = 0.5 * (g + x / g);
    return g;
}

static inline __attribute__((always_inline)) double ph_log_fast(double x)
{
    /* 1/i（i=1,3..31）编译期常量表：把 16 次 double 除法换成乘法。
     * 与逐项除法相比仅末位 ulp 偶有差异（实测 20 万点 57 个 bit 不同、
     * 最大相对误差 1.1e-15），噪声统计的 5 个派生字仍在 fx-phy 容差内。 */
    static const double rcp[16] = {
        1.0, 1.0 / 3.0, 1.0 / 5.0, 1.0 / 7.0, 1.0 / 9.0, 1.0 / 11.0,
        1.0 / 13.0, 1.0 / 15.0, 1.0 / 17.0, 1.0 / 19.0, 1.0 / 21.0,
        1.0 / 23.0, 1.0 / 25.0, 1.0 / 27.0, 1.0 / 29.0, 1.0 / 31.0
    };
    double z, z2, term, sum;
    int k, i, t;
    if (x <= 0.0) return -700.0;
    {
        union { double d; uint64_t u; } v;
        int e;
        v.d = x;
        e = (int)((v.u >> 52) & 0x7ffu);
        if (e == 0) {
            k = 0;
            while (x >= 2.0) { x *= 0.5; k++; }
            while (x < 1.0)  { x *= 2.0; k--; }
        } else {
            k = e - 1023;
            v.u = (v.u & 0x000fffffffffffffULL) | (1023ULL << 52);
            x = v.d;
        }
    }
    z = (x - 1.0) / (x + 1.0);
    z2 = z * z;
    term = z;
    sum = 0.0;
    t = 0;
    for (i = 1; i <= 31; i += 2) {
        sum += term * rcp[t++];
        term *= z2;
    }
    return 2.0 * sum + (double)k * WL_LN2;
}

/* ================================================================ 随机数
 * 局部 PCG32 + Marsaglia 极坐标高斯，不碰 wl_state 的随机流。
 */
typedef struct {
    uint64_t state;
    uint64_t inc;
    double   spare;
    int      has_spare;
} ph_rng;

void ph_seed(ph_rng *r, uint64_t seed)
{
    r->state = 0;
    r->inc = (seed << 1u) | 1u;
    r->has_spare = 0;
    r->spare = 0.0;
    r->state = r->state * 6364136223846793005ULL + r->inc;
    r->state += seed;
    r->state = r->state * 6364136223846793005ULL + r->inc;
}

uint32_t ph_u32(ph_rng *r)
{
    uint64_t old = r->state;
    uint32_t xs, rot;
    r->state = old * 6364136223846793005ULL + r->inc;
    xs = (uint32_t)(((old >> 18u) ^ old) >> 27u);
    rot = (uint32_t)(old >> 59u);
    return (xs >> rot) | (xs << ((-rot) & 31u));
}

double ph_uni(ph_rng *r)
{
    return (double)ph_u32(r) * (1.0 / 4294967296.0);
}

/* 标准正态采样（默认保持原 Box-Muller，不改 wlbench 行为）。
 *
 * 定义 WL_FAST_GAUSS 可切到中心极限近似：12 个 U(0,1) 求和减 6。
 * 仅供性能实验使用——**默认不生效**，wlbench 作为参考模型保持原算法。
 */
#ifdef WL_FAST_GAUSS
double ph_gauss(ph_rng *r)
{
    double s = 0.0;
    int i;
    for (i = 0; i < 12; i++) s += ph_uni(r);
    return s - 6.0;
}
#else
double ph_gauss(ph_rng *r)
{
    double u, v, s, f;
    if (r->has_spare) {
        r->has_spare = 0;
        return r->spare;
    }
    do {
        u = 2.0 * ph_uni(r) - 1.0;
        v = 2.0 * ph_uni(r) - 1.0;
        s = u * u + v * v;
    } while (s >= 1.0 || s < 1e-12);
    f = ph_sqrt_fast(-2.0 * ph_log_fast(s) / s);
    r->spare = v * f;
    r->has_spare = 1;
    return u * f;
}
#endif

/* ================================================================ Gold 序列
 * 38.211 5.2.1：两个 31 级 m 序列逐位异或。
 */
typedef struct {
    uint32_t x1;
    uint32_t x2;
} ph_gold;

void ph_gold_init(ph_gold *g, uint32_t c_init)
{
    /* 1600 拍预热：与逐拍 LFSR 逐位一致的 GF(2) 线性跳转（见 wl_bitops.h）。 */
    g->x1 = WL_GOLD_X1_1600;
    g->x2 = wl_gold_x2_1600(c_init);
}

static inline __attribute__((always_inline)) uint32_t ph_gold_next(ph_gold *g)
{
    uint32_t b1 = (g->x1 ^ (g->x1 >> 3)) & 1u;
    uint32_t b2 = (g->x2 ^ (g->x2 >> 1) ^ (g->x2 >> 2) ^ (g->x2 >> 3)) & 1u;
    uint32_t out = (g->x1 ^ g->x2) & 1u;
    g->x1 = (g->x1 >> 1) | (b1 << 30);
    g->x2 = (g->x2 >> 1) | (b2 << 30);
    return out;
}

/* ================================================================ 星座
 * 每轴 M-PAM，Gray 映射，总符号功率归一化为 1。
 */
const double s_norm[5] = {
    0.0,
    1.4142135623730951,     /* QPSK   : sqrt(2)   */
    3.1622776601683795,     /* 16QAM  : sqrt(10)  */
    6.480740698407860,      /* 64QAM  : sqrt(42)  */
    13.038404810405298      /* 256QAM : sqrt(170) */
};

uint8_t s_ginv[5][16];

void ph_build_tables(void)
{
    static int ready;
    int m, k, v;
    if (ready) return;
    for (m = 1; m <= 4; m++) {
        for (k = 0; k < (1 << m); k++) {
            s_ginv[m][k] = 0;
            for (v = 0; v < (1 << m); v++)
                if ((v ^ (v >> 1)) == k) s_ginv[m][k] = (uint8_t)v;
        }
    }
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
    for (m = 1; m <= 4; m++) {
        for (k = 0; k < (1 << m); k++) {
            double amp = (2.0 * (double)k - (double)((1 << m) - 1)) / s_norm[m];
            s_fx_axq[m][k] = (int32_t)(amp >= 0.0 ? amp * 4096.0 + 0.5
                                                  : amp * 4096.0 - 0.5);
        }
        s_fx_nrmq[m] = (int32_t)(s_norm[m] * 4096.0 + 0.5);
        for (k = 0; k < m; k++) {
            uint32_t mask = 0;
            for (v = 0; v < (1 << m); v++)
                if ((s_ginv[m][v] >> (m - 1 - k)) & 1u) mask |= 1u << v;
            s_fx_bmask[m][k] = (uint16_t)mask;
        }
    }
#endif
    ready = 1;
}

double ph_axis_amp(int m, int k)
{
    return (2.0 * (double)k - (double)((1 << m) - 1)) / s_norm[m];
}

void wl_phy_map(const uint8_t *bits, int nbits, int qm, wl_ph_c *out)
{
    int m = qm / 2;
    int ns = nbits / qm;
    int i, j;

#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
    /* tiled 链：QAM 映射是每 RE 两次查表，逐符号调 CGRA 叶核的编排/中转
     * （wl_map_run_blk + double 交换区）比查表本身更贵；这里直接内联与叶核
     * 完全相同的 Q15 表与同式 `(double)q15 * 2^-15`（逐位一致）。 */
    if (qm == 2 || qm == 4 || qm == 6) {
        static const int ax2[2] = { -23170, 23170 };
        static const int ax4[4] = { -31086, -10362, 31086, 10362 };
        static const int ax8[8] = { -35393, -25286, -5057, -15171,
                                     25286, 35393, 15171, 5057 };
        /* P4.52：星座电平预转 double（×2^-15 为精确 2 的幂，逐位一致），
         * 省每 RE 两次 int→double 转换 + 两次 double 乘。 */
        static const double axd2[2] = { -0.70709228515625, 0.70709228515625 };
        static const double axd4[4] = { -0.94866943359375, -0.31622314453125,
                                         0.94866943359375,  0.31622314453125 };
        static const double axd8[8] = { -1.080108642578125, -0.77166748046875,
                                        -0.154327392578125, -0.462982177734375,
                                         0.77166748046875,  1.080108642578125,
                                         0.462982177734375,  0.154327392578125 };
        /* P4.54：按 qm 特化三个循环（分支移出 RE 循环）。 */
        if (qm == 2) {
            for (i = 0; i < ns; i++) {
                const uint8_t *b = bits + i * 2;
                out[i] = ph_mk(axd2[b[0] & 1], axd2[b[1] & 1]);
            }
        } else if (qm == 4) {
            for (i = 0; i < ns; i++) {
                const uint8_t *b = bits + i * 4;
                int v1 = ((b[0] & 1) << 1) | (b[1] & 1);
                int v2 = ((b[2] & 1) << 1) | (b[3] & 1);
                out[i] = ph_mk(axd4[v1], axd4[v2]);
            }
        } else {
            for (i = 0; i < ns; i++) {
                const uint8_t *b = bits + i * 6;
                int v1 = ((b[0] & 1) << 2) | ((b[1] & 1) << 1) | (b[2] & 1);
                int v2 = ((b[3] & 1) << 2) | ((b[4] & 1) << 1) | (b[5] & 1);
                out[i] = ph_mk(axd8[v1], axd8[v2]);
            }
        }
        return;
    }
#endif
#if WL_CGRA_LEAF && !(defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT))
    /* QPSK/16/64QAM：单符号块核（间接查表，imm[13]）按符号循环；星座电平表
     * 由 wl_map_table_init 预置、主机桩上传。256QAM 无对应叶核，走下面参考路径。 */
    if (qm == 2 || qm == 4 || qm == 6) {
        wl_map_run_blk(bits, nbits, qm, s_cgra_or, s_cgra_oi);
        for (i = 0; i < ns; i++)
            out[i] = ph_mk(s_cgra_or[i], s_cgra_oi[i]);
        return;
    }
#endif

    ph_build_tables();
    for (i = 0; i < ns; i++) {
        int vi = 0, vq = 0;
        for (j = 0; j < m; j++) vi = (vi << 1) | (bits[i * qm + j] & 1);
        for (j = 0; j < m; j++) vq = (vq << 1) | (bits[i * qm + m + j] & 1);
        out[i] = ph_mk(ph_axis_amp(m, vi ^ (vi >> 1)),
                       ph_axis_amp(m, vq ^ (vq >> 1)));
    }
}

void wl_phy_demap(const wl_ph_c *sym, int nsym, int qm, double sigma2,
                  int16_t *llr)
{
    int m = qm / 2;
    int M = 1 << m;
    int i, j, k;
    double inv = sigma2 > 1e-12 ? 1.0 / sigma2 : 1e12;

#if WL_CGRA_LEAF
    /* QPSK/16/64QAM 走块核：按 qm 分派并写 int16 LLR，口径与原参考一致
     * （rel <= 5e-3）。256QAM 没有对应块核，保留下方浮点参考实现。 */
    if (qm == 2 || qm == 4 || qm == 6) {
        ph_cgra_demap(sym, nsym, qm, sigma2, llr);
        return;
    }
#endif

    ph_build_tables();

    for (i = 0; i < nsym; i++) {
        double yv[2];
        yv[0] = sym[i].re;
        yv[1] = sym[i].im;
        for (k = 0; k < 2; k++) {
            for (j = 0; j < m; j++) {
                double best0 = 1e30, best1 = 1e30;
                int lv;
                for (lv = 0; lv < M; lv++) {
                    double d = yv[k] - ph_axis_amp(m, lv);
                    int bit;
                    d = d * d;
                    bit = (s_ginv[m][lv] >> (m - 1 - j)) & 1;
                    if (bit == 0) {
                        if (d < best0) best0 = d;
                    } else {
                        if (d < best1) best1 = d;
                    }
                }
                {
                    double v = (best1 - best0) * inv;
                    if (v > 64.0) v = 64.0;
                    if (v < -64.0) v = -64.0;
                    llr[i * qm + k * m + j] = (int16_t)wl_round_i(v * 64.0);
                }
            }
        }
    }
}

void wl_phy_slice(wl_ph_c *v, int qm)
{
    int m = qm / 2;
    int M = 1 << m;
    double nrm = s_norm[m];
    int i;
    for (i = 0; i < 2; i++) {
        double a = (i == 0) ? v->re : v->im;
        int k = (int)wl_round_i((a * nrm + (double)(M - 1)) * 0.5);
        double amp;
        if (k < 0) k = 0;
        if (k > M - 1) k = M - 1;
        amp = ph_axis_amp(m, k);
        if (i == 0) v->re = amp;
        else v->im = amp;
    }
}

/* ================================================================ CRC
 * 拆步内核定义在 src/wl_crc.c：位流按字打包（LSB-first、字尾补零）逐字过
 * crc24*_step，再走 crc24*_tail。TX/RX 同口径，ACK 判决自洽。
 *   TB 层：CRC24A（gCRC24A，24 位，加在 TB 尾部）
 *   CB 层：CRC24B（gCRC24B，24 位，加在每个 CB 的 776 信息位之后）
 */
extern uint32_t crc24_step(uint32_t crc, uint32_t word);
extern uint32_t crc24_tail(uint32_t crc);
extern uint32_t crc24b_step(uint32_t crc, uint32_t word);
extern uint32_t crc24b_tail(uint32_t crc);

#if defined(WL_CGRA_TILED)
/* tiled 路径：CRC 是串行 24-bit LFSR。规则：串行小状态控制留在 CPU，阵列只跑
 * 数据并行核；这里用与 crc24_step/tail 逐位等价的 LSB-first 位串行形式
 * （poly 同 wl_crc.c；末字补零到 32 位再补 24 个零）。
 *
 * 位串行版每 bit 一次移位/异或（实测 42k 拍全链）；改为 8-bit 字节表：
 *   s' = ((s<<8) & 0xFFFFFF) ^ T0[(s>>16)&0xFF] ^ Tin[byte]
 * 其中 T0[x] = 8 步零输入递推自 x<<16，Tin[b] = 8 步输入 b（bit0 先）。
 * 尾块仍补零到 32-bit 边界，末尾 3 个零字节（24 位）。与旧实现逐位一致
 * （随机 300 组×15 种长度验证）。 */
static const uint32_t s_crc_t0[2][256] = {
    {
        0x000000u, 0x864CFBu, 0x8AD50Du, 0x0C99F6u, 0x93E6E1u, 0x15AA1Au, 0x1933ECu, 0x9F7F17u,
        0xA18139u, 0x27CDC2u, 0x2B5434u, 0xAD18CFu, 0x3267D8u, 0xB42B23u, 0xB8B2D5u, 0x3EFE2Eu,
        0xC54E89u, 0x430272u, 0x4F9B84u, 0xC9D77Fu, 0x56A868u, 0xD0E493u, 0xDC7D65u, 0x5A319Eu,
        0x64CFB0u, 0xE2834Bu, 0xEE1ABDu, 0x685646u, 0xF72951u, 0x7165AAu, 0x7DFC5Cu, 0xFBB0A7u,
        0x0CD1E9u, 0x8A9D12u, 0x8604E4u, 0x00481Fu, 0x9F3708u, 0x197BF3u, 0x15E205u, 0x93AEFEu,
        0xAD50D0u, 0x2B1C2Bu, 0x2785DDu, 0xA1C926u, 0x3EB631u, 0xB8FACAu, 0xB4633Cu, 0x322FC7u,
        0xC99F60u, 0x4FD39Bu, 0x434A6Du, 0xC50696u, 0x5A7981u, 0xDC357Au, 0xD0AC8Cu, 0x56E077u,
        0x681E59u, 0xEE52A2u, 0xE2CB54u, 0x6487AFu, 0xFBF8B8u, 0x7DB443u, 0x712DB5u, 0xF7614Eu,
        0x19A3D2u, 0x9FEF29u, 0x9376DFu, 0x153A24u, 0x8A4533u, 0x0C09C8u, 0x00903Eu, 0x86DCC5u,
        0xB822EBu, 0x3E6E10u, 0x32F7E6u, 0xB4BB1Du, 0x2BC40Au, 0xAD88F1u, 0xA11107u, 0x275DFCu,
        0xDCED5Bu, 0x5AA1A0u, 0x563856u, 0xD074ADu, 0x4F0BBAu, 0xC94741u, 0xC5DEB7u, 0x43924Cu,
        0x7D6C62u, 0xFB2099u, 0xF7B96Fu, 0x71F594u, 0xEE8A83u, 0x68C678u, 0x645F8Eu, 0xE21375u,
        0x15723Bu, 0x933EC0u, 0x9FA736u, 0x19EBCDu, 0x8694DAu, 0x00D821u, 0x0C41D7u, 0x8A0D2Cu,
        0xB4F302u, 0x32BFF9u, 0x3E260Fu, 0xB86AF4u, 0x2715E3u, 0xA15918u, 0xADC0EEu, 0x2B8C15u,
        0xD03CB2u, 0x567049u, 0x5AE9BFu, 0xDCA544u, 0x43DA53u, 0xC596A8u, 0xC90F5Eu, 0x4F43A5u,
        0x71BD8Bu, 0xF7F170u, 0xFB6886u, 0x7D247Du, 0xE25B6Au, 0x641791u, 0x688E67u, 0xEEC29Cu,
        0x3347A4u, 0xB50B5Fu, 0xB992A9u, 0x3FDE52u, 0xA0A145u, 0x26EDBEu, 0x2A7448u, 0xAC38B3u,
        0x92C69Du, 0x148A66u, 0x181390u, 0x9E5F6Bu, 0x01207Cu, 0x876C87u, 0x8BF571u, 0x0DB98Au,
        0xF6092Du, 0x7045D6u, 0x7CDC20u, 0xFA90DBu, 0x65EFCCu, 0xE3A337u, 0xEF3AC1u, 0x69763Au,
        0x578814u, 0xD1C4EFu, 0xDD5D19u, 0x5B11E2u, 0xC46EF5u, 0x42220Eu, 0x4EBBF8u, 0xC8F703u,
        0x3F964Du, 0xB9DAB6u, 0xB54340u, 0x330FBBu, 0xAC70ACu, 0x2A3C57u, 0x26A5A1u, 0xA0E95Au,
        0x9E1774u, 0x185B8Fu, 0x14C279u, 0x928E82u, 0x0DF195u, 0x8BBD6Eu, 0x872498u, 0x016863u,
        0xFAD8C4u, 0x7C943Fu, 0x700DC9u, 0xF64132u, 0x693E25u, 0xEF72DEu, 0xE3EB28u, 0x65A7D3u,
        0x5B59FDu, 0xDD1506u, 0xD18CF0u, 0x57C00Bu, 0xC8BF1Cu, 0x4EF3E7u, 0x426A11u, 0xC426EAu,
        0x2AE476u, 0xACA88Du, 0xA0317Bu, 0x267D80u, 0xB90297u, 0x3F4E6Cu, 0x33D79Au, 0xB59B61u,
        0x8B654Fu, 0x0D29B4u, 0x01B042u, 0x87FCB9u, 0x1883AEu, 0x9ECF55u, 0x9256A3u, 0x141A58u,
        0xEFAAFFu, 0x69E604u, 0x657FF2u, 0xE33309u, 0x7C4C1Eu, 0xFA00E5u, 0xF69913u, 0x70D5E8u,
        0x4E2BC6u, 0xC8673Du, 0xC4FECBu, 0x42B230u, 0xDDCD27u, 0x5B81DCu, 0x57182Au, 0xD154D1u,
        0x26359Fu, 0xA07964u, 0xACE092u, 0x2AAC69u, 0xB5D37Eu, 0x339F85u, 0x3F0673u, 0xB94A88u,
        0x87B4A6u, 0x01F85Du, 0x0D61ABu, 0x8B2D50u, 0x145247u, 0x921EBCu, 0x9E874Au, 0x18CBB1u,
        0xE37B16u, 0x6537EDu, 0x69AE1Bu, 0xEFE2E0u, 0x709DF7u, 0xF6D10Cu, 0xFA48FAu, 0x7C0401u,
        0x42FA2Fu, 0xC4B6D4u, 0xC82F22u, 0x4E63D9u, 0xD11CCEu, 0x575035u, 0x5BC9C3u, 0xDD8538u,
    },
    {
        0x000000u, 0x800063u, 0x8000A5u, 0x0000C6u, 0x800129u, 0x00014Au, 0x00018Cu, 0x8001EFu,
        0x800231u, 0x000252u, 0x000294u, 0x8002F7u, 0x000318u, 0x80037Bu, 0x8003BDu, 0x0003DEu,
        0x800401u, 0x000462u, 0x0004A4u, 0x8004C7u, 0x000528u, 0x80054Bu, 0x80058Du, 0x0005EEu,
        0x000630u, 0x800653u, 0x800695u, 0x0006F6u, 0x800719u, 0x00077Au, 0x0007BCu, 0x8007DFu,
        0x800861u, 0x000802u, 0x0008C4u, 0x8008A7u, 0x000948u, 0x80092Bu, 0x8009EDu, 0x00098Eu,
        0x000A50u, 0x800A33u, 0x800AF5u, 0x000A96u, 0x800B79u, 0x000B1Au, 0x000BDCu, 0x800BBFu,
        0x000C60u, 0x800C03u, 0x800CC5u, 0x000CA6u, 0x800D49u, 0x000D2Au, 0x000DECu, 0x800D8Fu,
        0x800E51u, 0x000E32u, 0x000EF4u, 0x800E97u, 0x000F78u, 0x800F1Bu, 0x800FDDu, 0x000FBEu,
        0x8010A1u, 0x0010C2u, 0x001004u, 0x801067u, 0x001188u, 0x8011EBu, 0x80112Du, 0x00114Eu,
        0x001290u, 0x8012F3u, 0x801235u, 0x001256u, 0x8013B9u, 0x0013DAu, 0x00131Cu, 0x80137Fu,
        0x0014A0u, 0x8014C3u, 0x801405u, 0x001466u, 0x801589u, 0x0015EAu, 0x00152Cu, 0x80154Fu,
        0x801691u, 0x0016F2u, 0x001634u, 0x801657u, 0x0017B8u, 0x8017DBu, 0x80171Du, 0x00177Eu,
        0x0018C0u, 0x8018A3u, 0x801865u, 0x001806u, 0x8019E9u, 0x00198Au, 0x00194Cu, 0x80192Fu,
        0x801AF1u, 0x001A92u, 0x001A54u, 0x801A37u, 0x001BD8u, 0x801BBBu, 0x801B7Du, 0x001B1Eu,
        0x801CC1u, 0x001CA2u, 0x001C64u, 0x801C07u, 0x001DE8u, 0x801D8Bu, 0x801D4Du, 0x001D2Eu,
        0x001EF0u, 0x801E93u, 0x801E55u, 0x001E36u, 0x801FD9u, 0x001FBAu, 0x001F7Cu, 0x801F1Fu,
        0x802121u, 0x002142u, 0x002184u, 0x8021E7u, 0x002008u, 0x80206Bu, 0x8020ADu, 0x0020CEu,
        0x002310u, 0x802373u, 0x8023B5u, 0x0023D6u, 0x802239u, 0x00225Au, 0x00229Cu, 0x8022FFu,
        0x002520u, 0x802543u, 0x802585u, 0x0025E6u, 0x802409u, 0x00246Au, 0x0024ACu, 0x8024CFu,
        0x802711u, 0x002772u, 0x0027B4u, 0x8027D7u, 0x002638u, 0x80265Bu, 0x80269Du, 0x0026FEu,
        0x002940u, 0x802923u, 0x8029E5u, 0x002986u, 0x802869u, 0x00280Au, 0x0028CCu, 0x8028AFu,
        0x802B71u, 0x002B12u, 0x002BD4u, 0x802BB7u, 0x002A58u, 0x802A3Bu, 0x802AFDu, 0x002A9Eu,
        0x802D41u, 0x002D22u, 0x002DE4u, 0x802D87u, 0x002C68u, 0x802C0Bu, 0x802CCDu, 0x002CAEu,
        0x002F70u, 0x802F13u, 0x802FD5u, 0x002FB6u, 0x802E59u, 0x002E3Au, 0x002EFCu, 0x802E9Fu,
        0x003180u, 0x8031E3u, 0x803125u, 0x003146u, 0x8030A9u, 0x0030CAu, 0x00300Cu, 0x80306Fu,
        0x8033B1u, 0x0033D2u, 0x003314u, 0x803377u, 0x003298u, 0x8032FBu, 0x80323Du, 0x00325Eu,
        0x803581u, 0x0035E2u, 0x003524u, 0x803547u, 0x0034A8u, 0x8034CBu, 0x80340Du, 0x00346Eu,
        0x0037B0u, 0x8037D3u, 0x803715u, 0x003776u, 0x803699u, 0x0036FAu, 0x00363Cu, 0x80365Fu,
        0x8039E1u, 0x003982u, 0x003944u, 0x803927u, 0x0038C8u, 0x8038ABu, 0x80386Du, 0x00380Eu,
        0x003BD0u, 0x803BB3u, 0x803B75u, 0x003B16u, 0x803AF9u, 0x003A9Au, 0x003A5Cu, 0x803A3Fu,
        0x003DE0u, 0x803D83u, 0x803D45u, 0x003D26u, 0x803CC9u, 0x003CAAu, 0x003C6Cu, 0x803C0Fu,
        0x803FD1u, 0x003FB2u, 0x003F74u, 0x803F17u, 0x003EF8u, 0x803E9Bu, 0x803E5Du, 0x003E3Eu,
    },
};
static const uint32_t s_crc_tin[2][256] = {
    {
        0x000000u, 0x3347A4u, 0x19A3D2u, 0x2AE476u, 0x0CD1E9u, 0x3F964Du, 0x15723Bu, 0x26359Fu,
        0xC54E89u, 0xF6092Du, 0xDCED5Bu, 0xEFAAFFu, 0xC99F60u, 0xFAD8C4u, 0xD03CB2u, 0xE37B16u,
        0xA18139u, 0x92C69Du, 0xB822EBu, 0x8B654Fu, 0xAD50D0u, 0x9E1774u, 0xB4F302u, 0x87B4A6u,
        0x64CFB0u, 0x578814u, 0x7D6C62u, 0x4E2BC6u, 0x681E59u, 0x5B59FDu, 0x71BD8Bu, 0x42FA2Fu,
        0x93E6E1u, 0xA0A145u, 0x8A4533u, 0xB90297u, 0x9F3708u, 0xAC70ACu, 0x8694DAu, 0xB5D37Eu,
        0x56A868u, 0x65EFCCu, 0x4F0BBAu, 0x7C4C1Eu, 0x5A7981u, 0x693E25u, 0x43DA53u, 0x709DF7u,
        0x3267D8u, 0x01207Cu, 0x2BC40Au, 0x1883AEu, 0x3EB631u, 0x0DF195u, 0x2715E3u, 0x145247u,
        0xF72951u, 0xC46EF5u, 0xEE8A83u, 0xDDCD27u, 0xFBF8B8u, 0xC8BF1Cu, 0xE25B6Au, 0xD11CCEu,
        0x8AD50Du, 0xB992A9u, 0x9376DFu, 0xA0317Bu, 0x8604E4u, 0xB54340u, 0x9FA736u, 0xACE092u,
        0x4F9B84u, 0x7CDC20u, 0x563856u, 0x657FF2u, 0x434A6Du, 0x700DC9u, 0x5AE9BFu, 0x69AE1Bu,
        0x2B5434u, 0x181390u, 0x32F7E6u, 0x01B042u, 0x2785DDu, 0x14C279u, 0x3E260Fu, 0x0D61ABu,
        0xEE1ABDu, 0xDD5D19u, 0xF7B96Fu, 0xC4FECBu, 0xE2CB54u, 0xD18CF0u, 0xFB6886u, 0xC82F22u,
        0x1933ECu, 0x2A7448u, 0x00903Eu, 0x33D79Au, 0x15E205u, 0x26A5A1u, 0x0C41D7u, 0x3F0673u,
        0xDC7D65u, 0xEF3AC1u, 0xC5DEB7u, 0xF69913u, 0xD0AC8Cu, 0xE3EB28u, 0xC90F5Eu, 0xFA48FAu,
        0xB8B2D5u, 0x8BF571u, 0xA11107u, 0x9256A3u, 0xB4633Cu, 0x872498u, 0xADC0EEu, 0x9E874Au,
        0x7DFC5Cu, 0x4EBBF8u, 0x645F8Eu, 0x57182Au, 0x712DB5u, 0x426A11u, 0x688E67u, 0x5BC9C3u,
        0x864CFBu, 0xB50B5Fu, 0x9FEF29u, 0xACA88Du, 0x8A9D12u, 0xB9DAB6u, 0x933EC0u, 0xA07964u,
        0x430272u, 0x7045D6u, 0x5AA1A0u, 0x69E604u, 0x4FD39Bu, 0x7C943Fu, 0x567049u, 0x6537EDu,
        0x27CDC2u, 0x148A66u, 0x3E6E10u, 0x0D29B4u, 0x2B1C2Bu, 0x185B8Fu, 0x32BFF9u, 0x01F85Du,
        0xE2834Bu, 0xD1C4EFu, 0xFB2099u, 0xC8673Du, 0xEE52A2u, 0xDD1506u, 0xF7F170u, 0xC4B6D4u,
        0x15AA1Au, 0x26EDBEu, 0x0C09C8u, 0x3F4E6Cu, 0x197BF3u, 0x2A3C57u, 0x00D821u, 0x339F85u,
        0xD0E493u, 0xE3A337u, 0xC94741u, 0xFA00E5u, 0xDC357Au, 0xEF72DEu, 0xC596A8u, 0xF6D10Cu,
        0xB42B23u, 0x876C87u, 0xAD88F1u, 0x9ECF55u, 0xB8FACAu, 0x8BBD6Eu, 0xA15918u, 0x921EBCu,
        0x7165AAu, 0x42220Eu, 0x68C678u, 0x5B81DCu, 0x7DB443u, 0x4EF3E7u, 0x641791u, 0x575035u,
        0x0C99F6u, 0x3FDE52u, 0x153A24u, 0x267D80u, 0x00481Fu, 0x330FBBu, 0x19EBCDu, 0x2AAC69u,
        0xC9D77Fu, 0xFA90DBu, 0xD074ADu, 0xE33309u, 0xC50696u, 0xF64132u, 0xDCA544u, 0xEFE2E0u,
        0xAD18CFu, 0x9E5F6Bu, 0xB4BB1Du, 0x87FCB9u, 0xA1C926u, 0x928E82u, 0xB86AF4u, 0x8B2D50u,
        0x685646u, 0x5B11E2u, 0x71F594u, 0x42B230u, 0x6487AFu, 0x57C00Bu, 0x7D247Du, 0x4E63D9u,
        0x9F7F17u, 0xAC38B3u, 0x86DCC5u, 0xB59B61u, 0x93AEFEu, 0xA0E95Au, 0x8A0D2Cu, 0xB94A88u,
        0x5A319Eu, 0x69763Au, 0x43924Cu, 0x70D5E8u, 0x56E077u, 0x65A7D3u, 0x4F43A5u, 0x7C0401u,
        0x3EFE2Eu, 0x0DB98Au, 0x275DFCu, 0x141A58u, 0x322FC7u, 0x016863u, 0x2B8C15u, 0x18CBB1u,
        0xFBB0A7u, 0xC8F703u, 0xE21375u, 0xD154D1u, 0xF7614Eu, 0xC426EAu, 0xEEC29Cu, 0xDD8538u,
    },
    {
        0x000000u, 0x802121u, 0x8010A1u, 0x003180u, 0x800861u, 0x002940u, 0x0018C0u, 0x8039E1u,
        0x800401u, 0x002520u, 0x0014A0u, 0x803581u, 0x000C60u, 0x802D41u, 0x801CC1u, 0x003DE0u,
        0x800231u, 0x002310u, 0x001290u, 0x8033B1u, 0x000A50u, 0x802B71u, 0x801AF1u, 0x003BD0u,
        0x000630u, 0x802711u, 0x801691u, 0x0037B0u, 0x800E51u, 0x002F70u, 0x001EF0u, 0x803FD1u,
        0x800129u, 0x002008u, 0x001188u, 0x8030A9u, 0x000948u, 0x802869u, 0x8019E9u, 0x0038C8u,
        0x000528u, 0x802409u, 0x801589u, 0x0034A8u, 0x800D49u, 0x002C68u, 0x001DE8u, 0x803CC9u,
        0x000318u, 0x802239u, 0x8013B9u, 0x003298u, 0x800B79u, 0x002A58u, 0x001BD8u, 0x803AF9u,
        0x800719u, 0x002638u, 0x0017B8u, 0x803699u, 0x000F78u, 0x802E59u, 0x801FD9u, 0x003EF8u,
        0x8000A5u, 0x002184u, 0x001004u, 0x803125u, 0x0008C4u, 0x8029E5u, 0x801865u, 0x003944u,
        0x0004A4u, 0x802585u, 0x801405u, 0x003524u, 0x800CC5u, 0x002DE4u, 0x001C64u, 0x803D45u,
        0x000294u, 0x8023B5u, 0x801235u, 0x003314u, 0x800AF5u, 0x002BD4u, 0x001A54u, 0x803B75u,
        0x800695u, 0x0027B4u, 0x001634u, 0x803715u, 0x000EF4u, 0x802FD5u, 0x801E55u, 0x003F74u,
        0x00018Cu, 0x8020ADu, 0x80112Du, 0x00300Cu, 0x8009EDu, 0x0028CCu, 0x00194Cu, 0x80386Du,
        0x80058Du, 0x0024ACu, 0x00152Cu, 0x80340Du, 0x000DECu, 0x802CCDu, 0x801D4Du, 0x003C6Cu,
        0x8003BDu, 0x00229Cu, 0x00131Cu, 0x80323Du, 0x000BDCu, 0x802AFDu, 0x801B7Du, 0x003A5Cu,
        0x0007BCu, 0x80269Du, 0x80171Du, 0x00363Cu, 0x800FDDu, 0x002EFCu, 0x001F7Cu, 0x803E5Du,
        0x800063u, 0x002142u, 0x0010C2u, 0x8031E3u, 0x000802u, 0x802923u, 0x8018A3u, 0x003982u,
        0x000462u, 0x802543u, 0x8014C3u, 0x0035E2u, 0x800C03u, 0x002D22u, 0x001CA2u, 0x803D83u,
        0x000252u, 0x802373u, 0x8012F3u, 0x0033D2u, 0x800A33u, 0x002B12u, 0x001A92u, 0x803BB3u,
        0x800653u, 0x002772u, 0x0016F2u, 0x8037D3u, 0x000E32u, 0x802F13u, 0x801E93u, 0x003FB2u,
        0x00014Au, 0x80206Bu, 0x8011EBu, 0x0030CAu, 0x80092Bu, 0x00280Au, 0x00198Au, 0x8038ABu,
        0x80054Bu, 0x00246Au, 0x0015EAu, 0x8034CBu, 0x000D2Au, 0x802C0Bu, 0x801D8Bu, 0x003CAAu,
        0x80037Bu, 0x00225Au, 0x0013DAu, 0x8032FBu, 0x000B1Au, 0x802A3Bu, 0x801BBBu, 0x003A9Au,
        0x00077Au, 0x80265Bu, 0x8017DBu, 0x0036FAu, 0x800F1Bu, 0x002E3Au, 0x001FBAu, 0x803E9Bu,
        0x0000C6u, 0x8021E7u, 0x801067u, 0x003146u, 0x8008A7u, 0x002986u, 0x001806u, 0x803927u,
        0x8004C7u, 0x0025E6u, 0x001466u, 0x803547u, 0x000CA6u, 0x802D87u, 0x801C07u, 0x003D26u,
        0x8002F7u, 0x0023D6u, 0x001256u, 0x803377u, 0x000A96u, 0x802BB7u, 0x801A37u, 0x003B16u,
        0x0006F6u, 0x8027D7u, 0x801657u, 0x003776u, 0x800E97u, 0x002FB6u, 0x001E36u, 0x803F17u,
        0x8001EFu, 0x0020CEu, 0x00114Eu, 0x80306Fu, 0x00098Eu, 0x8028AFu, 0x80192Fu, 0x00380Eu,
        0x0005EEu, 0x8024CFu, 0x80154Fu, 0x00346Eu, 0x800D8Fu, 0x002CAEu, 0x001D2Eu, 0x803C0Fu,
        0x0003DEu, 0x8022FFu, 0x80137Fu, 0x00325Eu, 0x800BBFu, 0x002A9Eu, 0x001B1Eu, 0x803A3Fu,
        0x8007DFu, 0x0026FEu, 0x00177Eu, 0x80365Fu, 0x000FBEu, 0x802E9Fu, 0x801F1Fu, 0x003E3Eu,
    },
};

static uint32_t ph_crc_bits_cpu(const uint8_t *bits, int n, int tab)
{
    const uint32_t *t0 = s_crc_t0[tab];
    const uint32_t *tin = s_crc_tin[tab];
    uint32_t crc = 0;
    int total8 = ((n + 31) / 32) * 4;   /* 32-bit 对齐补零后的字节数 */
    int i = 0, k, nb = 0;
    int full8 = n >> 3;

    /* 完整 8 bit 字节不需要逐位判 i<n；8 个 0/1 字节一次 64-bit 加载，
     * 再用字节→位收集乘法（b_j 在 bit 8j → bit j）压成 1 个 8-bit 字节。 */
    if (((uintptr_t)bits & 7u) == 0u) {
        typedef uint64_t __attribute__((may_alias)) wl_u64a;
        for (; nb < full8; nb++) {
            uint64_t w = *(const wl_u64a *)(const void *)(bits + (nb << 3));
            uint32_t byte = (uint32_t)(((w & 0x0101010101010101ULL) *
                                        0x0102040810204080ULL) >> 56);
            crc = (((crc << 8) & 0xFFFFFFu) ^ t0[(crc >> 16) & 0xFFu] ^
                   tin[byte & 0xFFu]);
        }
    } else {
        for (; nb < full8; nb++) {
            const uint8_t *p = bits + (nb << 3);
            uint32_t byte = (uint32_t)(p[0] & 1u) |
                            ((uint32_t)(p[1] & 1u) << 1) |
                            ((uint32_t)(p[2] & 1u) << 2) |
                            ((uint32_t)(p[3] & 1u) << 3) |
                            ((uint32_t)(p[4] & 1u) << 4) |
                            ((uint32_t)(p[5] & 1u) << 5) |
                            ((uint32_t)(p[6] & 1u) << 6) |
                            ((uint32_t)(p[7] & 1u) << 7);
            crc = (((crc << 8) & 0xFFFFFFu) ^ t0[(crc >> 16) & 0xFFu] ^
                   tin[byte & 0xFFu]);
        }
    }
    i = full8 << 3;
    /* 尾字节（含 n 的对齐零）逐位；i>=n 时整字节为 0，仍要推进 CRC。 */
    for (; nb < total8; nb++) {
        uint32_t byte = 0;
        for (k = 0; k < 8; k++) {
            if (i < n)
                byte |= (uint32_t)(bits[i] & 1u) << k;
            i++;
        }
        crc = (((crc << 8) & 0xFFFFFFu) ^ t0[(crc >> 16) & 0xFFu] ^
               tin[byte & 0xFFu]);
    }
    for (k = 0; k < 3; k++)
        crc = ((crc << 8) & 0xFFFFFFu) ^ t0[(crc >> 16) & 0xFFu];
    return crc & 0xFFFFFFu;
}

uint32_t ph_crc24(const uint8_t *bits, int n)
{
    return ph_crc_bits_cpu(bits, n, 0);
}

uint32_t ph_crc24b(const uint8_t *bits, int n)
{
    return ph_crc_bits_cpu(bits, n, 1);
}
#else
uint32_t ph_crc24(const uint8_t *bits, int n)
{
    uint32_t crc = 0;
    int i = 0;
    while (i + 32 <= n) {
        uint32_t w = 0;
        int k;
        for (k = 0; k < 32; k++)
            w |= (uint32_t)(bits[i + k] & 1u) << k;
        crc = crc24_step(crc, w);
        i += 32;
    }
    if (i < n) {
        uint32_t w = 0;
        int k;
        for (k = i; k < n; k++)
            w |= (uint32_t)(bits[k] & 1u) << (k - i);
        crc = crc24_step(crc, w);
    }
    return crc24_tail(crc) & 0xFFFFFFu;
}

uint32_t ph_crc24b(const uint8_t *bits, int n)
{
    uint32_t crc = 0;
    int i = 0;
    while (i + 32 <= n) {
        uint32_t w = 0;
        int k;
        for (k = 0; k < 32; k++)
            w |= (uint32_t)(bits[i + k] & 1u) << k;
        crc = crc24b_step(crc, w);
        i += 32;
    }
    if (i < n) {
        uint32_t w = 0;
        int k;
        for (k = i; k < n; k++)
            w |= (uint32_t)(bits[k] & 1u) << (k - i);
        crc = crc24b_step(crc, w);
    }
    return crc24b_tail(crc) & 0xFFFFFFu;
}
#endif /* WL_CGRA_TILED */

/* ================================================================ CB 分割
 * TS 38.212 的简化子集：待分割比特 = TB 载荷 + CRC24A（B = A + 24），
 * 按每块 ≤ 776 比特均分，每块补零到 776 后附 CRC24B 得到 800 位系统比特，
 * 再进 LDPC 编码。
 * 返回码块数 C；C > WL_MAX_CB 时返回 0（调用方必须显式拒绝，禁止截断）。
 */
int wl_phy_cb_count(int info_bits)
{
    int c;
    if (info_bits <= 0) return 1;
    c = (info_bits + WL_LDPC_CB_INFO_MAX - 1) / WL_LDPC_CB_INFO_MAX;
    if (c < 1) c = 1;
    if (c > WL_MAX_CB) return 0;
    return c;
}

/* ================================================================ 信道
 * 三径 TDL，分数时延用线性插值落到采样点上。
 */
int ph_ch_build(wl_ph_c *h, int n_fft, const wl_phy_cfg *c, ph_rng *r)
{
    double fs = (double)n_fft * (c->scs_khz > 0.0 ? c->scs_khz : 15.0) * 1e3;
    double ds = c->ds_ns > 0.0 ? c->ds_ns : 500.0;
    double fd = c->speed_kmh / 3.6 * (c->fc_ghz * 1e9) / 3e8;
    double amp[WL_PHY_MAX_TAPS], dly[WL_PHY_MAX_TAPS];
    double sum = 0.0;
    int l, L = 1;
    /* 只有 h[0..L) 会被 h_fft 填充/信道卷积读取；按最大时延上界只清这一段，
     * 不再每 slot 清 4096 个复数（64 KB）。上界与下面 i0 的计算同口径。 */
    int lmax = (int)((double)(WL_PHY_MAX_TAPS - 1) * 1.5 * ds * 1e-9 * fs) + 2;
    if (lmax > WL_PHY_MAX_FFT) lmax = WL_PHY_MAX_FFT;
    if (lmax < 4) lmax = 4;
    ph_zero(h, (uint32_t)sizeof(wl_ph_c) * lmax);

    for (l = 0; l < WL_PHY_MAX_TAPS; l++) {
        dly[l] = (double)l * 1.5 * ds;          /* ns */
        amp[l] = wl_exp(-dly[l] / ds);
        sum += amp[l] * amp[l];
    }
    if (sum <= 0.0) sum = 1.0;
    for (l = 0; l < WL_PHY_MAX_TAPS; l++) amp[l] /= ph_sqrt_fast(sum);

    for (l = 0; l < WL_PHY_MAX_TAPS; l++) {
        double pos = dly[l] * 1e-9 * fs;
        int i0 = (int)pos;
        double frac = pos - (double)i0;
        double ph = 2.0 * WL_PI * ph_uni(r);
        double gain = amp[l] * (0.75 + 0.5 * ph_uni(r));
        wl_ph_c g = ph_mk(gain * wl_cos(ph), gain * wl_sin(ph));
        if (i0 >= WL_PHY_MAX_FFT - 4) i0 = WL_PHY_MAX_FFT - 4;
        h[i0] = ph_add(h[i0], ph_scale(g, 1.0 - frac));
        h[i0 + 1] = ph_add(h[i0 + 1], ph_scale(g, frac));
        if (i0 + 2 > L) L = i0 + 2;
    }
    if (fd > 0.0) {
        double rot = 2.0 * WL_PI * fd * 1e-3;
        wl_ph_c w = ph_mk(wl_cos(rot), wl_sin(rot));
        for (l = 0; l < L; l++) h[l] = ph_mul(h[l], w);
    }
    return L;
}

void ph_conv_channel(wl_ph_c *x, int n, const wl_ph_c *h, int L,
                            double sigma, ph_rng *r)
{
    int i, l;
    if (L == 3 && sigma == 0.0) {
        /* 3 抽头特化：运算顺序与外层循环逐项一致（逐位相同），去掉内层
         * 循环分支，让三个乘法的 4 路乘加与加载并行发射。 */
        const wl_ph_c h0 = h[0], h1 = h[1], h2 = h[2];
        /* 2 输出并行展开：两个输出都从原始输入读，再分别按原顺序累加，
         * 算术顺序不变（逐位相同），只为隐藏 fpu 延迟。 */
        for (i = n - 1; i >= 3; i -= 2) {
            wl_ph_c a0 = x[i], a1 = x[i - 1], a2 = x[i - 2];
            wl_ph_c b0 = x[i - 1], b1 = x[i - 2], b2 = x[i - 3];
            wl_ph_c oa = ph_mk(0.0, 0.0), ob = ph_mk(0.0, 0.0);
            oa = ph_add(oa, ph_mul(h0, a0));
            oa = ph_add(oa, ph_mul(h1, a1));
            oa = ph_add(oa, ph_mul(h2, a2));
            ob = ph_add(ob, ph_mul(h0, b0));
            ob = ph_add(ob, ph_mul(h1, b1));
            ob = ph_add(ob, ph_mul(h2, b2));
            x[i] = oa;
            x[i - 1] = ob;
        }
        for (; i >= 2; i--) {
            wl_ph_c x0 = x[i], x1 = x[i - 1], x2 = x[i - 2];
            wl_ph_c acc = ph_mk(0.0, 0.0);
            acc = ph_add(acc, ph_mul(h0, x0));
            acc = ph_add(acc, ph_mul(h1, x1));
            acc = ph_add(acc, ph_mul(h2, x2));
            x[i] = acc;
        }
        for (; i >= 0; i--) {
            wl_ph_c acc = ph_mk(0.0, 0.0);
            for (l = 0; l < L && l <= i; l++)
                acc = ph_add(acc, ph_mul(h[l], x[i - l]));
            x[i] = acc;
        }
        return;
    }
    for (i = n - 1; i >= 0; i--) {
        wl_ph_c acc = ph_mk(0.0, 0.0);
        for (l = 0; l < L && l <= i; l++) acc = ph_add(acc, ph_mul(h[l], x[i - l]));
        if (sigma > 0.0) {
            acc.re += sigma * ph_gauss(r);
            acc.im += sigma * ph_gauss(r);
        }
        x[i] = acc;
    }
}

/* ================================================================ 性能打点
 * 仅在定义 WL_PROFILE 时生效，默认不改变任何行为。
 * g_wl_prof[i] 累计第 i 段周期：
 *   0 载荷/CRC/CB 分割/LDPC 编码/速率匹配/加扰   1 信道构建
 *   2 每符号发端(IFFT+CP+卷积)                    3 每符号收端(FFT+加噪)
 *   4 DMRS 估计                                   5 均衡+LLR
 *   6 解扰+解速率匹配                             7 LDPC 译码 + CRC
 */
#ifdef WL_PROFILE
#include <stdint.h>
uint64_t g_wl_prof[12];
uint64_t g_wl_prof_tx[8];   /* bucket0 细分：0 info+crc,1 cb循环,2 scrub,3 crc24b,4 enc,5 rm,6 enc copy */
uint64_t g_wl_prof_t;
static inline uint64_t wl_rdcycle(void)
{
    uint64_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}
#define PROF_MARK(i) do { \
    uint64_t _now = wl_rdcycle(); \
    g_wl_prof[i] += _now - g_wl_prof_t; \
    g_wl_prof_t = _now; } while (0)
/* P4.33/P4.34：smoke 最大点窗口 7-counter 累计（perf.h idx: 0 cycles, 1 array_busy,
 * 15 dma_beats, 54 state_dma, 56 state_cpu, 64 agu_busy, 65 bus_busy）；[3] = 每符号收端噪声+写 grid 段。 */
uint64_t g_wl_win_t3[7];
static uint32_t g_wl_win_t3_pre[7];
static inline uint32_t wl_win_rd(uint32_t idx)
{
    return *(volatile uint32_t *)(0x50000100u + 4u * idx);
}
#define WIN_T3_PRE() do { \
    static const uint32_t _wi[7] = { 0u, 1u, 15u, 54u, 56u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_t3_pre[_k] = wl_win_rd(_wi[_k]); } while (0)
#define WIN_T3_ADD() do { \
    static const uint32_t _wi[7] = { 0u, 1u, 15u, 54u, 56u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_t3[_k] += wl_win_rd(_wi[_k]) - g_wl_win_t3_pre[_k]; } while (0)
/* P4.37：[7] 解扰+RM+LDPC+CRC 段窗口 6-counter
 * （0 cycles, 1 array_busy, 3 issued, 4 nop, 15 dma_beats, 64 agu_busy） */
uint64_t g_wl_win_t6[7];
static uint32_t g_wl_win_t6_pre[7];
#define WIN_T6_PRE() do { \
    static const uint32_t _wi6[7] = { 0u, 1u, 3u, 4u, 15u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_t6_pre[_k] = wl_win_rd(_wi6[_k]); } while (0)
#define WIN_T6_ADD() do { \
    static const uint32_t _wi6[7] = { 0u, 1u, 3u, 4u, 15u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_t6[_k] += wl_win_rd(_wi6[_k]) - g_wl_win_t6_pre[_k]; } while (0)
/* P4.38：[2] TX IFFT+CP+信道卷积 段窗口 6-counter（同 T6 指数） */
uint64_t g_wl_win_t2[7];
static uint32_t g_wl_win_t2_pre[7];
#define WIN_T2_PRE() do { \
    static const uint32_t _wi2[7] = { 0u, 1u, 3u, 4u, 15u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_t2_pre[_k] = wl_win_rd(_wi2[_k]); } while (0)
#define WIN_T2_ADD() do { \
    static const uint32_t _wi2[7] = { 0u, 1u, 3u, 4u, 15u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_t2[_k] += wl_win_rd(_wi2[_k]) - g_wl_win_t2_pre[_k]; } while (0)
/* P4.39：[5] 均衡+解调 与 [9] RX FFT 段窗口 6-counter（同 T6 指数） */
uint64_t g_wl_win_t5[7];
static uint32_t g_wl_win_t5_pre[7];
#define WIN_T5_PRE() do { \
    static const uint32_t _wi5[7] = { 0u, 1u, 3u, 4u, 15u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_t5_pre[_k] = wl_win_rd(_wi5[_k]); } while (0)
#define WIN_T5_ADD() do { \
    static const uint32_t _wi5[7] = { 0u, 1u, 3u, 4u, 15u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_t5[_k] += wl_win_rd(_wi5[_k]) - g_wl_win_t5_pre[_k]; } while (0)
uint64_t g_wl_win_t9[7];
static uint32_t g_wl_win_t9_pre[7];
#define WIN_T9_PRE() do { \
    static const uint32_t _wi9[7] = { 0u, 1u, 3u, 4u, 15u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_t9_pre[_k] = wl_win_rd(_wi9[_k]); } while (0)
#define WIN_T9_ADD() do { \
    static const uint32_t _wi9[7] = { 0u, 1u, 3u, 4u, 15u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_t9[_k] += wl_win_rd(_wi9[_k]) - g_wl_win_t9_pre[_k]; } while (0)
/* P4.47：算子级窗口 — TX FFT64 core2 与 LDPC 译码（为面板算子级切分提供实测窗口） */
uint64_t g_wl_win_txf[7];
static uint32_t g_wl_win_txf_pre[7];
#define WIN_TXF_PRE() do { \
    static const uint32_t _wif[7] = { 0u, 1u, 3u, 4u, 15u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_txf_pre[_k] = wl_win_rd(_wif[_k]); } while (0)
#define WIN_TXF_ADD() do { \
    static const uint32_t _wif[7] = { 0u, 1u, 3u, 4u, 15u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_txf[_k] += wl_win_rd(_wif[_k]) - g_wl_win_txf_pre[_k]; } while (0)
uint64_t g_wl_win_ldpc[7];
static uint32_t g_wl_win_ldpc_pre[7];
#define WIN_LDPC_PRE() do { \
    static const uint32_t _wil[7] = { 0u, 1u, 3u, 4u, 15u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_ldpc_pre[_k] = wl_win_rd(_wil[_k]); } while (0)
#define WIN_LDPC_ADD() do { \
    static const uint32_t _wil[7] = { 0u, 1u, 3u, 4u, 15u, 64u, 65u }; \
    for (int _k = 0; _k < 7; _k++) g_wl_win_ldpc[_k] += wl_win_rd(_wil[_k]) - g_wl_win_ldpc_pre[_k]; } while (0)
/* P4.39：[2] 段内部子项计时（rdcycle）：0=TX FFT(core2/core) 1=CP 拷贝 2=ph_conv_channel */
uint64_t g_wl_prof_t2sub[4];
#else
#define PROF_MARK(i) do { } while (0)
#define WIN_T3_PRE() do { } while (0)
#define WIN_T3_ADD() do { } while (0)
#define WIN_T6_PRE() do { } while (0)
#define WIN_T6_ADD() do { } while (0)
#define WIN_T2_PRE() do { } while (0)
#define WIN_T2_ADD() do { } while (0)
#define WIN_T5_PRE() do { } while (0)
#define WIN_T5_ADD() do { } while (0)
#define WIN_T9_PRE() do { } while (0)
#define WIN_T9_ADD() do { } while (0)
#define WIN_TXF_PRE() do { } while (0)
#define WIN_TXF_ADD() do { } while (0)
#define WIN_LDPC_PRE() do { } while (0)
#define WIN_LDPC_ADD() do { } while (0)
#endif

/* ================================================================ 主链路 */
void wl_phy_init(wl_phy_ctx *p, const wl_phy_cfg *c)
{
    ph_zero(p, (uint32_t)sizeof(*p));
    (void)c;
}

/* CB info 装载（0/1 字节 + 补零）：对齐时 8 字节整字写，避免逐字节
 * 写穿缓存的 store 事务。 */
static void ph_fill_cb_info(uint8_t *cb_info, const uint8_t *payload, int bits)
{
    int nw = bits >> 3, rem = bits & 7, w;
    const int total = WL_LDPC_CB_INFO_MAX / 8;   /* 776/8 = 97 */

    if ((((uintptr_t)cb_info | (uintptr_t)payload) & 7u) == 0u) {
        typedef uint64_t __attribute__((may_alias)) ph_u64w;
        ph_u64w *q = (ph_u64w *)(void *)cb_info;
        const ph_u64w *s = (const ph_u64w *)(const void *)payload;
        for (w = 0; w < nw; w++)
            q[w] = s[w] & 0x0101010101010101ULL;
        if (rem) {
            const uint8_t *p = payload + (nw << 3);
            uint64_t v = 0;
            int k;
            for (k = 0; k < rem; k++)
                v |= (uint64_t)(p[k] & 1u) << (8 * k);
            q[w++] = v;
        }
        for (; w < total; w++)
            q[w] = 0;
        return;
    }
    for (w = 0; w < WL_LDPC_CB_INFO_MAX; w++)
        cb_info[w] = (w < bits) ? (uint8_t)(payload[w] & 1u) : 0u;
}

/* CRC24B 尾 24 bit → 24 个 0/1 字节（bit23 在前）；对齐时 3 个 64-bit 字写。 */
static void ph_put_crc24_bits(uint8_t *dst, uint32_t r)
{
    if (((uintptr_t)dst & 7u) == 0u) {
        typedef uint64_t __attribute__((may_alias)) ph_u64c;
        ph_u64c *q = (ph_u64c *)(void *)dst;
        int w, k;
        for (w = 0; w < 3; w++) {
            uint64_t v = 0;
            for (k = 0; k < 8; k++) {
                int idx = w * 8 + k;
                v |= (uint64_t)((r >> (23 - idx)) & 1u) << (8 * k);
            }
            q[w] = v;
        }
        return;
    }
    {
        int i;
        for (i = 0; i < 24; i++)
            dst[i] = (uint8_t)((r >> (23 - i)) & 1u);
    }
}

/* 单 CB 发端：CB 装载(补零) -> CRC24B -> LDPC 编码 -> 打孔 + 环形速率匹配。
 * 返回该 CB 占用的传输比特数 E。 */
static int ph_cb_tx(wl_phy_ctx *p, const uint8_t *payload_bits, int bits,
                    uint8_t *out, int ecb)
{
    uint32_t r;
#ifdef WL_PROFILE
    uint64_t _pt;
#endif

    ph_fill_cb_info(p->cb_info, payload_bits, bits);

#ifdef WL_PROFILE
    _pt = wl_rdcycle();
#endif
    r = ph_crc24b(p->cb_info, WL_LDPC_CB_INFO_MAX);
    ph_put_crc24_bits(p->cb_info + WL_LDPC_CB_INFO_MAX, r);
#ifdef WL_PROFILE
    g_wl_prof_tx[3] += wl_rdcycle() - _pt;
    _pt = wl_rdcycle();
#endif
    wl_ldpc_encode_packed(WL_LDPC_Z_HOST, p->cb_info, s_cw_pack);
#ifdef WL_PROFILE
    g_wl_prof_tx[4] += wl_rdcycle() - _pt;
#endif

    /* 38.212 §5.4.2.1：打孔前 2Zc 个系统比特，其余进环形缓冲，按 rv=0 位选择；
     * 38.211 §5.2.1：对选出的 E 个比特加扰（与收端同一 c_init，可逆）。 */
    {
#ifdef WL_PROFILE
        _pt = wl_rdcycle();
#endif
        /* 编码器输出紧凑码字（520B），打孔后 4000 位；速率匹配展开为
         * 0/1 字节流。rv=0 快路径按 8-bit 整字节展开，避免先写 4160 字节
         * 0/1 码字再逐位拷贝。 */
        if (wl_rm_select_packed(s_cw_pack, WL_LDPC_TX_HOST, WL_LDPC_PUNCT_HOST,
                                ecb, out, 0) != 0)
            return 0;
#ifdef WL_PROFILE
        g_wl_prof_tx[5] += wl_rdcycle() - _pt;
#endif
        /* 加扰在调用方统一做（见 wl_phy_link 的 Gold 段），此处不重复。 */
    }
    return ecb;
}

/* 运行期迭代上限：<=0（含未初始化）回落编译期宏默认，保证旧行为不变。 */
static int ph_ldpc_iter(const wl_phy_cfg *c)
{
    int n = c ? c->ldpc_iter : 0;
    return n > 0 ? n : WL_PHY_LDPC_ITER;
}

/* 单 CB 收端：LLR 合并(含打孔位置置零) -> LDPC 译码 -> CRC24B。 */
/* 8 字节对齐的 64-bit 清零（CVA6 D-cache write-through，每个 32-bit store 一次
 * AXI 写；LLR 缓冲 4160 字，64-bit 写把事务数减半）。仅用于大 int32 缓冲区。 */
typedef uint64_t __attribute__((may_alias)) ph_u64a;
static void ph_zero_i32_fast(int32_t *q, int n)
{
    int i = 0;
    while (i < n && (((uintptr_t)(q + i)) & 7u) != 0)
        q[i++] = 0;
    {
        ph_u64a *w = (ph_u64a *)(void *)(q + i);
        int m = (n - i) >> 1;
        while (m >= 8) {
            w[0] = 0; w[1] = 0; w[2] = 0; w[3] = 0;
            w[4] = 0; w[5] = 0; w[6] = 0; w[7] = 0;
            w += 8; m -= 8; i += 16;
        }
        while (m-- > 0) { *w++ = 0; i += 2; }
    }
    while (i < n)
        q[i++] = 0;
}

/* info 比特（0/1 字节）按 8 字节整字写出；对齐时 8 次 byte store 变 1 次。 */
static void ph_store_info_bits(uint8_t *d, const uint8_t *s, int n)
{
    int i = 0;
    if (((uintptr_t)d & 7u) == 0u) {
        for (; i + 8 <= n; i += 8) {
            uint64_t w = (uint64_t)(s[i] & 1u) |
                         ((uint64_t)(s[i + 1] & 1u) << 8) |
                         ((uint64_t)(s[i + 2] & 1u) << 16) |
                         ((uint64_t)(s[i + 3] & 1u) << 24) |
                         ((uint64_t)(s[i + 4] & 1u) << 32) |
                         ((uint64_t)(s[i + 5] & 1u) << 40) |
                         ((uint64_t)(s[i + 6] & 1u) << 48) |
                         ((uint64_t)(s[i + 7] & 1u) << 56);
            *(uint64_t *)(void *)(d + i) = w;
        }
    }
    for (; i < n; i++) d[i] = (uint8_t)(s[i] & 1u);
}

/* P3.2b：解速率匹配直接写入（llr_cb 只初始化一次）。
 * 环形映射：e[0..first) → llr_cb[start..start+first)；若 ecb>first，
 * e[first..ecb) → llr_cb[0..wrap)。其余区间清零；输入仅 int16，
 * 钳位 ±32000 对 -32768/32767 两个端点仍有效，与旧"先清零再累加"逐位一致。 */
static inline __attribute__((always_inline)) int32_t ph_clip_i16(int32_t v)
{
    if (v > 32000) v = 32000;
    if (v < -32000) v = -32000;
    return v;
}

static void ph_rm_store_cb(int32_t *llr_cb, const int16_t *e, int ecb)
{
    const int start = WL_LDPC_PUNCT_HOST;
    const int ncb = WL_LDPC_N_HOST;
    int first = ecb;
    int wrap = 0, jj;

    if (start + first > ncb) first = ncb - start;
    if (ecb > first) wrap = ecb - first;

    if (wrap > 0) ph_zero_i32_fast(llr_cb + wrap, start - wrap);
    else ph_zero_i32_fast(llr_cb, start);
    if (start + first < ncb)
        ph_zero_i32_fast(llr_cb + start + first, ncb - start - first);

    /* P4.43：copy 段（实测 ~10.5k 拍，占 [6] 的 RM 14.0k 大头）优化：
     * - tiled 路径 demap LLR 已限幅 ±4096（fx_llr_d2 / wl_phy_demap 均 clamp），
     *   ph_clip_i16(±32000) 是 no-op → 直接符号扩展；
     * - 64-bit 合并两次 32-bit store（write-through 写事务减半）。 */
    {
        jj = 0;
        while (jj < first && (((uintptr_t)(llr_cb + start + jj)) & 7u) != 0) {
            llr_cb[start + jj] = (int32_t)e[jj];
            jj++;
        }
        /* P4.53：16 个 int32/迭代（8×64-bit）再减循环与地址开销。 */
        for (; jj + 16 <= first; jj += 16) {
            uint64_t *d = (uint64_t *)(void *)(llr_cb + start + jj);
            d[0] = ((uint64_t)(uint32_t)(int32_t)e[jj + 1] << 32) | (uint32_t)(int32_t)e[jj];
            d[1] = ((uint64_t)(uint32_t)(int32_t)e[jj + 3] << 32) | (uint32_t)(int32_t)e[jj + 2];
            d[2] = ((uint64_t)(uint32_t)(int32_t)e[jj + 5] << 32) | (uint32_t)(int32_t)e[jj + 4];
            d[3] = ((uint64_t)(uint32_t)(int32_t)e[jj + 7] << 32) | (uint32_t)(int32_t)e[jj + 6];
            d[4] = ((uint64_t)(uint32_t)(int32_t)e[jj + 9] << 32) | (uint32_t)(int32_t)e[jj + 8];
            d[5] = ((uint64_t)(uint32_t)(int32_t)e[jj + 11] << 32) | (uint32_t)(int32_t)e[jj + 10];
            d[6] = ((uint64_t)(uint32_t)(int32_t)e[jj + 13] << 32) | (uint32_t)(int32_t)e[jj + 12];
            d[7] = ((uint64_t)(uint32_t)(int32_t)e[jj + 15] << 32) | (uint32_t)(int32_t)e[jj + 14];
        }
        for (; jj + 1 < first; jj += 2) {
            uint64_t w2 = ((uint64_t)(uint32_t)(int32_t)e[jj + 1] << 32) |
                          (uint32_t)(int32_t)e[jj];
            *(uint64_t *)(void *)(llr_cb + start + jj) = w2;
        }
        if (jj < first)
            llr_cb[start + jj] = (int32_t)e[jj];
    }
    for (jj = 0; jj < wrap; jj++)
        llr_cb[jj] = (int32_t)e[first + jj];
}

static int ph_cb_rx(wl_phy_ctx *p, const wl_phy_cfg *c, wl_cb_meta *m,
                    uint8_t *info_out)
{
    int32_t rx = 0;
    int i, iters, ok;
    RX6_T0(_t6cb);

#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
    {
        RX6_T0(_t6f);
        s_fx_fft_agu_valid = 0;   /* 随后的 LDPC 译码会重配 AGU */
        s_fch_cfg_valid = 0;
        RX6_ACC(_t6f, 6);
    }
#endif

    RX6_T0(_t6rm);
    ph_rm_store_cb(p->llr_cb, &p->llr[m->coded_off], m->ecb);
    RX6_ACC(_t6rm, 2);
    RX6_T0(_t6z);
    RX6_ACC(_t6z, 1);   /* P3.2b：清零已并入 ph_rm_store_cb，保留槽位兼容解析 */

    RX6_T0(_t6ld);
    WIN_LDPC_PRE();
    iters = wl_ldpc_decode(WL_LDPC_Z_HOST, p->llr_cb, ph_ldpc_iter(c), 1,
                           p->cw_cb);
    WIN_LDPC_ADD();
    RX6_ACC(_t6ld, 3);
    m->iters = iters;
    p->st.ldpc_iters += iters;
    p->st.ldpc_ops += (int64_t)iters * (int64_t)WL_LDPC_E_HOST;
    p->st.cb_cnt++;

    RX6_T0(_t6crc);
    for (i = 0; i < 24; i++)
        rx = (rx << 1) | (int32_t)(p->cw_cb[WL_LDPC_CB_INFO_MAX + i] & 1u);
    ok = (rx == (int32_t)ph_crc24b(p->cw_cb, WL_LDPC_CB_INFO_MAX));
    if (!ok) p->st.cb_fail++;
    m->ok = ok;
    RX6_ACC(_t6crc, 4);

    RX6_T0(_t6st);
    ph_store_info_bits(info_out, p->cw_cb, m->info_bits);
    RX6_ACC(_t6st, 7);
    RX6_ACC(_t6cb, 5);
    return ok;
}

#if defined(WL_LDPC_CGRA_PAIR)
#include <stdlib.h>
/* 双 CB 交错译码（T-2CB@1，仅显式 -DWL_LDPC_CGRA_PAIR=1 且链接 decode42 时启用；
 * host（非 CGRA_LEAF）不编译本块，故全链数值逐字不变。 */
static int32_t s_llr_b[WL_LDPC_N_HOST];
static uint8_t s_cw_b[WL_LDPC_N_HOST];
static int     s_use42[WL_LDPC_CGRA_MB];
static int     s_use_init = 0;
static int     s_pipe_init = 0;
static int     s_pipe_on = 0;

/* WL_PHY_CGRA_PIPE / WL_LDPC_PIPE=1 时才走 submit/finish 异步流水；默认关闭保基线。 */
static int ph_pipe_enabled(void)
{
    if (!s_pipe_init) {
        const char *e = getenv("WL_PHY_CGRA_PIPE");
        if (!e) e = getenv("WL_LDPC_PIPE");
        s_pipe_on = (e && e[0] != '\0' && e[0] != '0');
        s_pipe_init = 1;
    }
    return s_pipe_on;
}

static void ph_cb_prepare(wl_phy_ctx *p, wl_cb_meta *m, int32_t *llr)
{
    int j;

    for (j = 0; j < WL_LDPC_N_HOST; j++) llr[j] = 0;

    /* 解扰在调用方统一做（读回 p->scr 缓存），此处只做解速率匹配。 */

    /* 38.212 §5.4.2.1 解速率匹配：E 个软值按同一映射合并回环形缓冲 */
    wl_rm_combine_i16_blk(&p->llr[m->coded_off], m->ecb,
                          llr + WL_LDPC_PUNCT_HOST, WL_LDPC_TX_HOST, 0, NULL);

    /* 译码前限幅（等价旧实现的 ±32000 钳位，收敛到统一算子） */
    wl_llr_clip_blk(llr + WL_LDPC_PUNCT_HOST, WL_LDPC_TX_HOST, 32000);
}

static int ph_cb_finalize(wl_phy_ctx *p, wl_cb_meta *m, uint8_t *cw,
                          int iters, uint8_t *info_out)
{
    int i, ok;
    int32_t rx = 0;

    m->iters = iters;
    p->st.ldpc_iters += iters;
    p->st.ldpc_ops += (int64_t)iters * (int64_t)WL_LDPC_E_HOST;
    p->st.cb_cnt++;
    for (i = 0; i < 24; i++)
        rx = (rx << 1) | (int32_t)(cw[WL_LDPC_CB_INFO_MAX + i] & 1u);
    ok = (rx == (int32_t)ph_crc24b(cw, WL_LDPC_CB_INFO_MAX));
    if (!ok) p->st.cb_fail++;
    m->ok = ok;
    for (i = 0; i < m->info_bits; i++)
        info_out[i] = (uint8_t)(cw[i] & 1u);
    return ok;
}

static void ph_cb_rx_pair(wl_phy_ctx *p, const wl_phy_cfg *c, wl_cb_meta *m0,
                          wl_cb_meta *m1, uint8_t *info0, uint8_t *info1)
{
    int itA, itB, k;
    int iter = ph_ldpc_iter(c);

    if (!s_use_init) {
        for (k = 0; k < WL_LDPC_CGRA_MB; k++) s_use42[k] = 1;
        s_use_init = 1;
    }

    if (ph_pipe_enabled()) {
        /* 跨码块流水：CB0 submit 后立即返回，CPU 侧准备 CB1 与 CB0 阵列计算重叠；
         * 再 join/finish 二者。任一环节失败则回退下面的同步交错路径。 */
        int ok = 0;
        ph_cb_prepare(p, m0, p->llr_cb);
        if (wl_ldpc_decode_async_submit(p->llr_cb, iter, p->cw_cb,
                                        s_use42) == 0) {
            ph_cb_prepare(p, m1, s_llr_b);
            itA = wl_ldpc_decode_async_finish();
            if (itA >= 0 &&
                wl_ldpc_decode_async_submit(s_llr_b, iter, s_cw_b,
                                            s_use42) == 0) {
                itB = wl_ldpc_decode_async_finish();
                if (itB >= 0) ok = 1;
            }
        }
        if (ok) {
            ph_cb_finalize(p, m0, p->cw_cb, itA, info0);
            ph_cb_finalize(p, m1, s_cw_b, itB, info1);
            return;
        }
    }

    ph_cb_prepare(p, m0, p->llr_cb);
    ph_cb_prepare(p, m1, s_llr_b);
    if (g_wl_rt_cgra_off & 2u) {
        /* P1.0c：同 ELF 的 CPU 参考译码（与 V1c 同一路径）。 */
        itA = wl_ldpc_decode(WL_LDPC_CGRA_ZC, (int32_t *)(uintptr_t)p->llr_cb,
                             iter, 1, p->cw_cb);
        itB = wl_ldpc_decode(WL_LDPC_CGRA_ZC, (int32_t *)(uintptr_t)s_llr_b,
                             iter, 1, s_cw_b);
    } else {
        wl_ldpc_decode_cgra_mixed_pair(p->llr_cb, s_llr_b, iter,
                                       p->cw_cb, s_cw_b, s_use42, s_use42,
                                       &itA, &itB);
    }
    ph_cb_finalize(p, m0, p->cw_cb, itA, info0);
    ph_cb_finalize(p, m1, s_cw_b, itB, info1);
}
#endif

static void ph_fill_tx_buffer(wl_phy_ctx *p, int sym, int n_sc, int qm,
                              int *bitpos, int coded_cap, int off,
                              const int *dmrs_sym, uint32_t seed, wl_ph_c *tx);

int phy_run(wl_phy_ctx *p, const wl_phy_cfg *c, double snr_db,
                   int qm, double rate, uint64_t seed,
                   wl_stim *stim, int rx_only, int do_rx)
{
    ph_rng rng;
    ph_gold gold;
    int n_sym, n_data_sym;
    int prb, n_sc, n_fft, off, cp, L, i, k, sym, cb;
    int coded_cap, info_len, enc_len, ns, bitpos, llr_pos, n_cb;
    int target = c->target_coded > 0 ? c->target_coded : 0;
    int dmrs_sym[2];
    double snr_lin, nstd, hpow = 0.0, nmse, evm_err = 0.0, evm_ref = 0.0;
    double sigma2_eff, int_amp;
    double nb_load_factor = 1.0;
    uint32_t crc_tx, crc_rx;
    int ok, dec_err = 0, raw_err = 0, raw_bits = 0;

#ifdef WL_PROFILE
    g_wl_prof_t = wl_rdcycle();
#endif
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
    s_fx_fft_agu_valid = 0;
    s_fch_cfg_valid = 0;
#endif
    ph_build_tables();

    if (rx_only) {
        if (!stim) return 0;
        n_sym = stim->n_sym;
        n_data_sym = stim->n_data_sym;
        prb = stim->prb;
        n_sc = stim->n_sc;
        n_fft = stim->n_fft;
        off = stim->off;
        cp = stim->cp;
        coded_cap = stim->coded_cap;
        info_len = stim->info_len;
        enc_len = stim->enc_len;
        qm = stim->qm;
        n_cb = stim->n_cb;
        dmrs_sym[0] = stim->dmrs_sym[0];
        dmrs_sym[1] = stim->dmrs_sym[1];
        hpow = stim->hpow;
        rate = stim->rate;
        for (sym = 0; sym < WL_PHY_MAX_SYM; sym++)
            for (i = 0; i < WL_PHY_MAX_SC; i++)
                p->grid[sym][i] = stim->grid[sym][i];
        for (k = 0; k < 2; k++)
            for (i = 0; i < WL_PHY_MAX_SC; i++) {
                p->dmrs_re[k][i] = stim->dmrs_re[k][i];
                p->dmrs_im[k][i] = stim->dmrs_im[k][i];
            }
        for (i = 0; i < WL_PHY_MAX_FFT; i++)
            p->h_true[i] = stim->h_true[i];
        for (i = 0; i < WL_PHY_MAX_INFO; i++)
            p->info[i] = stim->info[i];
        for (i = 0; i < WL_PHY_MAX_CODED; i++)
            p->coded[i] = stim->coded[i];
        for (i = 0; i < WL_PHY_SCR_WORDS; i++)
            p->scr[i] = stim->scr[i];
        for (i = 0; i < WL_MAX_CB; i++)
            p->cb_meta[i] = stim->cb_meta[i];
        goto rx_block;
    }

    if (qm != 2 && qm != 4 && qm != 6 && qm != 8) qm = 2;
    if (!(rate > 0.0)) rate = 0.5;
    if (rate > 1.0) rate = 1.0;
    /* 码率上限：LDPC BG2/Zc=80 的 CB 容量决定了满带宽 TB 的可用码率窗口，
     * 这是工作点定义（不是运行时截断），超限由下方 cb 数校验显式拒绝。 */
    if (c->rate_cap > 0.0 && rate > c->rate_cap) rate = c->rate_cap;

    n_sym = c->n_sym > 0 ? c->n_sym : 14;
    if (n_sym > WL_PHY_MAX_SYM) n_sym = WL_PHY_MAX_SYM;
    if (n_sym < 4) n_sym = 4;
    n_data_sym = n_sym - 2;

    /* 带宽：固定工作点优先；否则由目标编码比特数反推，保证码率与调度一致 */
    if (c->fixed_prb > 0) {
        prb = c->fixed_prb;
    } else {
        int budget = target > 0 ? target : 2048;
        prb = (budget + 12 * n_data_sym * qm - 1) / (12 * n_data_sym * qm);
    }
    if (prb < 1) prb = 1;
    if (c->max_prb > 0 && prb > c->max_prb) prb = c->max_prb;
    if (prb > WL_PHY_MAX_PRB) prb = WL_PHY_MAX_PRB;

    n_sc = prb * 12;
    n_fft = ph_next_pow2(2 * n_sc);
    if (n_fft < n_sc) n_fft = WL_PHY_MAX_FFT;   /* 满带宽时的兜底 */
    off = (n_fft - n_sc) / 2;
    cp = n_fft / 8;

    coded_cap = n_sc * n_data_sym * qm;
    if (coded_cap > WL_PHY_MAX_CODED) coded_cap = WL_PHY_MAX_CODED;

    info_len = (int)((double)coded_cap * rate);
    if (info_len > WL_PHY_MAX_INFO) info_len = WL_PHY_MAX_INFO;
    if (info_len < 64) info_len = 64;

    /* ---- 显式上限：TB 超出 WL_MAX_CB 个码块容量时拒绝，禁止静默截断 ---- */
    n_cb = wl_phy_cb_count(info_len);
    if (n_cb == 0) {
        p->st.cb_clamp_cnt++;
        return 0;                      /* NACK + 计数，绝不截断后假装跑通 */
    }
    enc_len = n_cb * WL_LDPC_N_HOST;

    /* ---- 发端：载荷 + CRC24A ---- */
    ph_seed(&rng, seed);
#ifdef WL_PROFILE
    { uint64_t _pt = wl_rdcycle();
#endif
    {
        int nb_info = info_len - 24;
        /* P4.54：8× 展开（每 bit 仍各取一次 ph_u32，序列逐位不变），减循环开销。 */
        for (i = 0; i + 8 <= nb_info; i += 8) {
            p->info[i + 0] = (uint8_t)(ph_u32(&rng) & 1u);
            p->info[i + 1] = (uint8_t)(ph_u32(&rng) & 1u);
            p->info[i + 2] = (uint8_t)(ph_u32(&rng) & 1u);
            p->info[i + 3] = (uint8_t)(ph_u32(&rng) & 1u);
            p->info[i + 4] = (uint8_t)(ph_u32(&rng) & 1u);
            p->info[i + 5] = (uint8_t)(ph_u32(&rng) & 1u);
            p->info[i + 6] = (uint8_t)(ph_u32(&rng) & 1u);
            p->info[i + 7] = (uint8_t)(ph_u32(&rng) & 1u);
        }
        for (; i < nb_info; i++) p->info[i] = (uint8_t)(ph_u32(&rng) & 1u);
    }
    crc_tx = ph_crc24(p->info, info_len - 24);
    for (i = 0; i < 24; i++)
        p->info[info_len - 24 + i] = (uint8_t)((crc_tx >> (23 - i)) & 1u);
#ifdef WL_PROFILE
    g_wl_prof_tx[0] += wl_rdcycle() - _pt; }
    {
    uint64_t _pt = wl_rdcycle();
#endif

    /* ---- CB 分割 + LDPC 编码 + 打孔/速率匹配 ---- */
    {
        int payload = info_len;          /* B = TB 载荷 + CRC24A */
        int e_base = coded_cap / n_cb;
        int e_rem = coded_cap % n_cb;
        int pos = 0;
        for (cb = 0; cb < n_cb; cb++) {
            wl_cb_meta *m = &p->cb_meta[cb];
            int start = cb * WL_LDPC_CB_INFO_MAX;
            int bits = payload - start;
            int ecb = e_base + (cb < e_rem ? 1 : 0);
            if (bits > WL_LDPC_CB_INFO_MAX) bits = WL_LDPC_CB_INFO_MAX;
            if (bits < 0) bits = 0;
            ph_cb_tx(p, p->info + start, bits, p->coded + pos, ecb);
            /* p->enc 逐 CB 码字快照只是调试镜像（不在结果契约、无任何
             * 运行时消费者）；保留会把 4160 字节/码块白拷一遍。 */
            m->info_bits = bits;
            m->start = start;
            m->ecb = ecb;
            m->coded_off = pos;
            m->iters = 0;
            m->ok = 0;
            pos += ecb;
        }
    }
#ifdef WL_PROFILE
    g_wl_prof_tx[1] += wl_rdcycle() - _pt;
    }
#endif

    /* 38.211 §5.2.1 加扰：算子实现（与旧内联 Gold 逐位等价），
     * 同时缓存扰码位到 p->scr，供收端解扰直接读回。 */
#ifdef WL_PROFILE
    { uint64_t _pt = wl_rdcycle();
#endif
    wl_scr_bits_mask_packed_blk(p->coded, p->scr, coded_cap,
                                (uint32_t)(seed ^ 0x5A5Au));
#ifdef WL_PROFILE
    g_wl_prof_tx[2] += wl_rdcycle() - _pt; }
#endif
    PROF_MARK(0);

    /* ---- 信道准备 ---- */
    snr_lin = wl_pow10((snr_db - c->noise_fig_db) / 10.0);
    if (snr_lin < 1e-9) snr_lin = 1e-9;

    P1_T0(_p1a);
    L = ph_ch_build(p->h_ir, n_fft, c, &rng);
    P1_ACC(_p1a, 0);

    /* 真实频响：补零后一次 FFT（写入静态 h_fft，避免 4096 点栈数组） */
    P1_T0(_p1b);
    for (i = 0; i < n_fft; i++)
        p->h_fft[i] = i < L ? p->h_ir[i] : ph_mk(0.0, 0.0);
    P1_ACC(_p1b, 1);
    P1_T0(_p1c);
    wl_phy_fft(p->h_fft, n_fft, 0);
    P1_ACC(_p1c, 2);
    P1_T0(_p1d);
    for (i = 0; i < n_fft; i++) p->h_true[i] = p->h_fft[i];

    for (i = 0; i < n_sc; i++) hpow += ph_abs2(p->h_true[off + i]);
    hpow /= (double)n_sc;
    P1_ACC(_p1d, 3);

    /* FFT 后每维噪声方差 = hpow/(2*snr)。频域加噪与"时域白噪过 FFT"
     * 统计等价，而 CP 段的噪声本来就被丢弃，所以省下 6 倍高斯采样。 */
    nstd = ph_sqrt_fast(hpow / (2.0 * snr_lin));

    PROF_MARK(1);
    dmrs_sym[0] = 2;
    dmrs_sym[1] = n_sym >= 12 ? 11 : n_sym - 2;

    /* ---- 逐符号：映射 -> IFFT -> CP -> 多径 -> 噪声 -> 去 CP -> FFT ---- */
    /* 确定性干扰注入：固定功率比 + 邻区驱动功率，无状态伪随机相位，不推进 rng。
     * 幅度 sqrt(2*P_int) 的 QPSK 使每维干扰功率 = P_int；IRC 近似抑制一半。 */
    int_amp = 0.0;
    /* B2 加厚：邻区负载逐 slot 确定性起伏（均值 1，范围 [1-var,1+var]）。
     * 纯哈希 mix，不推进 rng；var==0 时不改变原表达式（默认零回归）。 */
    if (c->n_cells > 1 && c->neighbor_load_var > 0.0) {
        uint32_t x = (uint32_t)c->slot * 0x9E3779B1u + 0x85EBCA6Bu;
        x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15;
        x *= 0x846CA68Bu; x ^= x >> 16;
        nb_load_factor = 1.0 + c->neighbor_load_var *
                         (2.0 * (double)(x & 0xFFFFFFu) / 16777216.0 - 1.0);
    }
    {
        double p_int = 0.0;
        if (c->interference_ratio_lin > 0.0)
            p_int += c->interference_ratio_lin * nstd * nstd *
                     (c->irc_mode ? 0.5 : 1.0);
        if (c->n_cells > 1) {
            /* 邻区干扰：邻区数 × 负载 × 隔离衰减；n_cells==1 或隔离足够大时趋 0。 */
            double load = c->neighbor_load_pct * 0.01;
            double iso = wl_pow10(-c->cell_isolation_db / 10.0);
            if (c->neighbor_load_var > 0.0) load *= nb_load_factor;
            p_int += (double)c->n_cells * load * nstd * nstd * iso;
        }
        if (p_int > 0.0) int_amp = ph_sqrt_fast(2.0 * p_int);
    }
    bitpos = 0;
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
    if (n_fft == 64) {
        /* P4.45：TX 缓冲窗口外（[0,off) 与 [off+n_sc,64)）永远为 0——进链前
         * 一次清两缓冲即可；省掉 ph_fill_tx_buffer 每符号 64 点全清（14 次）。 */
        for (i = 0; i < 64; i++) {
            s_fx_tx_pair[0][i] = ph_mk(0.0, 0.0);
            s_fx_tx_pair[1][i] = ph_mk(0.0, 0.0);
        }
        /* 两符号打包：一次 stage1/stage2 内核各处理两个 64 点 FFT；
         * map/DMRS/CP/信道卷积仍按符号顺序，噪声 RNG 也按原顺序。 */
        for (sym = 0; sym < n_sym; sym += 2) {
            int npair = (sym + 1 < n_sym) ? 2 : 1;
            int j;
#ifdef WL_PROFILE
            uint32_t _t2s;
#endif
            for (j = 0; j < npair; j++)
                ph_fill_tx_buffer(p, sym + j, n_sc, qm, &bitpos, coded_cap,
                                  off, dmrs_sym, seed, s_fx_tx_pair[j]);
            PROF_MARK(8);
            WIN_T2_PRE();
            WIN_TXF_PRE();
#ifdef WL_PROFILE
            _t2s = (uint32_t)wl_rdcycle();
#endif
            if (npair == 2)
                ph_fft64_fx_core2(s_fx_tx_pair[0], s_fx_tx_pair[1], 1,
                                  off, n_sc, 0, 0, 0, 0,
                                  s_fx_td_pair[0] + cp, s_fx_td_pair[1] + cp,
                                  0, 0);
            else
                ph_fft64_fx_core(s_fx_tx_pair[0], 1, off, n_sc, 0, 0);
            WIN_TXF_ADD();
            p->st.fft_ops += (int64_t)(n_fft / 2) * ph_log2i(n_fft) * npair;
#ifdef WL_PROFILE
            { uint32_t _n = (uint32_t)wl_rdcycle(); g_wl_prof_t2sub[0] += _n - _t2s; _t2s = _n; }
#endif
            for (j = 0; j < npair; j++) {
                int i2;
#ifdef WL_PROFILE
                uint32_t _t2c = (uint32_t)wl_rdcycle();
#endif
                if (npair == 2) {
                    /* TX 输出已直接写进 td[cp..cp+63]；只需补前 cp 个循环前缀 */
                    for (i2 = 0; i2 < cp; i2++)
                        s_fx_td_pair[j][i2] = s_fx_td_pair[j][n_fft + i2];
                } else {
                    for (i2 = 0; i2 < cp; i2++)
                        s_fx_td_pair[j][i2] = s_fx_tx_pair[j][n_fft - cp + i2];
                    for (i2 = 0; i2 < n_fft; i2++)
                        s_fx_td_pair[j][cp + i2] = s_fx_tx_pair[j][i2];
                }
#ifdef WL_PROFILE
                { uint32_t _n = (uint32_t)wl_rdcycle(); g_wl_prof_t2sub[1] += _n - _t2c; _t2c = _n; }
#endif
                ph_conv_channel(s_fx_td_pair[j], n_fft + cp, p->h_ir, L,
                                0.0, &rng);
#ifdef WL_PROFILE
                { uint32_t _n = (uint32_t)wl_rdcycle(); g_wl_prof_t2sub[2] += _n - _t2c; _t2c = _n; }
#endif
                if (npair != 2) {
                    for (i2 = 0; i2 < n_fft; i2++)
                        s_fx_rx_pair[j][i2] = s_fx_td_pair[j][cp + i2];
                }
            }
            WIN_T2_ADD();
            PROF_MARK(2);

            WIN_T9_PRE();
            if (npair == 2)
                ph_fft64_fx_core2(s_fx_td_pair[0] + cp, s_fx_td_pair[1] + cp, 0,
                                  0, 0, s_fft_qre2[0], s_fft_qim2[0],
                                  s_fft_qre2[1], s_fft_qim2[1], 0, 0,
                                  off, n_sc);
            else
                ph_fft64_fx_core(s_fx_rx_pair[0], 0, 0, 0,
                                 s_fft_qre2[0], s_fft_qim2[0]);
            p->st.fft_ops += (int64_t)(n_fft / 2) * ph_log2i(n_fft) * npair;
            PROF_MARK(9);
            WIN_T9_ADD();
            WIN_T3_PRE();

            for (j = 0; j < npair; j++) {
                int sy = sym + j, i2;
                for (i2 = 0; i2 < n_sc; i2++) {
                    double nr = nstd * ph_gauss(&rng);
                    double ni = nstd * ph_gauss(&rng);
                    int32_t qr, qi;
                    if (int_amp > 0.0) {
                        uint32_t xi = (uint32_t)seed * 2654435761u +
                                      (uint32_t)sy * 40503u +
                                      (uint32_t)i2 * 2246822519u + 0x9E3779B9u;
                        nr += ((xi & 1u) ? 0.70710678118654752
                                         : -0.70710678118654752) * int_amp;
                        ni += ((xi & 2u) ? 0.70710678118654752
                                         : -0.70710678118654752) * int_amp;
                    }
                    qr = s_fft_qre2[j][off + i2] + ph_fx_rd(nr * 4096.0);
                    qi = s_fft_qim2[j][off + i2] + ph_fx_rd(ni * 4096.0);
                    s_fxg_re[sy][i2] = qr;
                    s_fxg_im[sy][i2] = qi;
                    p->grid[sy][i2] = ph_mk((double)qr * (1.0 / 4096.0),
                                            (double)qi * (1.0 / 4096.0));
                }
            }
            WIN_T3_ADD();
            PROF_MARK(3);
        }
    } else
#endif
    {
    for (sym = 0; sym < n_sym; sym++) {
        int is_dmrs = (sym == dmrs_sym[0] || sym == dmrs_sym[1]);

        for (i = 0; i < n_sc; i++) s_grid_row[i] = ph_mk(0.0, 0.0);

        if (is_dmrs) {
            int dk = (sym == dmrs_sym[0]) ? 0 : 1;
            ph_gold_init(&gold, (uint32_t)(seed + (uint32_t)sym * 7919u));
            for (i = 0; i < n_sc; i += 2) {
                double re = 1.0 - 2.0 * (double)ph_gold_next(&gold);
                double im = 1.0 - 2.0 * (double)ph_gold_next(&gold);
                p->dmrs_re[dk][i] = re;     /* 收发共用，RX 不再重新生成 */
                p->dmrs_im[dk][i] = im;
                s_grid_row[i] = ph_mk(re * 0.70710678118654752,
                                      im * 0.70710678118654752);
            }
        } else {
            int nb = n_sc * qm;
            if (bitpos + nb > coded_cap) nb = coded_cap - bitpos;
            if (nb > 0) {
                wl_phy_map(&p->coded[bitpos], nb, qm, s_map_tmp);
                ns = nb / qm;
                for (i = 0; i < ns && i < n_sc; i++) s_grid_row[i] = s_map_tmp[i];
            }
            bitpos += n_sc * qm;
        }

        for (i = 0; i < n_fft; i++) p->tx[i] = ph_mk(0.0, 0.0);
        for (i = 0; i < n_sc; i++) p->tx[off + i] = s_grid_row[i];

        PROF_MARK(8);
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
        if (n_fft == 64)
            ph_fft64_fx_core(p->tx, 1, off, n_sc, 0, 0);
        else
#endif
        wl_phy_fft(p->tx, n_fft, 1);
        p->st.fft_ops += (int64_t)(n_fft / 2) * ph_log2i(n_fft);

        for (i = 0; i < cp; i++) p->td[i] = p->tx[n_fft - cp + i];
        for (i = 0; i < n_fft; i++) p->td[cp + i] = p->tx[i];
        ph_conv_channel(p->td, n_fft + cp, p->h_ir, L, 0.0, &rng);
        PROF_MARK(2);

        for (i = 0; i < n_fft; i++) p->rx[i] = p->td[cp + i];
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
        if (n_fft == 64) {
            /* RX FFT 输出保持 Q12 整数，噪声/干扰在边界量化后直接加在整数上；
             * p->grid 写回量化值（q/4096 是精确 double，rx_only 入口可无损还原），
             * 符号循环内同时把定点 grid 存到 s_fxg_* 供定点 RX 使用。 */
            ph_fft64_fx_core(p->rx, 0, 0, 0, s_fft_qre, s_fft_qim);
            p->st.fft_ops += (int64_t)(n_fft / 2) * ph_log2i(n_fft);
            PROF_MARK(9);
            for (i = 0; i < n_sc; i++) {
                double nr = nstd * ph_gauss(&rng);
                double ni = nstd * ph_gauss(&rng);
                int32_t qr, qi;
                if (int_amp > 0.0) {
                    uint32_t xi = (uint32_t)seed * 2654435761u +
                                  (uint32_t)sym * 40503u +
                                  (uint32_t)i * 2246822519u + 0x9E3779B9u;
                    nr += ((xi & 1u) ? 0.70710678118654752
                                     : -0.70710678118654752) * int_amp;
                    ni += ((xi & 2u) ? 0.70710678118654752
                                     : -0.70710678118654752) * int_amp;
                }
                qr = s_fft_qre[off + i] + ph_fx_rd(nr * 4096.0);
                qi = s_fft_qim[off + i] + ph_fx_rd(ni * 4096.0);
                s_fxg_re[sym][i] = qr;
                s_fxg_im[sym][i] = qi;
                p->grid[sym][i] = ph_mk((double)qr * (1.0 / 4096.0),
                                        (double)qi * (1.0 / 4096.0));
            }
            PROF_MARK(3);
        } else
#endif
        {
        wl_phy_fft(p->rx, n_fft, 0);
        p->st.fft_ops += (int64_t)(n_fft / 2) * ph_log2i(n_fft);
        PROF_MARK(9);

        for (i = 0; i < n_sc; i++) {
            p->rx[off + i].re += nstd * ph_gauss(&rng);
            p->rx[off + i].im += nstd * ph_gauss(&rng);
            if (int_amp > 0.0) {
                uint32_t xi = (uint32_t)seed * 2654435761u +
                              (uint32_t)sym * 40503u +
                              (uint32_t)i * 2246822519u + 0x9E3779B9u;
                p->rx[off + i].re += ((xi & 1u) ? 0.70710678118654752
                                                : -0.70710678118654752) * int_amp;
                p->rx[off + i].im += ((xi & 2u) ? 0.70710678118654752
                                                : -0.70710678118654752) * int_amp;
            }
            p->grid[sym][i] = p->rx[off + i];
        }
        PROF_MARK(3);
        }
    }

    }

    if (stim) {
        stim->n_sym = n_sym;
        stim->n_data_sym = n_data_sym;
        stim->prb = prb;
        stim->n_sc = n_sc;
        stim->n_fft = n_fft;
        stim->off = off;
        stim->cp = cp;
        stim->coded_cap = coded_cap;
        stim->info_len = info_len;
        stim->enc_len = enc_len;
        stim->qm = qm;
        stim->n_cb = n_cb;
        stim->dmrs_sym[0] = dmrs_sym[0];
        stim->dmrs_sym[1] = dmrs_sym[1];
        stim->hpow = hpow;
        stim->rate = rate;
        for (sym = 0; sym < WL_PHY_MAX_SYM; sym++)
            for (i = 0; i < WL_PHY_MAX_SC; i++)
                stim->grid[sym][i] = p->grid[sym][i];
        for (k = 0; k < 2; k++)
            for (i = 0; i < WL_PHY_MAX_SC; i++) {
                stim->dmrs_re[k][i] = p->dmrs_re[k][i];
                stim->dmrs_im[k][i] = p->dmrs_im[k][i];
            }
        for (i = 0; i < WL_PHY_MAX_FFT; i++)
            stim->h_true[i] = p->h_true[i];
        for (i = 0; i < WL_PHY_MAX_INFO; i++)
            stim->info[i] = p->info[i];
        for (i = 0; i < WL_PHY_MAX_CODED; i++)
            stim->coded[i] = p->coded[i];
        for (i = 0; i < WL_PHY_SCR_WORDS; i++)
            stim->scr[i] = p->scr[i];
        for (i = 0; i < WL_MAX_CB; i++)
            stim->cb_meta[i] = p->cb_meta[i];
    }
    if (!do_rx) return 0;

rx_block:
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
    if (n_fft == 64) {
        /* ===================== 端到端定点 RX（Q12 整数数据链） =====================
         * RX FFT 输出已是 Q12（s_fxg_*）；DMRS LS/插值/平滑、sigma2 估计、
         * ZF 均衡、max-log LLR、EVM/硬判决全部整数，不再往返 double。
         * 边界：rx_only 从 p->grid 的量化 double 精确还原 Q12；统计量
         * （nmse/snr/evm）在末尾用 double 累加；p->h_ls/h_est 仍写 double
         * 供外部消费者（phy_ops 的 FIR 参考）。 */
        int ii, kk, sy2, sym2, nb2, nleft2, si2, nsym2;
        int bp = 0, lp = 0;
        int m2 = qm / 2, M2 = 1 << (qm / 2);
        int64_t s2sq, sigma2_q20, s2eff_q20, s2d_q20;
        int64_t evm_err2 = 0, evm_ref2 = 0;
        int cnt;

        if (rx_only) {
            for (sym2 = 0; sym2 < n_sym; sym2++)
                for (ii = 0; ii < n_sc; ii++) {
                    s_fxg_re[sym2][ii] = ph_fx_rd(p->grid[sym2][ii].re * 4096.0);
                    s_fxg_im[sym2][ii] = ph_fx_rd(p->grid[sym2][ii].im * 4096.0);
                }
        }

        /* 1) DMRS LS：偶数 SC 累加 grid * conj(X)，X = ±1/√2 ± j/√2 */
        for (ii = 0; ii < n_sc; ii += 2) { s_fxhe_re[ii] = 0; s_fxhe_im[ii] = 0; }
        for (kk = 0; kk < 2; kk++) {
            sy2 = dmrs_sym[kk];
            for (ii = 0; ii < n_sc; ii += 2) {
                int32_t xr = p->dmrs_re[kk][ii] >= 0.0 ? 2896 : -2896;
                int32_t xi = p->dmrs_im[kk][ii] >= 0.0 ? 2896 : -2896;
                int32_t gr = s_fxg_re[sy2][ii], gi = s_fxg_im[sy2][ii];
                s_fxhe_re[ii] += (int32_t)(((int64_t)gr * xr +
                                            (int64_t)gi * xi) >> 12);
                s_fxhe_im[ii] += (int32_t)(((int64_t)gi * xr -
                                            (int64_t)gr * xi) >> 12);
            }
        }
        for (ii = 0; ii < n_sc; ii += 2) { s_fxhe_re[ii] >>= 1; s_fxhe_im[ii] >>= 1; }

        /* 2) 奇数 SC 线性插值 */
        for (ii = 1; ii < n_sc; ii += 2) {
            int rr = (ii + 1 < n_sc) ? ii + 1 : ii - 1;
            s_fxhe_re[ii] = (s_fxhe_re[ii - 1] + s_fxhe_re[rr]) >> 1;
            s_fxhe_im[ii] = (s_fxhe_im[ii - 1] + s_fxhe_im[rr]) >> 1;
        }
        for (ii = 0; ii < n_sc; ii++) {
            s_fxhl_re[ii] = s_fxhe_re[ii];
            s_fxhl_im[ii] = s_fxhe_im[ii];
            p->h_ls[ii] = ph_mk((double)s_fxhl_re[ii] * (1.0 / 4096.0),
                                (double)s_fxhl_im[ii] * (1.0 / 4096.0));
        }
        /* 3) 可选一阶频域平滑 [1/4 1/2 1/4]（基于 h_ls） */
        if (c->ce_mode > 0) {
            for (ii = 0; ii < n_sc; ii++) {
                int32_t ar = s_fxhl_re[ii > 0 ? ii - 1 : 0];
                int32_t br = s_fxhl_re[ii];
                int32_t dr = s_fxhl_re[ii + 1 < n_sc ? ii + 1 : n_sc - 1];
                int32_t ai = s_fxhl_im[ii > 0 ? ii - 1 : 0];
                int32_t bi = s_fxhl_im[ii];
                int32_t di = s_fxhl_im[ii + 1 < n_sc ? ii + 1 : n_sc - 1];
                s_fxhe_re[ii] = (ar + 2 * br + dr) >> 2;
                s_fxhe_im[ii] = (ai + 2 * bi + di) >> 2;
            }
        }
        for (ii = 0; ii < n_sc; ii++)
            p->h_est[ii] = ph_mk((double)s_fxhe_re[ii] * (1.0 / 4096.0),
                                 (double)s_fxhe_im[ii] * (1.0 / 4096.0));

        /* 4) 噪声估计：h_ls 偶数 SC 二阶差分，sigma2 用 Q20 存 */
        s2sq = 0;
        cnt = 0;
        for (ii = 2; ii + 2 < n_sc; ii += 2) {
            int32_t dr = s_fxhl_re[ii] - ((s_fxhl_re[ii - 2] + s_fxhl_re[ii + 2]) >> 1);
            int32_t di = s_fxhl_im[ii] - ((s_fxhl_im[ii - 2] + s_fxhl_im[ii + 2]) >> 1);
            s2sq += (int64_t)dr * dr + (int64_t)di * di;
            cnt++;
        }
        sigma2_q20 = (cnt > 0) ? (s2sq * 2) / ((int64_t)cnt * 48) : 0;
        if (sigma2_q20 < 1) sigma2_q20 = 1;
        p->st.sigma2 = (double)sigma2_q20 * (1.0 / 1048576.0);

        /* 5) NMSE / SNR 统计（边界 double） */
        {
            double nm2 = 0.0;
            for (ii = 0; ii < n_sc; ii++) {
                double er = (double)s_fxhe_re[ii] * (1.0 / 4096.0) -
                            p->h_true[off + ii].re;
                double ei = (double)s_fxhe_im[ii] * (1.0 / 4096.0) -
                            p->h_true[off + ii].im;
                nm2 += er * er + ei * ei;
            }
            nm2 /= (hpow * (double)n_sc > 0.0 ? hpow * (double)n_sc : 1.0);
            p->st.nmse_acc += nm2;
            p->st.nmse_n++;
            p->st.snr_acc += 10.0 * wl_log10(hpow / p->st.sigma2);
            p->st.snr_n++;
        }
        PROF_MARK(4);
        WIN_T5_PRE();

        /* 6) sigma2_eff（与 double 路径同一合并公式，转 Q20） */
        {
            double int_factor = c->interference_ratio_lin;
            double s2eff_d;
            if (c->n_cells > 1) {
                double nb = (double)c->n_cells * c->neighbor_load_pct * 0.01 *
                            wl_pow10(-c->cell_isolation_db / 10.0);
                if (c->neighbor_load_var > 0.0) nb *= nb_load_factor;
                int_factor += nb;
            }
            s2eff_d = p->st.sigma2 *
                      (1.0 + int_factor * (c->irc_mode ? 0.5 : 1.0));
            s2eff_q20 = (int64_t)(s2eff_d * 1048576.0 + 0.5);
            if (s2eff_q20 < 1) s2eff_q20 = 1;
        }

        /* 7) 预计算每 SC 的 1/|h|^2 与 s2d：h_est / sigma2_eff 在整个 slot
         * 内不变，原来每个符号都重算 12 次 32-bit 除，纯属重复。 */
        RX5_T0(_t5pre);
        {
            int64_t s2sum_q20 = 0;
            for (ii = 0; ii < n_sc; ii++) {
                int32_t hr = s_fxhe_re[ii], hi = s_fxhe_im[ii];
                int64_t p2q24 = (int64_t)hr * hr + (int64_t)hi * hi;
                int64_t p2q12 = p2q24 >> 12;
                uint32_t invp = 0;
                if (p2q12 > 0 && p2q12 <= ((int64_t)1 << 30)) {
                    invp = ((uint32_t)1 << 30) / (uint32_t)p2q12;
                    s2sum_q20 += (s2eff_q20 * (int64_t)invp) >> 18;
                } else {
                    s2sum_q20 += (int64_t)1 << 40;
                }
                s_fx_invp[ii] = invp;
                s_fx_eqar[ii] = (int64_t)hr * (int64_t)invp;
                s_fx_eqai[ii] = (int64_t)hi * (int64_t)invp;
            }
            s2d_q20 = s2sum_q20 / n_sc;
            if (s2d_q20 < 1) s2d_q20 = 1;
        }
        RX5_ACC(_t5pre, 3);
        {
            const int32_t *ax = s_fx_axq[m2];
            int64_t invs = (s2d_q20 < ((int64_t)1 << 28))
                ? (int64_t)(((uint32_t)1 << 28) / (uint32_t)s2d_q20) : 1;
            int dm_cgra = 0;
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
            /* P3.1：64QAM 且 CGRA 开启（运行期开关 bit0=0）时 demap 下沉；
             * 1 PRB/14 符号 12 数据符号 × 12 SC = 144 SC = 9 批 × 16 tile
             * （数组容量 10 批 = 160 SC），超出容量退回 CPU。 */
            if (m2 == 3 && (g_wl_rt_cgra_off & 1u) == 0u) {
                int nt = 0, bpt = 0;
                for (sym2 = 0; sym2 < n_sym; sym2++) {
                    int is_dmrs = (sym2 == dmrs_sym[0] || sym2 == dmrs_sym[1]);
                    if (is_dmrs) continue;
                    nb2 = n_sc * qm;
                    nleft2 = coded_cap - bpt;
                    if (nb2 > nleft2) nb2 = nleft2;
                    if (nb2 <= 0) break;
                    nt += nb2 / qm;
                    bpt += nb2;
                }
                if (nt > 0 && nt <= 160) dm_cgra = 1;
            }
#endif
            if (dm_cgra) {
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
                /* ---- P3.1：64QAM demap 三组 tslice 核（16 SC/批）----
                 * 两遍循环：先全部符号 EQ（同时按 16-SC 批填充转置输入），
                 * 再 CGRA 批量 demap（核主序 g0→g1→g2），最后硬判/EVM 统计。
                 * LLR 数值与 fx_demap_axis3 + fx_llr_d2 逐位一致。 */
                int ntot = 0, nbatch, b, t, k2;
                int32_t i1 = (int32_t)(invs >> 14), i0 = (int32_t)(invs & 16383);
                RX5_T0(_t5eq);
                for (sym2 = 0; sym2 < n_sym; sym2++) {
                    int is_dmrs = (sym2 == dmrs_sym[0] || sym2 == dmrs_sym[1]);
                    if (is_dmrs) continue;
                    nb2 = n_sc * qm;
                    nleft2 = coded_cap - bp;
                    if (nb2 > nleft2) nb2 = nleft2;
                    if (nb2 <= 0) break;
                    nsym2 = nb2 / qm;
                    {
#define ZF_ONE(II) do { \
                        int32_t hr = s_fxhe_re[(II)], hi = s_fxhe_im[(II)]; \
                        int32_t yr = s_fxg_re[sym2][(II)], yi = s_fxg_im[sym2][(II)]; \
                        uint32_t invp = s_fx_invp[(II)]; \
                        int32_t eqr = 0, eqi = 0; \
                        if (invp != 0) { \
                            int64_t ar = s_fx_eqar[(II)], ai = s_fx_eqai[(II)]; \
                            int64_t nr = (int64_t)yr * ar + (int64_t)yi * ai; \
                            int64_t ni = (int64_t)yi * ar - (int64_t)yr * ai; \
                            eqr = (int32_t)(nr >> 30); \
                            eqi = (int32_t)(ni >> 30); \
                            if (eqr > 16384) eqr = 16384; \
                            if (eqr < -16384) eqr = -16384; \
                            if (eqi > 16384) eqi = 16384; \
                            if (eqi < -16384) eqi = -16384; \
                        } \
                        s_fxeq_re[(II)] = eqr; \
                        s_fxeq_im[(II)] = eqi; \
                        RX5_T0(_t5ev); \
                        if ((II) < nsym2) { \
                            int32_t tq; int kq, rr, ri, er, ei; \
                            tq = eqr * s_fx_nrmq[m2]; \
                            kq = (tq + (M2 << 24)) >> 25; \
                            if (kq < 0) kq = 0; \
                            if (kq >= M2) kq = M2 - 1; \
                            rr = ax[kq]; er = eqr - rr; \
                            tq = eqi * s_fx_nrmq[m2]; \
                            kq = (tq + (M2 << 24)) >> 25; \
                            if (kq < 0) kq = 0; \
                            if (kq >= M2) kq = M2 - 1; \
                            ri = ax[kq]; ei = eqi - ri; \
                            evm_err2 += (int64_t)er * er + (int64_t)ei * ei; \
                            evm_ref2 += (int64_t)rr * rr + (int64_t)ri * ri; \
                        } \
                        RX5_ACC(_t5ev, 6); \
                    } while (0)
                        /* P4.60：2-SC 展开（减循环分支/索引开销） */
                        ii = 0;
                        for (; ii + 1 < n_sc; ii += 2) { ZF_ONE(ii); ZF_ONE(ii + 1); }
                        for (; ii < n_sc; ii++) ZF_ONE(ii);
#undef ZF_ONE
                    }
                    RX5_T0(_t5pk);
                    for (si2 = 0; si2 < nsym2; si2++) {
                        int bb = ntot >> 4, tt = ntot & 15;
                        s_dm_in[bb][tt] = s_fxeq_re[si2];
                        s_dm_in[bb][16 + tt] = s_fxeq_im[si2];
                        s_dm_in[bb][32 + tt] = i1;
                        s_dm_in[bb][48 + tt] = i0;
                        ntot++;
                    }
                    RX5_ACC(_t5pk, 7);
                    lp += nb2;
                    bp += nb2;
                }
                RX5_ACC(_t5eq, 0);
                nbatch = (ntot + 15) >> 4;
                for (b = 0; b < nbatch; b++) {
                    int lo = b * 16;
                    for (t = 0; t < 16; t++)
                        if (lo + t >= ntot) {
                            s_dm_in[b][t] = 0;
                            s_dm_in[b][16 + t] = 0;
                        }
                }
                /* pass 2：CGRA 批量 demap（gather 4 lane → run → scatter 2 lane） */
                {
                    RX5_T0(_ts);
                    ph_dm_agu_setup();
                    cgracc_spad_invalidate();
                    RX5_ACC(_ts, 5);
                }
                RX5_T0(_t5dm);
                for (k2 = 0; k2 < 3; k2++) {
                    for (b = 0; b < nbatch; b++) {
                        ph_dm_agu_go(0, s_dm_in[b], 4u, 0u);
                        if (k2 == 0) wl_tslice_demap64_g0_spad();
                        else if (k2 == 1) wl_tslice_demap64_g1_spad();
                        else wl_tslice_demap64_g2_spad();
                        ph_dm_agu_go(1, s_dm_out[b], 2u, (uint32_t)(8 + 2 * k2));
                    }
                }
                RX5_ACC(_t5dm, 1);
                {
                    RX5_T0(_ts);
                    (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
                    s_fch_cfg_valid = 0;
                    s_fx_fft_agu_valid = 0;
                    RX5_ACC(_ts, 5);
                }
                /* pass 3：解包 + 6-bit 展开硬判（EVM 已在 pass1 完成）
                 * P4.55：全局 16-SC 分块，块内 6 行连续装载（每行 8×64-bit），
                 * 避免逐 SC 跨行散列读（s_dm_out[b3][k*16+tt]）。 */
                {
                    int ntot3 = ntot;
                    int nn, kk, tt;
                    RX5_T0(_t5up);
                    for (nn = 0; nn < ntot3; nn += 16) {
                        int cnt = ntot3 - nn;
                        int32_t v32[6][16];
                        int b3;
                        if (cnt > 16) cnt = 16;
                        b3 = nn >> 4;
                        for (kk = 0; kk < 6; kk++) {
                            const uint64_t *sr = (const uint64_t *)(const void *)&s_dm_out[b3][kk * 16];
                            uint64_t *dr = (uint64_t *)(void *)v32[kk];
                            dr[0] = sr[0]; dr[1] = sr[1]; dr[2] = sr[2]; dr[3] = sr[3];
                            dr[4] = sr[4]; dr[5] = sr[5]; dr[6] = sr[6]; dr[7] = sr[7];
                        }
                        for (tt = 0; tt < cnt; tt++) {
                            int16_t *o = &p->llr[(nn + tt) * qm];
                            const uint8_t *cp = &p->coded[(nn + tt) * qm];
                            int h;
                            o[0] = (int16_t)v32[0][tt];
                            o[1] = (int16_t)v32[2][tt];
                            o[2] = (int16_t)v32[4][tt];
                            o[3] = (int16_t)v32[1][tt];
                            o[4] = (int16_t)v32[3][tt];
                            o[5] = (int16_t)v32[5][tt];
                            h = o[0] < 0 ? 1 : 0; if (h != (cp[0] & 1)) raw_err++; raw_bits++;
                            h = o[1] < 0 ? 1 : 0; if (h != (cp[1] & 1)) raw_err++; raw_bits++;
                            h = o[2] < 0 ? 1 : 0; if (h != (cp[2] & 1)) raw_err++; raw_bits++;
                            h = o[3] < 0 ? 1 : 0; if (h != (cp[3] & 1)) raw_err++; raw_bits++;
                            h = o[4] < 0 ? 1 : 0; if (h != (cp[4] & 1)) raw_err++; raw_bits++;
                            h = o[5] < 0 ? 1 : 0; if (h != (cp[5] & 1)) raw_err++; raw_bits++;
                        }
                    }
                    RX5_ACC(_t5up, 4);
                    ntot = ntot3;
                    lp = ntot3 * qm;
                    bp = ntot3 * qm;
                    PROF_MARK(5);   /* 保持 [5]/[6] 阶段计时归属 */
                }
#endif
            } else {
            /* 8) 逐符号：ZF 均衡（y*conj(h)/|h|^2）+ max-log 解调 + 统计 */
            for (sym2 = 0; sym2 < n_sym; sym2++) {
                int is_dmrs = (sym2 == dmrs_sym[0] || sym2 == dmrs_sym[1]);
                if (is_dmrs) continue;
                nb2 = n_sc * qm;
                nleft2 = coded_cap - bp;
                if (nb2 > nleft2) nb2 = nleft2;
                if (nb2 <= 0) break;
                nsym2 = nb2 / qm;

                RX5_T0(_t5eq);
                for (ii = 0; ii < n_sc; ii++) {
                    int32_t hr = s_fxhe_re[ii], hi = s_fxhe_im[ii];
                    int32_t yr = s_fxg_re[sym2][ii], yi = s_fxg_im[sym2][ii];
                    uint32_t invp = s_fx_invp[ii];
                    int32_t eqr = 0, eqi = 0;
                    if (invp != 0) {
                        int64_t nr = (int64_t)yr * hr + (int64_t)yi * hi;
                        int64_t ni = (int64_t)yi * hr - (int64_t)yr * hi;
                        eqr = (int32_t)((nr * (int64_t)invp) >> 30);
                        eqi = (int32_t)((ni * (int64_t)invp) >> 30);
                        if (eqr > 16384) eqr = 16384;
                        if (eqr < -16384) eqr = -16384;
                        if (eqi > 16384) eqi = 16384;
                        if (eqi < -16384) eqi = -16384;
                    }
                    s_fxeq_re[ii] = eqr;
                    s_fxeq_im[ii] = eqi;
                }
                RX5_ACC(_t5eq, 0);

                /* max-log：逐轴逐 bit 求两类最近星座点平方距离差 */
                RX5_T0(_t5dm);
                {
                    if (m2 == 3) {
                        for (si2 = 0; si2 < nsym2; si2++) {
                            int16_t *out = &p->llr[lp + si2 * qm];
                            fx_demap_axis3(s_fxeq_re[si2], ax, out, invs);
                            fx_demap_axis3(s_fxeq_im[si2], ax, out + 3, invs);
                        }
                    } else if (m2 == 2) {
                        for (si2 = 0; si2 < nsym2; si2++) {
                            int16_t *out = &p->llr[lp + si2 * qm];
                            fx_demap_axis2(s_fxeq_re[si2], ax, out, invs);
                            fx_demap_axis2(s_fxeq_im[si2], ax, out + 2, invs);
                        }
                    } else if (m2 == 1) {
                        for (si2 = 0; si2 < nsym2; si2++) {
                            int16_t *out = &p->llr[lp + si2 * qm];
                            fx_demap_axis1(s_fxeq_re[si2], ax, out, invs);
                            fx_demap_axis1(s_fxeq_im[si2], ax, out + 1, invs);
                        }
                    } else {
                        /* 256QAM（m=4）：通用循环（不在常规门禁工作点内） */
                        for (si2 = 0; si2 < nsym2; si2++) {
                            int axis, j, lv;
                            int32_t yv[2];
                            int16_t *out = &p->llr[lp + si2 * qm];
                            yv[0] = s_fxeq_re[si2];
                            yv[1] = s_fxeq_im[si2];
                            for (axis = 0; axis < 2; axis++) {
                                int32_t y = yv[axis];
                                int32_t d2v[16];
                                for (lv = 0; lv < M2; lv++)
                                    d2v[lv] = fx_d2(y, ax[lv]);
                                for (j = 0; j < m2; j++) {
                                    int32_t best0 = 0x7fffffff, best1 = 0x7fffffff;
                                    uint32_t mask = s_fx_bmask[m2][j];
                                    for (lv = 0; lv < M2; lv++) {
                                        int32_t v = d2v[lv];
                                        if ((mask >> lv) & 1u) {
                                            if (v < best1) best1 = v;
                                        } else {
                                            if (v < best0) best0 = v;
                                        }
                                    }
                                    out[axis * m2 + j] =
                                        fx_llr_d2(best0, best1, invs);
                                }
                            }
                        }
                    }
                }
                RX5_ACC(_t5dm, 1);

                /* 硬判决统计 */
                RX5_T0(_t5st);
                for (si2 = 0; si2 < nb2; si2++) {
                    int hard = p->llr[lp + si2] < 0 ? 1 : 0;
                    if (hard != (p->coded[bp + si2] & 1)) raw_err++;
                    raw_bits++;
                }
                /* EVM：slice 到最近星座点（Q12），误差/参考功率 Q24 累计 */
                for (si2 = 0; si2 < nsym2; si2++) {
                    int kq, er, ei, rr, ri;
                    int64_t t;
                    t = (int64_t)s_fxeq_re[si2] * s_fx_nrmq[m2];
                    kq = (int)((t + ((int64_t)M2 << 24)) >> 25);
                    if (kq < 0) kq = 0;
                    if (kq >= M2) kq = M2 - 1;
                    rr = s_fx_axq[m2][kq];
                    er = (int)s_fxeq_re[si2] - rr;
                    t = (int64_t)s_fxeq_im[si2] * s_fx_nrmq[m2];
                    kq = (int)((t + ((int64_t)M2 << 24)) >> 25);
                    if (kq < 0) kq = 0;
                    if (kq >= M2) kq = M2 - 1;
                    ri = s_fx_axq[m2][kq];
                    ei = (int)s_fxeq_im[si2] - ri;
                    evm_err2 += (int64_t)er * er + (int64_t)ei * ei;
                    evm_ref2 += (int64_t)rr * rr + (int64_t)ri * ri;
                }
                RX5_ACC(_t5st, 2);
                lp += nb2;
                bp += nb2;
                PROF_MARK(5);
            }
            } /* else: CPU demap */
        } /* precomputed ax/invs block */
        llr_pos = lp;
        if (evm_ref2 > 0) {
            p->st.evm_acc += ph_sqrt_fast((double)evm_err2 / (double)evm_ref2);
            p->st.evm_n++;
        }
        WIN_T5_ADD();
        goto fx_rx_done;
    }
#endif
    /* ---- 收端：DMRS 最小二乘 + 频域插值 ---- */
    {
        int have = 0;

        for (i = 0; i < n_sc; i++) s_hacc[i] = ph_mk(0.0, 0.0);

        for (k = 0; k < 2; k++) {
            int sy = dmrs_sym[k];
            for (i = 0; i < n_sc; i++) {
                if ((i & 1) == 0) {
                    double re = p->dmrs_re[k][i];   /* TX 已生成的同一序列 */
                    double im = p->dmrs_im[k][i];
                    /* DMRS 是单位功率 QPSK，|X|^2 = 1，LS 直接 Y*conj(X) */
                    s_hacc[i] = ph_add(s_hacc[i], ph_mul(p->grid[sy][i],
                                        ph_mk(re * 0.70710678118654752,
                                              -im * 0.70710678118654752)));
                }
            }
            have++;
        }
        if (have > 1)
            for (i = 0; i < n_sc; i += 2) s_hacc[i] = ph_scale(s_hacc[i], 1.0 / (double)have);

        for (i = 0; i < n_sc; i++) p->h_ls[i] = s_hacc[i];
        for (i = 1; i < n_sc; i += 2) {
            wl_ph_c a = p->h_ls[i - 1];
            wl_ph_c bb = (i + 1 < n_sc) ? p->h_ls[i + 1] : p->h_ls[i - 1];
            p->h_ls[i] = ph_scale(ph_add(a, bb), 0.5);
        }
        for (i = 0; i < n_sc; i++) p->h_est[i] = p->h_ls[i];

        if (c->ce_mode > 0) {
            /* 一阶频域平滑：信道在相邻 3 个子载波上近似线性，
             * 3 抽头 [1/4 1/2 1/4] 把估计噪声方差压到 3/8，偏差很小。 */
            for (i = 0; i < n_sc; i++) {
                wl_ph_c a = p->h_est[i > 0 ? i - 1 : 0];
                wl_ph_c b = p->h_est[i];
                wl_ph_c d = p->h_est[i + 1 < n_sc ? i + 1 : n_sc - 1];
                s_smooth[i].re = 0.25 * a.re + 0.5 * b.re + 0.25 * d.re;
                s_smooth[i].im = 0.25 * a.im + 0.5 * b.im + 0.25 * d.im;
            }
            for (i = 0; i < n_sc; i++) p->h_est[i] = s_smooth[i];
        }

        /* 噪声估计：DMRS 处二阶差分 */
        {
            double s2 = 0.0;
            int cnt = 0;
            for (i = 2; i + 2 < n_sc; i += 2) {
                wl_ph_c d = ph_add(p->h_ls[i],
                                   ph_scale(ph_add(p->h_ls[i - 2], p->h_ls[i + 2]), -0.5));
                s2 += ph_abs2(d);
                cnt++;
            }
            if (cnt > 0) s2 /= (double)cnt;
            p->st.sigma2 = s2 * 0.6666666666666666;
            if (p->st.sigma2 < 1e-9) p->st.sigma2 = 1e-9;
        }

        nmse = 0.0;
        for (i = 0; i < n_sc; i++) {
            wl_ph_c e = ph_add(p->h_est[i], ph_scale(p->h_true[off + i], -1.0));
            nmse += ph_abs2(e);
        }
        nmse /= (hpow * (double)n_sc > 0.0 ? hpow * (double)n_sc : 1.0);
        p->st.nmse_acc += nmse;
        p->st.nmse_n++;
        p->st.snr_acc += 10.0 * wl_log10(hpow / p->st.sigma2);
        p->st.snr_n++;
    }
    PROF_MARK(4);

    /* ---- 均衡 + 解调 ---- */
    /* 有效噪声：A3 固定干扰比 + B2 邻区驱动干扰合并；IRC 近似抑制一半。
     * 只影响均衡/去偏/解调的噪声；st.sigma2 保留纯噪声估计供记录。 */
    {
        double int_factor = c->interference_ratio_lin;
        if (c->n_cells > 1) {
            double nb = (double)c->n_cells * c->neighbor_load_pct * 0.01 *
                        wl_pow10(-c->cell_isolation_db / 10.0);
            if (c->neighbor_load_var > 0.0) nb *= nb_load_factor;
            int_factor += nb;
        }
        sigma2_eff = p->st.sigma2 *
                     (1.0 + int_factor * (c->irc_mode ? 0.5 : 1.0));
    }
    bitpos = 0;
    llr_pos = 0;
    for (sym = 0; sym < n_sym; sym++) {
        int is_dmrs = (sym == dmrs_sym[0] || sym == dmrs_sym[1]);
        double s2sum = 0.0;
        int nb, nleft, si;

        if (is_dmrs) continue;
        nb = n_sc * qm;
        nleft = coded_cap - bitpos;
        if (nb > nleft) nb = nleft;
        if (nb <= 0) break;

        #if WL_CGRA_LEAF
        /* 块核算 y*conj(h)/(|h|^2+sigma2)，去偏因子仍在浮点侧补上，
         * 与原参考路径口径一致，差异只剩 double 舍入。 */
        ph_cgra_mmse_eq(p->eq, p->grid[sym], p->h_est, n_sc, sigma2_eff);
        for (i = 0; i < n_sc; i++) {
            double p2 = ph_abs2(p->h_est[i]);
            double mu = p2 / (p2 + sigma2_eff);
            if (mu > 1e-6) p->eq[i] = ph_scale(p->eq[i], 1.0 / mu);
            s2sum += sigma2_eff / (p2 > 1e-9 ? p2 : 1e-9);
        }
#else
        for (i = 0; i < n_sc; i++) {
            wl_ph_c hh = p->h_est[i];
            double p2 = ph_abs2(hh);
            double mu = p2 / (p2 + sigma2_eff);
            wl_ph_c w = ph_scale(ph_conj(hh), 1.0 / (p2 + sigma2_eff));
            p->eq[i] = ph_mul(w, p->grid[sym][i]);
            if (mu > 1e-6) p->eq[i] = ph_scale(p->eq[i], 1.0 / mu);
            /* 去偏后每 RE 的剩余噪声 = sigma2/|H|^2，等效 SNR = |H|^2/sigma2 */
            s2sum += sigma2_eff / (p2 > 1e-9 ? p2 : 1e-9);
        }
#endif

        wl_phy_demap(p->eq, nb / qm, qm, s2sum / (double)n_sc, &p->llr[llr_pos]);
        PROF_MARK(5);

        for (si = 0; si < nb; si++) {
            int hard = p->llr[llr_pos + si] < 0 ? 1 : 0;
            if (hard != (p->coded[bitpos + si] & 1)) raw_err++;
            raw_bits++;
        }
        for (si = 0; si < nb / qm; si++) {
            wl_ph_c ref = p->eq[si];
            wl_phy_slice(&ref, qm);
            evm_err += ph_abs2(ph_add(p->eq[si], ph_scale(ref, -1.0)));
            evm_ref += ph_abs2(ref);
        }

        llr_pos += nb;
        bitpos += nb;
    }

    /* ---- 解扰：读回 TX 缓存的同一加扰比特（算子实现，语义等价） ---- */
#if defined(WL_CGRA_TILED) && defined(WL_PHY_FX_FFT)
fx_rx_done: ;
#endif
    WIN_T6_PRE();
    RX6_T0(_t6scr);
    wl_scr_llr_mask_packed_blk(p->llr, p->scr, llr_pos);
    RX6_ACC(_t6scr, 0);

    /* ---- 解速率匹配 + LDPC 译码：逐 CB 合并到该码块的 LLR 向量 ---- */
    #if defined(WL_LDPC_CGRA_PAIR)
    {
        int cb2 = 0;
        for (; cb2 + 1 < n_cb; cb2 += 2) {
            wl_cb_meta *m0 = &p->cb_meta[cb2], *m1 = &p->cb_meta[cb2 + 1];
            ph_cb_rx_pair(p, c, m0, m1, p->rx_info + m0->start, p->rx_info + m1->start);
        }
        if (cb2 < n_cb) {
            wl_cb_meta *m = &p->cb_meta[cb2];
            ph_cb_rx(p, c, m, p->rx_info + m->start);
        }
    }
#else
    for (cb = 0; cb < n_cb; cb++) {
        wl_cb_meta *m = &p->cb_meta[cb];
        ph_cb_rx(p, c, m, p->rx_info + m->start);
    }
#endif
    WIN_T6_ADD();
    PROF_MARK(6);

    for (i = 0; i < info_len; i++)
        if ((p->rx_info[i] & 1) != (p->info[i] & 1)) dec_err++;
    p->st.dec_err += dec_err;
    p->st.dec_bits += info_len;
    p->st.raw_err += raw_err;
    p->st.raw_bits += raw_bits;
    if (evm_ref > 1e-12) {
        p->st.evm_acc += ph_sqrt_fast(evm_err / evm_ref);
        p->st.evm_n++;
    }

    /* ---- TB 级 CRC24A：只有全部 CB 的 CRC24B 与 TB CRC 同时通过才 ACK ---- */
    crc_rx = ph_crc24(p->rx_info, info_len - 24);
    {
        uint32_t rx = 0;
        for (i = 0; i < 24; i++) rx = (rx << 1) | (p->rx_info[info_len - 24 + i] & 1);
        ok = (rx == crc_rx);
    }
    PROF_MARK(7);

    p->st.rate_acc += rate;
    p->st.rate_n++;
    p->st.prb_sum += prb;
    if (ok) {
        p->st.tb_ok++;
        p->st.bits_ok += (uint64_t)(info_len - 24);
    } else {
        p->st.tb_fail++;
    }
    PROF_MARK(10);   /* CRC 校验 + 统计累加 */
    return ok;
}

/* 旧接口：TX + 信道 + RX，行为与原 wl_phy_link 完全一致。 */
/* 双符号 FFT 路径的发送网格填充：与原 wl_phy_link 内联代码逐句等价。 */
static void ph_fill_tx_buffer(wl_phy_ctx *p, int sym, int n_sc, int qm,
                              int *bitpos, int coded_cap, int off,
                              const int *dmrs_sym, uint32_t seed, wl_ph_c *tx)
{
    int i, is_dmrs = (sym == dmrs_sym[0] || sym == dmrs_sym[1]);

    /* P4.56：整行都会被填满时（DMRS 或本符号数据未被 coded_cap 截断）
     * 跳过 12×16B 的预清零；只有截断/空符号才需要。 */
    {
        int full = is_dmrs;
        if (!is_dmrs) {
            int nb0 = n_sc * qm;
            if (*bitpos + nb0 > coded_cap) nb0 = coded_cap - *bitpos;
            full = (nb0 == n_sc * qm);
        }
        if (!full)
            for (i = 0; i < n_sc; i++) s_grid_row[i] = ph_mk(0.0, 0.0);
    }
    if (is_dmrs) {
        int dk = (sym == dmrs_sym[0]) ? 0 : 1;
        ph_gold gold;
        ph_gold_init(&gold, (uint32_t)(seed + (uint32_t)sym * 7919u));
        for (i = 0; i < n_sc; i += 2) {
            double re = 1.0 - 2.0 * (double)ph_gold_next(&gold);
            double im = 1.0 - 2.0 * (double)ph_gold_next(&gold);
            p->dmrs_re[dk][i] = re;
            p->dmrs_im[dk][i] = im;
            s_grid_row[i] = ph_mk(re * 0.70710678118654752,
                                  im * 0.70710678118654752);
        }
    } else {
        int nb = n_sc * qm;
        if (*bitpos + nb > coded_cap) nb = coded_cap - *bitpos;
        if (nb > 0) {
            int ns;
            wl_phy_map(&p->coded[*bitpos], nb, qm, s_map_tmp);
            ns = nb / qm;
            for (i = 0; i < ns && i < n_sc; i++) s_grid_row[i] = s_map_tmp[i];
        }
        *bitpos += n_sc * qm;
    }
    /* P4.45：窗口外保持 0 由入口一次清零保证（原每符号全清 64 点，14 次）。 */
    for (i = 0; i < n_sc; i++) tx[off + i] = s_grid_row[i];
}

int wl_phy_link(wl_phy_ctx *p, const wl_phy_cfg *c, double snr_db,
                int qm, double rate, uint64_t seed)
{
    return phy_run(p, c, snr_db, qm, rate, seed, NULL, 0, 1);
}

/* 计时区外：TX + 信道 + AWGN，填充静态 stimulus。 */
int wl_phy_prepare(wl_phy_ctx *p, const wl_phy_cfg *c, double snr_db,
                   int qm, double rate, uint64_t seed, wl_stim *stim)
{
    return phy_run(p, c, snr_db, qm, rate, seed, stim, 0, 0);
}

/* 只跑 RX：从 stim 的频域 grid 开始，CE/均衡/LLR/LDPC/CRC。 */
int wl_phy_rx(wl_phy_ctx *p, const wl_phy_cfg *c, const wl_stim *stim)
{
    return phy_run(p, c, 0.0, 0, 0.0, 0, (wl_stim *)stim, 1, 1);
}
