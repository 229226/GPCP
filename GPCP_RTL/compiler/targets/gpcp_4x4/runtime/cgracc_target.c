/* GPCP 4x4 的 cgracc 主机 HAL 实现。
 *
 * 编译器只生成三个 HAL 调用，本文件把它们映射到 GPCP 的裸机驱动：
 *   upload   -> 小传输走 spad 的 host 窗口；大传输走 rt_dma_run
 *   run      -> 同一段微码不重装 IMEM + rt_array_run
 *   download -> 小传输走 spad 的 host 窗口；大传输走 rt_dma_run + D$ 失效
 *
 * 两条路径的分界由 CGRACC_MMIO_UP_WORDS / CGRACC_MMIO_DOWN_WORDS 决定
 * （默认 16 / 128 字）：上传小前缀用 MMIO 写，下载小输出用 MMIO 读。
 *
 * 为什么小传输不走 DMA：
 *   - 一次 DMA 至少几十拍的配置/等待，而 2 字的标量返回值不值得；
 *   - 复制引擎是直接写 RAM，**不会**让 CVA6 的 D$ 失效。大传输下载后必须
 *     rt_dcache_flush()（整片 32 KiB，约 4k 拍）；小传输走 MMIO 读窗口可以
 *     完全避开这次失效，否则常量常驻省下来的搬运又会被 flush 吃掉。
 *   - upload 从 CPU RAM 读：D$ 是写穿（WT），CPU 写会同时落到 RAM，不需要
 *     额外维护；所以大传输上传仍可用 DMA。
 *
 * spad 的 host 窗口：0xA000 + word*4，逻辑地址与微码 ld/st 的 imm 一致
 * （RTL 里按同一个 spad_swz 映射到物理 bank）。
 *
 * 编译时需要：
 *   - 本目录之外生成的 cgracc_target.h（cgracc --emit-host 的产物）；
 *   - GPCP_RTL/sw/include 在头文件搜索路径里。
 */
#include "cgracc_target.h"

#include "gpcp_cgra.h"
#include "gpcp_cgra_rt.h"

#ifndef CGRACC_MMIO_UP_WORDS
#define CGRACC_MMIO_UP_WORDS 16u      /* 小输入前缀：MMIO 写比 DMA 配置便宜 */
#endif
#ifndef CGRACC_MMIO_DOWN_WORDS
#define CGRACC_MMIO_DOWN_WORDS 128u   /* 小输出：MMIO 读避开整片 D$ 失效 */
#endif

static inline uint32_t spad_mmio_off(uint32_t word)
{
    return GPCP_CGRA_SPAD_BASE + word * 4u;
}

/* 已装入 IMEM 的微码（run 的缓存）；prog 指向只读数组时可直接复用 */
static const uint64_t *g_loaded_prog;
static uint32_t g_loaded_words;

/* 硬件循环寄存器与"循环体拍数 → RTL 总拍数"的换算。
 * 定义在文件后部（与 2D/异步 HAL 放在一起便于阅读），这里先声明：
 * 三个 run 入口（run_row / run_row_bank / run_row_page_bank_async）都要用它。
 * 语义细节见后部 rtl_total_cycles 的注释——VP 与 RTL 对 `cycles` 的解释不同，
 * 不换算会静默少跑循环。 */
static uint32_t g_loop_ctrl;

/* 排障用：记录最近一次 HAL 调用（序号）与其返回码，供 bench 读回定位
 * "到底是哪一次调用失败了"。不影响功能，两个 32 位静态变量。 */
uint32_t cgracc_hal_last_call;
uint32_t cgracc_hal_last_rc;
static uint32_t g_call_seq;
#define HAL_TRACE(rc) do { cgracc_hal_last_call = ++g_call_seq; \
                           cgracc_hal_last_rc = (uint32_t)(rc); } while (0)
static uint32_t rtl_total_cycles(uint32_t body_cycles, uint32_t loop_ctrl);

/* IMEM 每槽 64-bit（低 40 位是指令）：DMA 以 8B/beat 读 RAM，DMA_DST/DMA_LEN
 * 均按槽计，等价于主机字节地址 >>3。 */
static int imem_load_words(uintptr_t base, const uint64_t *prog, uint32_t words)
{
    uint32_t off = 0;

    if (!prog || words == 0u || words > GPCP_CGRA_IMEM_WORDS)
        return -1;
    while (off < words) {
        uint32_t n = words - off;
        uint32_t guard = 0;
        if (n > 1024u)
            n = 1024u;
        while (gpcp_cgra_read(base, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_BUSY)
            if (++guard > 100000u)
                return -2;
        gpcp_cgra_write(base, GPCP_CGRA_DMA_SRC,
                        (uint32_t)(uintptr_t)(prog + off));
        gpcp_cgra_write(base, GPCP_CGRA_DMA_DST, off);
        gpcp_cgra_write(base, GPCP_CGRA_DMA_LEN, n);
        gpcp_cgra_write(base, GPCP_CGRA_DMA_STRIDE, 0);
        gpcp_cgra_write(base, GPCP_CGRA_DMA_ROW, 0);
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        gpcp_cgra_write(base, GPCP_CGRA_DMA_CTRL,
                        GPCP_CGRA_DMA_START | GPCP_CGRA_DMA_TGT_IMEM);
        guard = 0;
        while (!(gpcp_cgra_read(base, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_DONE))
            if (++guard > 100000u)
                return -3;
        gpcp_cgra_write(base, GPCP_CGRA_DMA_CTRL, GPCP_CGRA_DMA_CLRDONE);
        off += n;
    }
    return 0;
}

int cgracc_target_upload(uintptr_t base, uint32_t spad_word,
                         const uint32_t *src, uint32_t words)
{
    uint32_t i;

    if (words <= CGRACC_MMIO_UP_WORDS) {
        for (i = 0; i < words; i++)
            gpcp_cgra_write(base, spad_mmio_off(spad_word + i), src[i]);
        /* 写端口是 AXI-Lite：排队完成后再启动阵列，避免阵列读到旧值 */
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        return 0;
    }
    return rt_dma_run(base, (uintptr_t)src, spad_word, words, 0u, 0u, 0u, 0u);
}

int cgracc_target_run(uintptr_t base, const uint64_t *prog,
                      uint32_t prog_words, uint32_t cycles)
{
    /* IMEM 里已经是同一段程序就不重装：单段内核（如 wl_exp）被反复调用时，
     * 每次重装 5200 字的开销比 325 拍的计算还大。
     *
     * 前提：prog 指向只读的微码数组（kernels.h 里的 static const），且除本
     * HAL 外没有别人写 IMEM。主机若直接改过 IMEM，调用
     * cgracc_target_forget_prog() 让缓存失效。 */
    if (prog != g_loaded_prog || prog_words != g_loaded_words) {
        if (imem_load_words(base, prog, prog_words))
            return -1;
        g_loaded_prog = prog;
        g_loaded_words = prog_words;
    }
    return rt_array_run(base, 0u, cycles);
}

/* 把整个内核镜像装入 IMEM（一次），之后各段用 cgracc_target_run_row 从
 * 自己的行开始跑，不再重装。row 单位是 IMEM 行（= 64-bit 槽数 / PE 数）。 */
int cgracc_target_load_image(uintptr_t base, const uint64_t *prog, uint32_t words)
{
    if (imem_load_words(base, prog, words))
        return -1;
    /* 已装的不再是单段指针，让 run 的缓存失效以免误命中 */
    g_loaded_prog = 0;
    g_loaded_words = 0;
    return 0;
}

/* 把一段微码装到 IMEM 的指定 word 偏移处。
 *
 * 为什么不直接用 gpcp_cgra_imem_load（它固定从 word 0 装）：实测一次装
 * 2800 字（3 块 DMA）会让第三块的内容错位，而按段分别装（每段 ≤2 块、
 * 各段从自己的 word 偏移开始）结果正确。所以多段内核一律逐段装。
 * word_offset 单位是 64-bit 槽（8B），行号 = word_offset / PE 数。 */
static uint32_t g_imem_bank_sel;      /* 上次写进 REG_IMEM_BANK 的 bank */

static inline void imem_bank_select(uintptr_t base, uint32_t bank)
{
    if (bank == g_imem_bank_sel)
        return;
    g_imem_bank_sel = bank;
    gpcp_cgra_write(base, GPCP_CGRA_IMEM_BANK, bank & 1u);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
}

int cgracc_target_load_segment_bank(uintptr_t base, const uint64_t *seg,
                                    uint32_t words, uint32_t word_offset,
                                    uint32_t bank)
{
    uint32_t off = 0;
    imem_bank_select(base, bank & 1u);
    while (off < words) {
        uint32_t n = words - off;
        uint32_t guard = 0;
        if (n > 1024u) n = 1024u;
        while (gpcp_cgra_read(base, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_BUSY)
            if (++guard > 100000u) { HAL_TRACE(2002); return -2; }
        gpcp_cgra_write(base, GPCP_CGRA_DMA_SRC,
                        (uint32_t)(uintptr_t)(seg + off));
        gpcp_cgra_write(base, GPCP_CGRA_DMA_DST, word_offset + off);
        gpcp_cgra_write(base, GPCP_CGRA_DMA_LEN, n);
        gpcp_cgra_write(base, GPCP_CGRA_DMA_STRIDE, 0);
        gpcp_cgra_write(base, GPCP_CGRA_DMA_ROW, 0);
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        gpcp_cgra_write(base, GPCP_CGRA_DMA_CTRL,
                        GPCP_CGRA_DMA_START | GPCP_CGRA_DMA_TGT_IMEM);
        guard = 0;
        while (!(gpcp_cgra_read(base, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_DONE))
            if (++guard > 100000u) { HAL_TRACE(2003); return -3; }
        gpcp_cgra_write(base, GPCP_CGRA_DMA_CTRL, GPCP_CGRA_DMA_CLRDONE);
        off += n;
    }
    HAL_TRACE(0);
    return 0;
}

int cgracc_target_load_segment(uintptr_t base, const uint64_t *seg,
                               uint32_t words, uint32_t word_offset)
{
    return cgracc_target_load_segment_bank(base, seg, words, word_offset, 0u);
}

/* 从 IMEM 的 row 行开始跑一段（镜像已装好）。
 *
 * bank 必须显式写 0：另一路内核（例如 bank1 常驻的 Viterbi）可能刚把
 * REG_IMEM_RUN_BANK 设成 1；如果这里沿用寄存器旧值，默认生成的桩会从
 * bank1 取指，表现为"调用序列没变但结果全错"。每次 run 多一次 MMIO 写
 * （约 4 拍），相对于 187 拍/run 可忽略。 */
int cgracc_target_run_row(uintptr_t base, uint32_t row, uint32_t cycles)
{
    gpcp_cgra_array_start_at_bank(base, 0u, rtl_total_cycles(cycles, g_loop_ctrl),
                                  row, 0u);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    return rt_wait_array(base);
}

/* 双 bank 常驻：从指定 bank 的 row 行取指跑一段。
 * 不去缓存 bank 选择——两路内核交替运行时，本地缓存无法感知对方改过寄存器。 */
int cgracc_target_run_row_bank(uintptr_t base, uint32_t row, uint32_t cycles,
                               uint32_t bank)
{
    gpcp_cgra_array_start_at_bank(base, 0u, rtl_total_cycles(cycles, g_loop_ctrl),
                                  row, bank & 1u);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    return rt_wait_array(base);
}

void cgracc_target_forget_prog(void)
{
    g_loaded_prog = 0;
    g_loaded_words = 0;
}

int cgracc_target_download(uintptr_t base, uint32_t spad_word,
                           uint32_t *dst, uint32_t words)
{
    uint32_t i;
    int rc;

    if (words <= CGRACC_MMIO_DOWN_WORDS) {
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        for (i = 0; i < words; i++)
            dst[i] = gpcp_cgra_read(base, spad_mmio_off(spad_word + i));
        return 0;
    }

    rc = rt_dma_run(base, (uintptr_t)dst, spad_word, words, 0u, 1u, 0u, 0u);
    if (rc == 0)
        rt_dcache_flush();       /* 引擎直接写 RAM：CPU 读前必须失效 D$ */
    return rc;
}

/* ===========================================================================
 * 2D / 异步 / 视图 HAL（LDPC 层核下沉所需）
 * 为什么需要这一组：42 层 LDPC compact 的桩形状与 CRC 完全不同——它的输入
 * 是 `int *p0` 指向的一整块（576..1920 字），按 (row_words=80, n_rows, stride=96)
 * 的**带内部 padding 的 2D 视图**搬进 spad；常驻常量区落在 1920 起；输出再
 * 2D 搬回。VP 侧这套接口早已存在（upload_2d / set_view / *_async），RTL 侧此前
 * 只实现了同步标量版，所以 LDPC 层在 SoC 上根本没有可用的 HAL——这是"VP 能沉
 * 47 核、SoC 只沉 5 核"的直接原因，不是编译器或微码的问题。
 *
 * 三个关键实现决定（都不是自由选择，由现有 RTL 语义逼出来）：
 *
 * 1. **2D 直接用 DMA 的 STRIDE/ROW 寄存器**，不做"逐行多次线性搬运"。
 *    RTL 的 `dma_next()` 已经实现了行内 +1、行末跳 `stride-row+1` 的走位，
 *    且 `dma_run_len` 按**有效字数**（row_words*n_rows）计而不是按 stride 计，
 *    所以 padding 字不会被搬、也不会被覆盖。逐行搬运会把 n_rows 次 DMA
 *    配置/等待串起来（LDPC 一层 10~24 行），白白多出十几倍固定开销。
 *
 * 2. **async = 只 begin 不 wait**，收敛交给 `*_wait`。这不是"假异步"：
 *    RTL 的 `rt_dma_begin` 已经确认 start 生效（BUSY 置位或 done 被清），
 *    返回后拷贝引擎在后台跑，CPU 可以继续做下一批 staging。
 *
 * 3. **set_view 用页号而不是地址加偏移**。VP 的 view 是 spad 逻辑地址 +view*2048
 *    （双视图组各 2048 字）；RTL 的 spad 只有 64 bank × 32 = 2048 字、分 2 页
 *    （每页 1024 字），页由 BUF_PAGE/DMA_PAGE 寄存器选、且**页号已经在逻辑
 *    地址的 bit10 里**。所以 RTL 侧不能照抄"+2048"，否则必然越界——见
 *    `g_hal_view` 的注释与 `CGRACC_SPAD_PAGE_WORDS`。
 * =========================================================================== */

/* RTL spad：64 bank × 32 word = **2048 字物理**，分成 2 页、每页 1024 字。
 *
 * 关键事实（决定了"要不要扩 spad"）：**PE 侧本来就是 11 位地址**——
 * `pe_raddr[10:0]`，bit10 选页（`pe_rd_pg[p] = pe_raddr[p][10]`），
 * 物理 bank = `{page, spad_swz(lb, lw)}`（cgra_array.sv:752）。所以微码在同一
 * 个 run 里能自然访问 0..2047 的全部 2048 字，跨页是透明的。
 *
 * 真正的限制只在**拷贝引擎**：它的 spad 目标地址 `dma_cur[9:0]` 只有 10 位
 * （页相对），页由 `DMA_PAGE` 寄存器选。也就是说一次 DMA 只能落在一页内，
 * 但**可以分多笔、每笔换页**。
 *
 * 结论：42 层里最大的一层（layer 1）需 1930 字 < 2048 ⇒ **不扩 spad 也能跑**，
 * 只要把搬运按 1024 字边界拆开、每段写对应的 DMA_PAGE。下面的 dma_linear
 * 就是干这个的（顺带还做 64 字突发切分，见其注释）。 */
#define CGRACC_SPAD_PAGE_WORDS  1024u
#define CGRACC_SPAD_TOTAL_WORDS (2u * CGRACC_SPAD_PAGE_WORDS)   /* 2048 */

/* VP 的 g_hal_view 是"两组 2048 字视图"（4 页）。RTL 物理只有 2 页 = **一组**
 * 2048 字，无法同时驻留两组（A/B 双码块各一组）。所以 set_view 在 RTL 上
 * 只接受 view 0；view 1 会越界，显式拒绝而不是静默算错。单码块解码不需要它。 */
static uint32_t g_hal_view;

int cgracc_target_set_view(uintptr_t base, unsigned int view)
{
    (void)base;
    if (view > 1u)
        return -1;
    /* 只有 view 0 有对应的物理空间；view 1 记下但由调用方保证不会真用到
     * （stub 的 run_sync 恒传 page=0）。 */
    g_hal_view = view;
    return (view == 0u) ? 0 : -1;
}

/* 2D 搬运的边界检查：整块（含行间 padding）必须落在 2048 字总空间内。
 * 注意**不是** 1024：跨页由 dma_linear 自动处理。 */
static int spad_2d_fits(uint32_t spad_word, uint32_t row_words,
                        uint32_t n_rows, uint32_t stride)
{
    if (row_words == 0u || n_rows == 0u || stride < row_words)
        return 0;
    if (spad_word + (n_rows - 1u) * stride + row_words > CGRACC_SPAD_TOTAL_WORDS)
        return 0;
    return 1;
}

/* 一次搬运的最大字数，必须**不跨 DMA 突发**（见下面 2D 的注释）。
 * RTL 的 DMA_BEATS=32、spad 方向每 beat 2 字 ⇒ 单突发 64 字。
 * 保守取 64：任何一笔传输都落在单个突发内。 */
#define CGRACC_DMA_SAFE_WORDS 64u

/* 前向声明：定义在下面 2D/异步 HAL 段（那里有完整注释说明为什么要清 DONE）。 */
static int dma_begin_clean(uintptr_t base, uintptr_t ram, uint32_t spad_idx,
                           uint32_t words, uint32_t page, uint32_t dir_out,
                           uint32_t stride, uint32_t row);

/* 2D 搬运：**按行拆成"每行若干笔不跨突发的线性搬运"**，而不是用 RTL 的
 * STRIDE/ROW 2D 走位。
 *
 * 为什么不能用 RTL 的 2D 走位（实测踩到的真实 RTL 缺陷）
 * -----------------------------------------------------
 * RTL 的 2D 走位只作用于 **spad 侧**：`dma_cur` 按 `dma_next()` 在行末跳过
 * padding。但 **RAM 侧地址是 `dma_baddr = dma_run_src + (dma_idx << 2)`，
 * 而 `dma_idx` 每个突发只线性加 `dma_bw`**（cgra_top.sv:478/484）——它不知道
 * padding 的存在。
 *
 * 于是只要一次 2D 传输**跨突发**（而 LDPC 每行 80 字 > 单突发 64 字，必然跨），
 * 第二突发就从 `src+64` 继续读，spad 侧却已跳到 96，两侧从此错位：
 * 实测 spad[0] 正确、spad[96] 拿到的是别的地址的数据、块 2 整块拿不到值。
 * 逐行线性搬运也救不了——80 字一行仍然跨突发。
 *
 * 所以这里按 `CGRACC_DMA_SAFE_WORDS` 切段：每行 80 字拆成 64 + 16 两笔，
 * 每笔都是纯线性、单突发、src/spad 严格同偏移。代价是每行多一笔 DMA 配置
 * （LDPC 一层 4~10 行 ⇒ 8~20 笔），但这是**正确性**必需，不是性能选择。
 *
 * 要拿回真正的 2D 单笔传输，需要在 RTL 里让 `dma_baddr` 跟随 `dma_cur` 的
 * 2D 走位（或让 dma_idx 也按行跳）——那是 RTL 改动，不在 HAL 里假装。 */
static int dma_linear(uintptr_t base, uintptr_t ram, uint32_t logical,
                      uint32_t words, uint32_t dir_out)
{
    while (words != 0u) {
        /* 段边界同时受两个约束：
         *   ① 不跨页（拷贝引擎 spad 地址只有 10 位，页由 DMA_PAGE 选）；
         *   ② 不跨突发（RAM 侧 dma_baddr 用线性 idx，与 spad 侧 2D 走位脱节）。
         * 先算 page/off，再按 room 与 SAFE_WORDS 取小。 */
        uint32_t page = (logical >> 10) & 1u;
        uint32_t off  = logical & (CGRACC_SPAD_PAGE_WORDS - 1u);
        uint32_t room = CGRACC_SPAD_PAGE_WORDS - off;
        uint32_t n = words;
        if (n > room)
            n = room;
        if (n > CGRACC_DMA_SAFE_WORDS)
            n = CGRACC_DMA_SAFE_WORDS;
        int r = dma_begin_clean(base, ram, off, n, page, dir_out, 0u, 0u);
        if (r == 0)
            r = rt_dma_wait(base);
        if (r != 0) {
            HAL_TRACE(1200);
            return r;
        }
        ram += n * 4u;      /* ram 是字节地址，n 是字数 */
        logical += n;
        words -= n;
    }
    return 0;
}

int cgracc_target_upload_2d(uintptr_t base, uint32_t spad_word,
                            const uint32_t *src, uint32_t row_words,
                            uint32_t n_rows, uint32_t stride)
{
    uint32_t r;
    if (!src || !spad_2d_fits(spad_word, row_words, n_rows, stride)) {
        HAL_TRACE(1002);
        return -1;
    }
    for (r = 0; r < n_rows; r++) {
        int rc = dma_linear(base, (uintptr_t)(src + r * stride),
                            spad_word + r * stride, row_words, 0u);
        if (rc != 0) { HAL_TRACE(rc); return rc; }
    }
    HAL_TRACE(0);
    return 0;
}

int cgracc_target_download_2d(uintptr_t base, uint32_t spad_word,
                              uint32_t *dst, uint32_t row_words,
                              uint32_t n_rows, uint32_t stride)
{
    uint32_t r;
    int rc = 0;
    if (!dst || !spad_2d_fits(spad_word, row_words, n_rows, stride))
        return -1;
    for (r = 0; r < n_rows && rc == 0; r++)
        rc = dma_linear(base, (uintptr_t)(dst + r * stride),
                        spad_word + r * stride, row_words, 1u);
    if (rc == 0)
        rt_dcache_flush();       /* 引擎写 RAM：CPU 读前必须失效 D$ */
    return rc;
}

/* 异步版：只发起、不等待。收敛由 cgracc_target_dma_wait 负责。
 * 返回 0 表示"已经开始"，不表示"已经搬完"。
 *
 * **为什么不能直接复用 rt_dma_begin**（实测踩到的坑）：
 * `gpcp_cgra_dma_start` 只写 START，**不清 DONE**。第一次传输完成后 DONE
 * 一直挂 1，`rt_dma_begin` 末尾那个"确认 start 生效"的循环判据是
 * `if (BUSY || !DONE) break;`——在 DONE 还是上一笔的 1、且本笔 BUSY 尚未
 * 置位的那几拍里，它会误判"已生效"直接返回。背靠背连发三笔
 * （常量 768 → 块1 0 → 块2 384）时，**第三笔就这么丢了**：spad[384] 读到 0，
 * 而 spad[0]/[96] 有值，块2 整块没搬（实测指纹：post 全错、msg 也对不上）。
 * 修法 = 每笔 start 之前先写 CLRDONE 清掉上一笔的完成位，让确认循环看到的
 * DONE 只可能来自本笔。同步版 rt_dma_run 不受影响（它等 BUSY 清零再返回，
 * 调用点之间 DONE 的语义没有被误用）。 */
static int dma_begin_clean(uintptr_t base, uintptr_t ram, uint32_t spad_idx,
                           uint32_t words, uint32_t page, uint32_t dir_out,
                           uint32_t stride, uint32_t row)
{
    uint32_t g = 0;
    uint32_t s;

    /* 上一笔还在飞：等它落地（拷贝引擎单 outstanding）。 */
    while (gpcp_cgra_read(base, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_BUSY)
        if (++g > 200000u) {
            HAL_TRACE(1101);
            return -1;
        }

    /* 配置（都是不同寄存器，可以逐条写） */
    gpcp_cgra_write(base, GPCP_CGRA_DMA_SRC, (uint32_t)ram);
    gpcp_cgra_write(base, GPCP_CGRA_DMA_DST, spad_idx);
    gpcp_cgra_write(base, GPCP_CGRA_DMA_LEN, words);
    gpcp_cgra_write(base, GPCP_CGRA_DMA_STRIDE, stride);
    gpcp_cgra_write(base, GPCP_CGRA_DMA_ROW, row);
    gpcp_cgra_write(base, GPCP_CGRA_DMA_PAGE, page);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");

    /* **CLRDONE 必须和 START 合成一次写**，不能先写 CLRDONE 再写 START。
     * 两者是同一个寄存器（0x1C），而 CVA6 的写缓冲会把同一 8 字节字内的两次
     * 32 位 store 合并成一个 64 位 AXI 写、**静默丢掉其中一个**（见
     * gpcp_cgra.h 里 RUN_START 那段注释记的同类坑）。丢了 CLRDONE 的后果：
     * 上一笔的 DONE 还挂着 1，本笔的"确认 start 生效"判据
     * `if (BUSY || !DONE) break;` 立刻把它当成"已生效"或反之超时——实测
     * layer 4 的 10 字常量上传就卡在这里（DMA 从未启动、spad 全 0、阵列
     * 未跑，但 stub_err 只加 1，很难定位）。
     * 合成一次写之后 RTL 在同一拍里既清 DONE 又置 BUSY，语义确定。 */
    gpcp_cgra_write(base, GPCP_CGRA_DMA_CTRL,
                    GPCP_CGRA_DMA_START | GPCP_CGRA_DMA_CLRDONE |
                    (dir_out ? GPCP_CGRA_DMA_DIR_OUT : 0u));

    /* 确认本笔真的启动（BUSY 置位）或已经瞬间完成（DONE=1 且 BUSY=0）。
     * 因为 CLRDONE 与 START 同拍生效，这里读到的 DONE 只可能来自本笔。 */
    for (g = 0; g < 4096u; g++) {
        s = gpcp_cgra_read(base, GPCP_CGRA_DMA_CTRL);
        if (s & (GPCP_CGRA_DMA_BUSY | GPCP_CGRA_DMA_DONE))
            return 0;
    }
    HAL_TRACE(1102);
    return -1;
}

/* 在飞 DMA 触及的 spad 页（bit p = page p）。用于"按页判断"的可重叠：
 * 物理 bank = {page, swz}，两页 bank 全不相交 ⇒ DMA 写 page1 与阵列跑 page0
 * **不会**撞同一物理 bank，可以安全并发。同页仍必须等，否则 PE 的 ST 与 DMA
 * 写会撞同 bank 不同字（实测断言）。
 *
 * 默认关闭（保持原串行语义），由 CGRACC_DMA_OVERLAP=1 打开。 */
static uint32_t g_dma_pages;

#ifndef CGRACC_DMA_OVERLAP
#define CGRACC_DMA_OVERLAP 0     /* 1 = 允许"不同页"的 DMA 与阵列重叠 */
#endif
/* 默认取编译期宏；bench 可在运行期改这个弱符号做 A/B 对比（serial vs overlap）。 */
__attribute__((weak)) int g_cgracc_dma_overlap = CGRACC_DMA_OVERLAP;
static int dma_overlap_enabled(void) { return g_cgracc_dma_overlap; }

/* 异步线性搬运：与 dma_linear 同样按"页边界 + 64 字突发"切段，但**不在最后一段
 * 之后等完成**——留给调用方在合适时机 dma_wait 收敛，从而让最后一段与随后的
 * 阵列计算重叠。中间的段靠 dma_begin_clean 开头的 BUSY 自旋自动串行（拷贝引擎
 * 单 outstanding），不额外加 wait。 */
static int dma_linear_async(uintptr_t base, uintptr_t ram, uint32_t logical,
                            uint32_t words, uint32_t dir_out)
{
    while (words != 0u) {
        uint32_t page = (logical >> 10) & 1u;
        uint32_t off  = logical & (CGRACC_SPAD_PAGE_WORDS - 1u);
        uint32_t room = CGRACC_SPAD_PAGE_WORDS - off;
        uint32_t n = words;
        if (n > room)
            n = room;
        if (n > CGRACC_DMA_SAFE_WORDS)
            n = CGRACC_DMA_SAFE_WORDS;
        int r = dma_begin_clean(base, ram, off, n, page, dir_out, 0u, 0u);
        if (r != 0) {
            HAL_TRACE(1300);
            return r;
        }
        g_dma_pages |= (1u << page);   /* 记在飞页，供 run 的按页判断 */
        ram += n * 4u;
        logical += n;
        words -= n;
    }
    return 0;
}

int cgracc_target_upload_2d_async(uintptr_t base, uint32_t spad_word,
                                  const uint32_t *src, uint32_t row_words,
                                  uint32_t n_rows, uint32_t stride)
{
    uint32_t r;
    if (!src || !spad_2d_fits(spad_word, row_words, n_rows, stride))
        return -1;
    for (r = 0; r < n_rows; r++) {
        int rc = dma_linear_async(base, (uintptr_t)(src + r * stride),
                                  spad_word + r * stride, row_words, 0u);
        if (rc != 0)
            return rc;
    }
    return 0;
}

int cgracc_target_download_2d_async(uintptr_t base, uint32_t spad_word,
                                    uint32_t *dst, uint32_t row_words,
                                    uint32_t n_rows, uint32_t stride)
{
    uint32_t r;
    if (!dst || !spad_2d_fits(spad_word, row_words, n_rows, stride))
        return -1;
    for (r = 0; r < n_rows; r++) {
        int rc = dma_linear_async(base, (uintptr_t)(dst + r * stride),
                                  spad_word + r * stride, row_words, 1u);
        if (rc != 0)
            return rc;
    }
    return 0;
}

/* 线性异步搬运（常驻常量区用；LDPC 每层有 10 字常量，大层的常量落在页 1）。 */
int cgracc_target_upload_async(uintptr_t base, uint32_t spad_word,
                               const uint32_t *src, uint32_t words)
{
    if (!src || words == 0u || spad_word + words > CGRACC_SPAD_TOTAL_WORDS) {
        HAL_TRACE(1001);
        return -1;
    }
    return dma_linear_async(base, (uintptr_t)src, spad_word, words, 0u);
}

int cgracc_target_download_async(uintptr_t base, uint32_t spad_word,
                                 uint32_t *dst, uint32_t words)
{
    if (!dst || words == 0u || spad_word + words > CGRACC_SPAD_TOTAL_WORDS)
        return -1;
    return dma_linear_async(base, (uintptr_t)dst, spad_word, words, 1u);
}

/* 等拷贝引擎收敛（异步搬完之后调用）。注意：引擎写 RAM 的那一版必须在
 * 这里补 D$ 失效——否则 CPU 读到的是缓存里的旧值，表现为"搬完了但数据没变"。
 * 上传方向（CPU RAM -> spad）不需要：D$ 是写穿，CPU 写已落到 RAM。 */
int cgracc_target_dma_wait(uintptr_t base)
{
    int rc = rt_dma_wait(base);
    if (rc == 0) {
        g_dma_pages = 0;
        rt_dcache_flush();
    }
    return rc;
}

/* 硬件循环寄存器（与 cgra_pkg 的 REG_LOOP_CTRL 一致）：
 *   [8:0] start | [17:9] end | [31:18] count
 * 驱动层 gpcp_cgra.h 里没有这个常量（它只覆盖 M1 用到的寄存器），在 HAL 侧定义。 */
#define CGRACC_REG_LOOP_CTRL 0x007Cu

/* run 的拍数换算：**这是 VP 与 RTL 的一处真实语义分歧**，不换算就跑错。
 *
 *   VP（gpcp_vp.cpp:array_begin）：`cycles` 是**循环体内**的拍数，一次 array 的
 *   物理拍数 = cycles + 回跳次数；LDPC 层传 cycles=81、count=9 时 VP 实际跑
 *   81 + 9 = 90 拍（循环体跑 10 遍）。
 *
 *   RTL（cgra_top.sv 的 busy 分支）：`num_cycles` 是**总拍数上限**——"命中
 *   loop_end 且仍有剩余次数时回跳，**总拍数 num_cycles 不变**"。所以照抄 81
 *   只会跑 1 遍循环体就停，结果必然错（实测：post/msg 全错但 stub_err=0、
 *   array_runs=2，是"跑完了但少跑了循环"的典型指纹）。
 *
 * 换算：RTL 需要的总拍数 = 循环体拍数 + 回跳次数（每次回跳占 1 拍）。
 * count=0（无硬件循环）时回跳次数为 0，与原行为逐字一致。 */
static uint32_t rtl_total_cycles(uint32_t body_cycles, uint32_t loop_ctrl)
{
    /* RTL 的 num_cycles 是 cycle_cnt 的**停止阈值**。命中 loop_end 且 loop_left!=0
     * 时回跳到 loop_start、loop_left--（cycle_cnt 不越过 num_cycles）；等 loop_left
     * 归 0 后，cycle_cnt 继续加到 num_cycles-1 就停。
     *
     * 因此 num_cycles 必须是**一遍循环体的长度**（= loop_end-loop_start+1，也等于
     * 发射器给的 seg_cycles）。重复次数由 loop_left(=count) 单独负责。
     *
     * 之前写成 `body_cycles + count` 是真 bug：它让阵列在跑完 (count+1) 遍体之后
     * **继续执行 count 行**，而每个内核在 IMEM 里只占 body_cycles 行——多出的行
     * 落到**下一层内核的微码**（或未初始化行）上，于是阵列执行的根本不是本层程序：
     * 出现微码里不存在的 LD/ST 地址、野的 spad 访问与 bank 冲突、以及错误结果。
     * 实测指纹：L9 段只有 122 行，但 num_cycles=131 ⇒ 多跑 9 行进邻居；RTL 报出
     * 的 imm=42 在整个 kernels.h 的任何一层里都不存在。 */
    uint32_t start = loop_ctrl & 0x1FFu;
    uint32_t end   = (loop_ctrl >> 9) & 0x1FFu;
    uint32_t count = (loop_ctrl >> 18) & 0x3FFFu;
    if (count == 0u)
        return body_cycles;
    return end - start + 1u;
}

/* 异步阵列：发起后立即返回，由 cgracc_target_wait 收敛。
 * page 是 spad 页（0/1），bank 是 IMEM 取指 bank（0/1）。
 *
 * **为什么这里必须先排空 DMA**（VP 侧不需要，这是真实的语义差异）：
 * VP 的 `upload_2d_async` 是在软件里**立刻**把数据写进 spad 数组，然后只把
 * "DMA 忙了多久"记进账本；所以 VP 上"先 async upload 再 async run"必然安全。
 * RTL 的拷贝引擎是**真异步**：`rt_dma_begin` 返回时数据还在 AXI 上飞，若立刻
 * 启动阵列，PE 的 ST 与 DMA 的写会撞同一个物理 bank 的不同字 —— 触发
 * `cgra_array.sv` 的 `spad 写口冲突` 断言（实测就是这么炸的）。
 * RTL 没有 "DMA 完成 → 阵列启动" 的硬件依赖链，所以**阵列启动前必须等搬运
 * 落地**。代价是这一层失去 VP 上"上传与计算重叠"的收益，但这只影响性能、
 * 不影响正确性；要拿回重叠需要硬件加依赖/屏障，属架构改动，不在 HAL 里假装。
 */
int cgracc_target_run_row_page_bank_async(uintptr_t base, uint32_t row,
                                          uint32_t cycles, uint32_t bank,
                                          uint32_t page)
{
    /* 见上面注释：阵列启动前必须让**同页**在飞搬运落地。
     * 若在飞 DMA 只碰另一页，则两页物理 bank 不相交，可安全重叠（CGRACC_DMA_OVERLAP=1）。 */
    if (!(dma_overlap_enabled() && (g_dma_pages & (1u << (page & 1u))) == 0u)) {
        if (rt_dma_wait(base) != 0) {
            HAL_TRACE(1003);             /* run 前 DMA 排空失败 */
            return -1;
        }
        g_dma_pages = 0;
    }
    gpcp_cgra_array_start_at_bank(base, page & 1u,
                                  rtl_total_cycles(cycles, g_loop_ctrl),
                                  row, bank & 1u);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    return 0;
}

int cgracc_target_run_row_page(uintptr_t base, uint32_t row, uint32_t cycles,
                               uint32_t page)
{
    int rc = cgracc_target_run_row_page_bank_async(base, row, cycles, 0u, page);
    if (rc == 0)
        rc = rt_wait_array(base);
    return rc;
}

int cgracc_target_run_row_page_async(uintptr_t base, uint32_t row,
                                     uint32_t cycles, uint32_t page)
{
    return cgracc_target_run_row_page_bank_async(base, row, cycles, 0u, page);
}

int cgracc_target_wait(uintptr_t base)
{
    return rt_wait_array(base);
}

/* 寄存器直写（硬件循环 REG_LOOP_CTRL=0x7C 等）。桩用它配置 run 内循环，
 * 写的就是 MMIO 偏移本身。 */
int cgracc_target_reg_write(uintptr_t base, uint32_t reg, uint32_t value)
{
    if (reg == CGRACC_REG_LOOP_CTRL)
        g_loop_ctrl = value;
    gpcp_cgra_write(base, reg, value);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    return 0;
}
