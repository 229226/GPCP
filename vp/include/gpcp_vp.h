/* GPCP 架构级虚拟原型（TLM 风格，周期记账 + 阵列逐拍执行）。
 *
 * 设计目标：
 *   1. 主机侧（wlbench 的 C 代码）在本机执行，通过 HAL 与模型交互；
 *   2. CGRA 阵列按 RTL 语义逐拍执行微码，可逐位对账；
 *   3. DMA / AXI-Lite / D$ 维护用事务级周期记账，参数与 GPCP 台架拟合一致；
 *   4. 输出与 GPCP_RTL/sw/include/perf.h 相同的 64 个计数器，供 cgra_util.py 消费。
 *
 * 不是 SystemC：没有外部依赖，C++17 即可编译； philosophical TLM——
 *   功能在事务边界上推进，时间由 advance() 记账。
 */
#ifndef GPCP_VP_H
#define GPCP_VP_H

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstdint>
#include <cstdio>
#include <map>
#include <queue>
#include <string>
#include <vector>

#include "vp_config.h"

namespace gpcp {

/* 阵列规模由 vp_config.h 的编译期宏决定（contract C-CFG@1）；
 * 默认 4x4 取值与既有固定常量逐值一致。 */
constexpr uint32_t kNPES = VP_NPES;
constexpr uint32_t kNCols = VP_NCOLS;
constexpr uint32_t kRegs = VP_REGS;
constexpr uint32_t kImemWords = VP_IMEM_WORDS;
constexpr uint32_t kSpadWords = VP_SPAD_WORDS;      /* VP_SPAD_BANKS x VP_SPAD_WORDS_PER_BANK */
constexpr uint32_t kSpadBanks = VP_SPAD_BANKS;
constexpr uint32_t kSpadWordsPerBank = VP_SPAD_WORDS_PER_BANK;
constexpr uint32_t kMaxRunCycles = VP_MAX_RUN_CYCLES;
constexpr uint32_t kPerfN = VP_PERF_N;

/* 与 GPCP_RTL/sw/include/perf.h 一一对应；PE 计数与 state 段随 VP_NPES 平移。 */
enum PerfIdx : uint32_t {
    P_CYCLES = 0, P_ARRAY_BUSY = 1, P_ARRAY_RUNS = 2, P_INST_ISSUED = 3,
    P_INST_NOP = 4, P_INST_MAC = 5, P_INST_MUL = 6, P_INST_LD = 7,
    P_INST_ST = 8, P_INST_ALU = 9, P_SPAD_READ = 10, P_SPAD_WRITE = 11,
    P_SPAD_BANK_CONFLICT = 12, P_SPAD_WORD_CONFLICT = 13,
    P_DMA_BUSY = 14, P_DMA_BEATS = 15, P_DMA_AR_WAIT = 16, P_DMA_AW_WAIT = 17,
    P_DMA_B_WAIT = 18, P_DMA_DATA_WAIT = 19, P_DMA_STARTS = 20, P_RING_DONE = 21,
    P_STATE_DMA = VP_PERF_STATE_DMA, P_STATE_DMA_WAIT = VP_PERF_STATE_DMA_WAIT,
    P_STATE_CPU = VP_PERF_STATE_CPU,
    P_PE_ACTIVE0 = VP_PERF_PE_ACTIVE(0), P_PE_MAC0 = VP_PERF_PE_MAC(0),
};

/* 周期模型参数；数值来源见 README 中的出处表。 */
struct Timing {
    double axilite_write_cycles = 4.0;   /* gpcp_cgra.h: 逐字 AXI-Lite 写 ~4 拍 */
    double axilite_read_cycles = 4.0;
    double dma_fixed_cycles = 32.0;      /* T(c)=32+1.0045c 的固定项 */
    double dma_cycles_per_word = 0.70;   /* 1024 字线性 DMA 实测 0.70 拍/字 */
    double run_fixed_cycles = 32.0;      /* 单次阵列 run 的固定开销 */
    double dcache_flush_cycles = 4096.0; /* 32 KiB D$ 全片失效 ~4k 拍 */
    double fence_cycles = 2.0;
    double array_cycles_per_slot = 1.0;
    /* 主机 C 代码周期建模（确定性）：
     * 每次阵列 run 之前，CPU 为准备/收尾该段付出固定周期。系数由 SoC 实测标定：
     *   (cycles - array_busy - state_dma) / array_runs
     *   = 70,959,533 / 10,332 ≈ 6868
     * （当前 wlbench_dump.txt 实测；旧基准 5723 已过时）
     * 见 docs/cpu_cycle_model.md。0 表示不建模（默认，兼容既有对拍）。 */
    double host_cycles_per_run = 0.0;
};

struct RunRecord {
    uint64_t start_cycle;
    uint64_t array_cycles;
    uint64_t total_cycles;
    uint32_t bank;
    uint32_t row;
    uint32_t prog_words;
};

class Vp {
public:
    Vp();

    void reset();
    void clear_perf() { perf_.fill(0); }

    /* ---- 主机侧事务：只记账时间，不模拟 CPU 指令 ---- */
    void advance(double cpu_cycles);  /* 只推进 CPU 执行体；阵列/DMA 由各自 engine 独立推进 */

    /* 组间软件流水的 CPU 拍与阵列重叠（T24）：host 在上一层阵列计算在飞时
     * 准备下一组的 DMA 描述符/上传（异步事务的 axilite 配置拍）。这部分 CPU
     * 工作只在阵列忙碌窗口之外才推进系统时间轴，窗口内部分计入 overlap_saved。
     * 这是 T13 apply_cross_slot_overlap 的算子无关推广——把“跨 slot 边界”换成
     * “异步事务的组边界”，纯记账、确定性，不改任何数据通路。 */
    void advance_cpu_overlap(double cycles);

    /* 主机周期建模：在每次阵列 run 前按 host_cycles_per_run 计入 CPU 周期。
     * 纯确定性（不依赖墙钟），只改时间账本、不改任何数据通路。 */
    void account_host_run() {
        if (cfg_.host_cycles_per_run > 0.0)
            advance(cfg_.host_cycles_per_run);
    }
    void set_host_cycles_per_run(double c) { cfg_.host_cycles_per_run = c; }
    double host_cycles_per_run() const { return cfg_.host_cycles_per_run; }

    /* ---- CPU 指令周期折算（标定查表路线，CPU 单行进账本，Q1 拍板） ----
     * account_cpu(insn)：cpu_cycles = round(insn / ipc_)，advance(cpu=true)
     * 追加到全局时间；重复调用会覆盖（am_vp_cpu 在 cleanup 时调用一次）。
     * IPC 默认 1.0；--ipc 只影响折算除法，不需重标定（P0-4/A7）。 */
    void account_cpu(uint64_t insn) {
        cpu_insn_ = insn;
        cpu_cycles_ = static_cast<uint64_t>(
            static_cast<double>(insn) / ipc_ + 0.5);
        /* GPCP_VP_CPU_OVERLAP=1：CPU 与 CGRA 两时间轴无条件取 max
         * （完全并行上限，仅供手动测量，不参与默认/流水运行）。 */
        static const bool full_overlap =
            std::getenv("GPCP_VP_CPU_OVERLAP") != nullptr;
        if (full_overlap) {
            if (cpu_cycles_ > cycle_) {
                const uint64_t delta = cpu_cycles_ - cycle_;
                cycle_ = cpu_cycles_;
                perf_[P_CYCLES] += static_cast<uint32_t>(delta);
            }
            return;
        }
        /* 跨 slot 软件流水“按事务”重叠（T13）：流水开关下，slot k 的 CGRA 段
         * 在飞期间 CPU 准备 slot k+1，故 CPU 每 slot 的工作量可与前一 slot 的
         * CGRA 墙钟跨度重叠。首 slot 的 CPU 是流水填充、末 slot 之后无 CGRA 可
         * 藏（排空），只有 (N-1) 个跨边界窗口能重叠；每窗口取
         * min(cpu_per_slot, cgra_span)，隐藏量必不超过 CPU 与 CGRA 任一。
         * 默认（无流水开关）保持既有单行串行追加，逐字不变。 */
        if (cross_slot_pipe_enabled() && slot_marks_.size() >= 2u) {
            apply_cross_slot_overlap();
            return;
        }
        advance(static_cast<double>(cpu_cycles_));
    }
    void set_ipc(double ipc) { ipc_ = (ipc > 0.0) ? ipc : 1.0; }
    double ipc() const { return ipc_; }
    uint64_t cpu_insn() const { return cpu_insn_; }
    uint64_t cpu_cycles() const { return cpu_cycles_; }
    /* 被 CGRA 接管的内核从 CPU 指令数里扣掉的部分（offload 审计）；
     * account_cpu 收到的已是"有效指令数"，故 cpu_insn + offload = 原始总量。 */
    void set_cpu_offload(uint64_t insn) { cpu_offload_insn_ = insn; }
    uint64_t cpu_offload_insn() const { return cpu_offload_insn_; }
    void set_calib_status(const std::string &s) { calib_status_ = s; }
    const std::string &calib_status() const { return calib_status_; }

    void mmio_write(uint32_t off, uint32_t val);
    uint32_t mmio_read(uint32_t off);
    void fence() { advance(cfg_.fence_cycles); }
    void dcache_flush();
    /* 按地址范围的 D$ 维护（标准 DCACHE.CVA/CVAU 语义）：
     * clean = CPU→DMA 前把脏行写回；flush = DMA→CPU 后失效接收区。 */
    void dcache_flush_range(uint32_t words);
    void dcache_clean_range(uint32_t words);

    /* ---- spad / IMEM 搬运（同步） ---- */
    int upload(uint32_t spad_word, const uint32_t *src, uint32_t words);
    int download(uint32_t spad_word, uint32_t *dst, uint32_t words);
    /* 2D 搬运：每行 row_words 个有效字、行间隔 stride（跳过 interior padding）。 */
    int upload_2d(uint32_t spad_word, const uint32_t *src,
                  uint32_t row_words, uint32_t n_rows, uint32_t stride);
    int download_2d(uint32_t spad_word, uint32_t *dst,
                    uint32_t row_words, uint32_t n_rows, uint32_t stride);
    /* 异步 2D：只设完成时刻 dma_done_（可与阵列重叠），数据立即搬运 */
    int upload_2d_async(uint32_t spad_word, const uint32_t *src,
                        uint32_t row_words, uint32_t n_rows, uint32_t stride);
    int download_2d_async(uint32_t spad_word, uint32_t *dst,
                          uint32_t row_words, uint32_t n_rows, uint32_t stride);
    /* IMEM 槽 = 64 bit（C-ISA40@1 指令 40 bit，RTL CGRA_IMEM_SLOT_W）。 */
    int imem_load(const uint64_t *prog, uint32_t words, uint32_t word_offset,
                  uint32_t bank);

    /* ---- 异步事务：begin 记账、wait 收敛到 max(两者) ----
     * 用于建模 CPU/DMA/阵列的重叠。spad 逻辑地址 bit10 是页号，
     * 因此同一内核可以在页 0/1 之间 ping-pong。 */
    void dma_begin_write(uint32_t spad_word, const uint32_t *src, uint32_t words);
    void dma_begin_read(uint32_t spad_word, uint32_t *dst, uint32_t words);
    void dma_wait();
    bool dma_busy() const { return dma_done_ > cycle_; }

    void array_begin(uint32_t row, uint32_t cycles, uint32_t bank, uint32_t page);
    void array_wait();
    bool array_busy() const { return array_done_ > cycle_; }

    /* 跨 slot 软件流水：host 每 slot 末尾打点，记录该 slot 结束时的周期，
     * 供 account_cpu 按 slot 边界计算 CPU↔CGRA 的“按事务”重叠。 */
    void slot_mark() { slot_marks_.push_back(cycle_); }
    /* 路径B：设置阵列运行视图（0/1 -> spad 基址 +0/+2048） */
    void set_array_view(uint32_t v) { run_view_off_ = (v & 1u) * 2048u; }

    /* 最终墙钟 = 各执行体完成时刻的最大值（double 拍）。 */
    double wall_clock() const;
    /* 重叠统计：派生量 Σ(各执行体忙时长) − wall（clamp ≥0）。 */
    uint64_t overlap_saved() const;
    uint64_t array_busy_total() const { return array_busy_total_; }
    uint64_t dma_busy_total() const { return dma_busy_total_; }

    /* per-kernel busy 归集（C-KBUSY@1）：设置"当前 kernel"，随后 array_begin/
     * array_run/dma_start 的 busy 同步累加到该名字名下；dump 追加
     * `kernel_busy <name> <array_busy> <dma_busy> <runs>` 行。 */
    void enter_kernel(const std::string &name);
    void dump_kernel_busy(FILE *f) const;
    uint64_t bank_conflict() const { return bank_conflict_; }
    uint64_t port_conflict() const { return port_conflict_; }

    /* ---- 阵列（同步） ---- */
    int array_run(uint32_t row, uint32_t cycles, uint32_t bank, uint32_t page);
    /* 纯记账：数值由别处给出的一次阵列计算（数值模型桩用）。 */
    void account_array(uint32_t cycles, uint32_t runs) {
        if (cycles == 0u) return;
        const uint64_t start = std::max(cycle_, array_done_);
        array_done_ = start + cycles;
        array_busy_total_ += cycles;
        perf_[P_ARRAY_BUSY] += cycles;
        perf_[P_ARRAY_RUNS] += (runs ? runs : 1u);
        runs_.push_back(RunRecord{start, cycles, cycles, 0u, 0u, 0u});
        array_registered_ = true;
    }

    int run_from_host(const uint64_t *prog, uint32_t prog_words, uint32_t cycles);
    void forget_prog() { loaded_prog_ = nullptr; loaded_words_ = 0; }

    /* ---- C-VPSTEP@1：co-sim 单拍步进与状态访问（未使用时零影响） ----
     * 一次 step() = exec_cycle 的一个物理拍，与 RTL 一次阵列执行拍同口径。
     * co-sim 只做功能推进：不推进 CPU 时间轴、不记 run/busy 账本，故
     * array_run/array_begin 的整跑行为与账本不受影响。 */
    /* 配置一个即将被逐步执行的 run（page/cycles 上限），并装入 bank0 IMEM：
     * 位宽掩码与 imem_load 一致，但不记 DMA 装载账本（tb 以同源 prog 直接
     * 注入 DUT，故不走装载事务）。 */
    void co_sim_begin(uint32_t page, uint32_t cycles, const uint64_t *prog,
                      uint32_t prog_words);
    /* 执行一拍（含硬件循环回跳的物理拍）。run 已到 cycles 上限（无拍可执行）
     * 时返回 false，否则执行一拍并返回 true。 */
    bool co_sim_step();
    /* 注入 spad 初值（逻辑地址，与 DUT 装载同源；纯数据，不记 DMA 账本）。 */
    void co_sim_init_spad(uint32_t addr, uint32_t words, const uint32_t *data);
    /* 注入每 PE 初值（rf/acc/link；NULL 视为全 0）。 */
    void co_sim_init_regs(const uint32_t rf[16][16], const uint32_t acc[16],
                          const uint32_t link[16]);
    /* 读某 PE 当前状态（step 后可见）；返回值是该 PE 的 flags 位向量。
     * VP 数据通路不维护独立状态标志，flags 恒为 0（供 mask=flags 时解释）。 */
    uint16_t co_sim_get_pe(int pe, uint32_t rf_out[16], uint32_t *acc,
                           uint32_t *link, uint32_t *flags);
    void co_sim_get_spad(uint32_t addr, uint32_t words, uint32_t *out);
    /* DMA 观测：返回 1=busy；done_cycle/starts/beats 可为 NULL。 */
    uint32_t co_sim_get_dma(uint64_t *done_cycle, uint32_t *starts,
                            uint32_t *beats);

    /* ---- 观测 ---- */
    uint64_t cycles() const { return static_cast<uint64_t>(wall_clock()); }
    uint32_t perf(uint32_t idx) const {
        return idx < kPerfN ? perf_[idx] : 0u;
    }
    uint32_t spad(uint32_t logical) const {
        if (logical >= kSpadWords) return 0u;
        uint32_t page = (logical >> 10) & 3u;   /* S2：页数 2->4 */
        uint32_t lb = (logical >> 5) & 0x1Fu;
        uint32_t lw = logical & 0x1Fu;
        return spad_mem_[(page << 10) | (spad_swz(lb, lw) << 5) | lb];
    }
    uint64_t imem(uint32_t bank, uint32_t word) const {
        return (bank < 2 && word < kImemWords) ? imem_[bank][word] : 0u;
    }
    uint32_t reg(uint32_t pe, uint32_t r) const {
        return (pe < kNPES && r < kRegs) ? pe_[pe].r[r] : 0u;
    }
    int32_t acc(uint32_t pe) const { return pe < kNPES ? pe_[pe].acc : 0; }
    uint32_t link(uint32_t pe) const { return pe < kNPES ? pe_[pe].link : 0u; }

    const std::vector<RunRecord> &runs() const { return runs_; }
    const Timing &timing() const { return cfg_; }
    Timing &timing() { return cfg_; }

    /* 出错计数：地址越界、run 超长等；生成的桩会读 cgracc_stub_err */
    uint32_t errors() const { return errors_; }

    /* C-VPTR@1 / C-TRACE@1：运行期 trace 配置。mask 为逗号列表
     * run,spad,dma,rf（reg/commit 可解析但 VP 不产出）；空/缺省 = 关。
     * file 为 NULL 时写 stderr；from/to 是周期窗口（to==0 视为不限）。 */
    void trace_configure(const char *mask, const char *file,
                         uint64_t from, uint64_t to);

private:
    struct PeState {
        std::array<uint32_t, kRegs> r{};
        std::array<uint32_t, kRegs> nr{};
        int32_t acc = 0;
        int32_t nacc = 0;
        uint32_t link = 0;
        uint32_t nlink = 0;
    };

    /* ---- trace 状态与发射（默认关，零影响） ---- */
    enum TraceBit : uint32_t {
        kTraceRun = 1u, kTraceSpad = 2u, kTraceDma = 4u,
        kTraceReg = 8u, kTraceCommit = 16u, kTraceRf = 32u
    };
    struct TraceSpadRec {
        uint64_t cyc;    /* 事件全局周期 = run 起始周期 + run 内拍号 */
        uint32_t pe;
        uint32_t addr;   /* page 位 + 页相对逻辑字（bank*32+word） */
        uint32_t data;
        bool is_rd;
    };
    FILE *trace_out() const { return trace_fp_ ? trace_fp_ : stderr; }
    bool trace_in_window(uint64_t cyc) const {
        return cyc >= trace_from_ && cyc <= trace_to_;
    }
    void trace_run_begin(uint32_t page, uint32_t cycles);
    void trace_run_end(uint32_t page);
    void trace_dma(const char *dir, uint32_t addr, uint32_t nwords);
    uint32_t trace_mask_ = 0;
    uint64_t trace_from_ = 0;
    uint64_t trace_to_ = ~0ull;
    FILE *trace_fp_ = nullptr;
    bool trace_fp_owned_ = false;
    uint64_t trace_run_ = 0;                       /* run 计数，从 0 与 DUT 对齐 */
    uint64_t trace_run_start_cyc_ = 0;             /* 本次 run 起始全局周期 */
    uint32_t trace_cycle_off_ = 0;                 /* 本次 run 当前逻辑拍号 */
    std::vector<TraceSpadRec> trace_pending_;      /* 本次 run 内的 spad_rd/spad_wr */

    uint64_t st_commits_ = 0;   /* 阵列 st 写 spad 累计（no-op 断言用） */
    static uint32_t sx16(uint32_t x);
    static uint32_t spad_hash(uint32_t lb);
    static uint32_t spad_swz(uint32_t lb, uint32_t lw);
    bool cross_slot_pipe_enabled() const;
    void apply_cross_slot_overlap();
    static uint32_t logical_index(uint32_t bank_and_word);  /* host 窗口 */

    void exec_cycle(uint32_t row, uint32_t cycle, uint32_t bank, uint32_t page);
    void spad_write_word(uint32_t logical, uint32_t val);
    uint32_t spad_read_word(uint32_t logical) const;
    uint64_t dma_busy_cycles(uint32_t words) const;
    void count_inst(uint32_t op);
    void dma_transfer(uint32_t *dst, const uint32_t *src, uint32_t words,
                      bool to_imem, uint32_t imem_bank, uint32_t word_offset);
    void dma_spad_write(uint32_t spad_word, const uint32_t *src, uint32_t words);
    void dma_spad_read(uint32_t spad_word, uint32_t *dst, uint32_t words);

    /* ---- 三执行体并行时序：CPU 单执行体 + 阵列/DMA 独立完成时刻 + 事件队列 ---- */
    struct Event { uint64_t when; uint32_t prio; };
    struct EventGreater {
        bool operator()(const Event &a, const Event &b) const {
            if (a.when != b.when) return a.when > b.when;
            return a.prio > b.prio;
        }
    };
    void cpu_axilite(double cycles);
    uint64_t dma_start(uint32_t words, bool write, int spad_page);
    void push_event(uint64_t when, uint32_t prio);
    void drain_events();
    static uint32_t spad_page_of(uint32_t logical) { return (logical >> 10) & 1u; }

    Timing cfg_;
    uint64_t cycle_ = 0;
    uint32_t errors_ = 0;

    /* CPU 指令周期折算状态（am_vp_cpu 的查表结果；reset() 清零，IPC 保持） */
    double ipc_ = 1.0;
    uint64_t cpu_insn_ = 0;
    uint64_t cpu_cycles_ = 0;
    uint64_t cpu_offload_insn_ = 0;
    std::string calib_status_ = "none";

    std::array<uint32_t, kSpadWords> spad_mem_{};
    /* 每个 IMEM 槽保存一条 40 bit 指令（C-ISA40@1），槽宽 64 bit。 */
    std::array<std::array<uint64_t, kImemWords>, 2> imem_{};
    std::array<PeState, kNPES> pe_{};

    /* AXI-Lite 寄存器影子（供 HAL 模拟配置/轮询） */
    uint32_t reg_ctrl_ = 0;
    uint32_t reg_status_ = 0;
    uint32_t reg_num_cycles_ = 0;
    uint32_t reg_cycle_cnt_ = 0;
    uint32_t reg_dma_ctrl_ = 0;
    uint32_t reg_buf_page_ = 0;
    uint32_t reg_dma_page_ = 0;
    uint32_t reg_imem_bank_ = 0;
    uint32_t reg_imem_run_bank_ = 0;
    uint32_t reg_imem_rowoff_ = 0;   /* REG_IMEM_BANK[15:4]：主机窗口装载行偏移 */
    uint32_t reg_irq_status_ = 0;
    uint32_t reg_irq_enable_ = 0;
    uint32_t reg_win_status_ = 0;
    uint32_t run_view_off_ = 0;   /* 路径B：阵列运行视图基址偏移（view*2048），exec 的 spad 地址 +此值 */


    /* 旋转表：每项 {读旋转, invalid, keep, 写旋转} */
    struct RotEnt { uint32_t rd = 0; bool invalid = false; bool keep = false; uint32_t wr = 0; };
    std::array<RotEnt, kSpadBanks> rot_{};
    uint32_t rot_zc_ = 32;

    std::array<uint32_t, kPerfN> perf_{};
    std::vector<RunRecord> runs_;

    /* 三执行体完成时刻（单调不减）：CPU cycle_ / array / DMA。 */
    uint64_t array_done_ = 0;
    uint64_t dma_done_ = 0;
    /* 各执行体累计忙时长（派生 overlap_saved）。 */
    uint64_t cpu_busy_ = 0;
    uint64_t array_busy_total_ = 0;
    uint64_t dma_busy_total_ = 0;
    /* per-kernel busy 归集（C-KBUSY@1）；未 enter 时记到 __unattributed__。 */
    std::string cur_kernel_ = "__unattributed__";
    std::map<std::string, uint64_t> kb_array_;
    std::map<std::string, uint64_t> kb_dma_;
    std::map<std::string, uint64_t> kb_runs_;
    /* AXI-Lite 总线 / spad 页冲突串行化状态。 */
    uint64_t axilite_busy_until_ = 0;
    std::array<uint64_t, 2> spad_page_busy_until_{};
    uint64_t bank_conflict_ = 0;
    uint64_t port_conflict_ = 0;
    bool array_registered_ = false;
    bool dma_registered_ = false;
    /* 确定性最小堆事件队列（同刻按 CPU < ARRAY < DMA 优先级出队）。 */
    std::priority_queue<Event, std::vector<Event>, EventGreater> events_;
    /* 每个 slot 结束时的周期戳（T13 跨 slot 流水记账）。 */
    std::vector<uint64_t> slot_marks_;

    /* co-sim 步进会话（co_sim_begin 配置，co_sim_step 逐拍推进）。
     * cs_cyc_ = 逻辑拍号（含硬件循环回跳的圈内位置），
     * cs_off_ = 相对 run 起始行的执行行，cs_loop_left_ = 剩余回跳次数。 */
    bool cs_active_ = false;
    uint32_t cs_page_ = 0;
    uint32_t cs_cycles_ = 0;
    uint32_t cs_cyc_ = 0;
    uint32_t cs_off_ = 0;
    uint32_t cs_loop_left_ = 0;
    uint64_t cs_phys_ = 0;

    /* run 的 IMEM 镜像缓存（与真实 HAL 相同的语义） */
    const uint64_t *loaded_prog_ = nullptr;
    uint32_t loaded_words_ = 0;
};

/* 进程级单例，供生成的 C 桩链接的 HAL 使用。 */
Vp &vp();

}  /* namespace gpcp */

/* ---- HAL 的 C 接口（签名与 cgracc_target.h 相同，额外增加观测函数） ---- */
#ifdef __cplusplus
extern "C" {
#endif

int cgracc_target_upload(uintptr_t base, uint32_t spad_word,
                         const uint32_t *src, uint32_t words);
int cgracc_target_download(uintptr_t base, uint32_t spad_word,
                           uint32_t *dst, uint32_t words);
int cgracc_target_run(uintptr_t base, const uint64_t *prog,
                      uint32_t prog_words, uint32_t cycles);
int cgracc_target_load_segment(uintptr_t base, const uint64_t *seg,
                               uint32_t words, uint32_t word_offset);
int cgracc_target_run_row(uintptr_t base, uint32_t row, uint32_t cycles);
int cgracc_target_load_segment_bank(uintptr_t base, const uint64_t *seg,
                                    uint32_t words, uint32_t word_offset,
                                    uint32_t bank);
int cgracc_target_run_row_bank(uintptr_t base, uint32_t row, uint32_t cycles,
                               uint32_t bank);
/* 异步/分页：流式批处理用。page 选择 spad 页（0/1），start 后立即返回。 */
int cgracc_target_run_row_page(uintptr_t base, uint32_t row, uint32_t cycles,
                               uint32_t page);
int cgracc_target_run_row_page_async(uintptr_t base, uint32_t row,
                                     uint32_t cycles, uint32_t page);
/* T9：按 IMEM bank（0/1）取指的异步发起（不 array_wait）；旧无 bank 版本等价 bank0。 */
int cgracc_target_run_row_page_bank_async(uintptr_t base, uint32_t row,
                                          uint32_t cycles, uint32_t bank,
                                          uint32_t page);
int cgracc_target_wait(uintptr_t base);
/* 异步搬运：发起后立即返回，由 cgracc_target_dma_wait 收敛 */
int cgracc_target_upload_async(uintptr_t base, uint32_t spad_word,
                               const uint32_t *src, uint32_t words);
int cgracc_target_download_async(uintptr_t base, uint32_t spad_word,
                                 uint32_t *dst, uint32_t words);
int cgracc_target_dma_wait(uintptr_t base);
void cgracc_target_forget_prog(void);

/* 以下为虚拟原型专有 */
void gpcp_vp_reset(void);
uint64_t gpcp_vp_cycles(void);
uint32_t gpcp_vp_perf(uint32_t idx);
uint32_t gpcp_vp_errors(void);
uint32_t gpcp_vp_run_count(void);
void gpcp_vp_perf_clear(void);
void gpcp_vp_account_array(uint32_t cycles, uint32_t runs);
void gpcp_vp_dump(const char *path);      /* 64 计数器 + 每次 run 的周期 */

/* C-VPSTEP@1：co-sim 单拍步进的 C 包装（供 C/C++ tb 调用；语义见 Vp 同名方法）。
 * 未调用时对 array_run/array_begin 整跑与账本零影响。 */
void co_sim_begin(uint32_t page, uint32_t cycles, const uint64_t *prog,
                  uint32_t prog_words);
bool co_sim_step(void);
void co_sim_init_spad(uint32_t addr, uint32_t words, const uint32_t *data);
void co_sim_init_regs(const uint32_t rf[16][16], const uint32_t acc[16],
                      const uint32_t link[16]);
uint16_t co_sim_get_pe(int pe, uint32_t rf_out[16], uint32_t *acc,
                       uint32_t *link, uint32_t *flags);
void co_sim_get_spad(uint32_t addr, uint32_t words, uint32_t *out);
uint32_t co_sim_get_dma(uint64_t *done_cycle, uint32_t *starts,
                        uint32_t *beats);
/* VP trace 配置（C-VPTR@1 / C-TRACE@1）：mask 为 run,spad,dma 逗号列表（空=关）；
 * file 为 NULL 写 stderr；from/to 周期窗口（to==0 视为不限）。默认关零影响。 */
void gpcp_vp_trace_config(const char *mask, const char *file,
                          unsigned long long from, unsigned long long to);
/* per-kernel busy 归集（C-KBUSY@1）：设置当前 kernel 名（>63 字节截断，
 * NULL/空串 -> "__unattributed__"）；dump 追加 kernel_busy 行。 */
void gpcp_vp_enter_kernel(const char *name);
/* CPU 指令周期折算（查表路线）：dump 在 errors 行后追加
 * cpu_insn / cpu_cycles / calib_status 三行；总账 = CGRA 事务 + CPU 单行。 */
void gpcp_vp_set_ipc(double ipc);
void gpcp_vp_account_cpu(uint64_t insn);
void gpcp_vp_set_calib_status(const char *status);
/* offload 审计行：dump 追加 cpu_offload_insn / cpu_insn_effective。 */
void gpcp_vp_set_cpu_offload(uint64_t insn);
/* 异步/重叠（双页流水桩用） */
void gpcp_vp_dma_begin_write(uint32_t spad_word, const uint32_t *src, uint32_t words);
void gpcp_vp_dma_begin_read(uint32_t spad_word, uint32_t *dst, uint32_t words);
void gpcp_vp_dma_wait(void);
void gpcp_vp_array_begin(uint32_t row, uint32_t cycles, uint32_t bank, uint32_t page);
void gpcp_vp_array_wait(void);
uint64_t gpcp_vp_overlap_saved(void);
/* 跨 slot 软件流水打点（T13）：host 每 slot 末尾调用，纯 C 构建中为弱引用空操作。 */
void gpcp_vp_slot_mark(void);
int gpcp_vp_dma_busy_flag(void);
int gpcp_vp_array_busy_flag(void);

void gpcp_vp_set_axilite_write(double cycles);
void gpcp_vp_set_dma_per_word(double cycles);
void gpcp_vp_set_run_fixed(double cycles);
void gpcp_vp_set_dcache_flush(double cycles);
/* 主机 C 代码周期建模：0 = 不建模（默认）。由 am/vp 的 --host-cpr 设定。 */
void gpcp_vp_set_host_cycles_per_run(double cycles);

#ifdef __cplusplus
}
#endif

#endif /* GPCP_VP_H */
