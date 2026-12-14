/* GPCP 架构级虚拟原型：实现见 include/gpcp_vp.h 的语义约定。 */
#include "gpcp_vp.h"

#include <algorithm>
#include <cstring>
#include <cstdlib>

/* 配置合法性（C-CFG@1 failure semantics）：非法规模在编译期直接拦下。 */
static_assert(VP_SPAD_WORDS % VP_SPAD_BANKS == 0,
              "VP_SPAD_WORDS must be divisible by VP_SPAD_BANKS");
static_assert(VP_NPES == VP_NCOLS * VP_NCOLS,
              "VP_NPES must equal VP_NCOLS*VP_NCOLS");

namespace {
/* REG_LOOP_CTRL(0x7C) 的影子与本次 run 的循环位置。VP 是单例（g_vp），
 * 循环状态放在文件内，不新增 gpcp_vp.h 的公开接口。 */
struct LoopReg {
    uint32_t start = 0;   /* 循环体首行（相对本次 run 的起始行） */
    uint32_t end = 0;     /* 循环体末行（含） */
    uint32_t count = 0;   /* 额外重复次数，0 = 不循环 */
};
LoopReg  g_loop;
uint32_t g_loop_idx = 0;  /* 当前迭代号 = count - left，exec_cycle 用它平移 spad 地址 */

bool trace_hal_enabled() {
    static const bool on = std::getenv("GPCP_VP_TRACE") != nullptr;
    return on;
}
bool trace_imem_enabled() {
    static const bool on = std::getenv("GPCP_VP_TRACE_IMEM") != nullptr;
    return on;
}

#ifdef VP_FP32
/* fp32 数据通路辅助：32-bit 位型 <-> float，及与 rtl/cgra_f32/cgra_pkg.sv
 * 一致的 max/min（NaN -> 另一操作数；双零 -> +0 / -0）。 */
inline float f32_bits(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }
inline uint32_t f32_from(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
inline bool f32_isnan(uint32_t u) {
    return ((u >> 23) & 0xFFu) == 0xFFu && (u & 0x7FFFFFu) != 0u;
}
inline uint32_t f32_max(uint32_t ua, uint32_t ub) {
    if (f32_isnan(ua)) return ub;
    if (f32_isnan(ub)) return ua;
    if ((ua & 0x7FFFFFFFu) == 0u && (ub & 0x7FFFFFFFu) == 0u) return 0u;
    return (f32_bits(ua) > f32_bits(ub)) ? ua : ub;
}
inline uint32_t f32_min(uint32_t ua, uint32_t ub) {
    if (f32_isnan(ua)) return ub;
    if (f32_isnan(ub)) return ua;
    if ((ua & 0x7FFFFFFFu) == 0u && (ub & 0x7FFFFFFFu) == 0u) return 0x80000000u;
    return (f32_bits(ua) < f32_bits(ub)) ? ua : ub;
}
#endif
}

namespace gpcp {

Vp::Vp() { reset(); }

void Vp::reset() {
    cycle_ = 0;
    errors_ = 0;
    spad_mem_.fill(0);
    for (auto &b : imem_) b.fill(0);
    for (auto &p : pe_) p = PeState{};
    reg_ctrl_ = reg_status_ = reg_num_cycles_ = reg_cycle_cnt_ = 0;
    reg_dma_ctrl_ = reg_buf_page_ = reg_dma_page_ = 0;
    run_view_off_ = 0;
    reg_imem_bank_ = reg_imem_run_bank_ = reg_imem_rowoff_ = 0;
    reg_irq_status_ = reg_irq_enable_ = reg_win_status_ = 0;
    g_loop = LoopReg{};
    g_loop_idx = 0;
    rot_.fill(RotEnt{});
    rot_zc_ = 32;
    perf_.fill(0);
    runs_.clear();
    loaded_prog_ = nullptr;
    loaded_words_ = 0;
    dma_done_ = 0;
    array_done_ = 0;
    cpu_busy_ = 0;
    array_busy_total_ = 0;
    dma_busy_total_ = 0;
    cur_kernel_ = "__unattributed__";
    kb_array_.clear();
    kb_dma_.clear();
    kb_runs_.clear();
    axilite_busy_until_ = 0;
    spad_page_busy_until_.fill(0);
    bank_conflict_ = 0;
    port_conflict_ = 0;
    array_registered_ = false;
    dma_registered_ = false;
    events_ = std::priority_queue<Event, std::vector<Event>, EventGreater>();
    /* CPU 折算状态清零；ipc_ 是运行配置，跨 reset 保持（由 set_ipc 显式设定） */
    cpu_insn_ = 0;
    cpu_cycles_ = 0;
    cpu_offload_insn_ = 0;
    calib_status_ = "none";
    slot_marks_.clear();
    /* co-sim 步进会话清零（配置只来自 co_sim_begin，不跨 reset 保持）。 */
    cs_active_ = false;
    cs_page_ = cs_cycles_ = cs_cyc_ = cs_off_ = cs_loop_left_ = 0;
    cs_phys_ = 0;
    /* trace 运行态清零；mask/文件/窗口是运行配置，跨 reset 保持（如 ipc_）。 */
    trace_run_ = 0;
    trace_pending_.clear();
}

/* C-KBUSY@1：当前 kernel 名（>63 字节截断；空 -> __unattributed__）。 */
void Vp::enter_kernel(const std::string &name) {
    std::string k = name.substr(0u, 63u);
    if (k.empty()) k = "__unattributed__";
    cur_kernel_ = k;
}

/* 按 kernel 名升序（std::map 顺序）追加 kernel_busy 行；无归集则不输出。 */
void Vp::dump_kernel_busy(FILE *f) const {
    if (!f) return;
    for (const auto &kv : kb_array_) {
        const std::string &k = kv.first;
        uint64_t dma = 0;
        uint64_t runs = 0;
        auto it_dma = kb_dma_.find(k);
        if (it_dma != kb_dma_.end()) dma = it_dma->second;
        auto it_runs = kb_runs_.find(k);
        if (it_runs != kb_runs_.end()) runs = it_runs->second;
        std::fprintf(f, "kernel_busy %s %llu %llu %llu\n", k.c_str(),
                     static_cast<unsigned long long>(kv.second),
                     static_cast<unsigned long long>(dma),
                     static_cast<unsigned long long>(runs));
    }
}

/* 跨 slot 软件流水开关：与 host 侧 wl_phy.c 相同口径（流水开启即启用）。 */
bool Vp::cross_slot_pipe_enabled() const {
    static const bool on = [] {
        auto truthy = [](const char *e) { return e && e[0] && e[0] != '0'; };
        return truthy(std::getenv("WL_PHY_CGRA_PIPE")) ||
               truthy(std::getenv("WL_LDPC_PIPE"));
    }();
    return on;
}

/* 按事务的 CPU↔CGRA 重叠：CPU 每 slot 工作量与前一 slot 的 CGRA 墙钟跨度
 * 取 min 求和作为可隐藏量（跨 slot 软件流水的 (N-1) 个跨边界窗口）。 */
void Vp::apply_cross_slot_overlap() {
    const size_t n = slot_marks_.size();
    const double cpu_per =
        static_cast<double>(cpu_cycles_) / static_cast<double>(n);
    double hidden = 0.0;
    uint64_t prev = 0;
    for (size_t k = 0; k + 1 < n; ++k) {
        const uint64_t span = slot_marks_[k] - prev;
        prev = slot_marks_[k];
        hidden += std::min(cpu_per, static_cast<double>(span));
    }
    uint64_t hid = static_cast<uint64_t>(hidden + 0.5);
    if (hid > cpu_cycles_) hid = cpu_cycles_;
    const uint64_t add = cpu_cycles_ - hid;
    advance(static_cast<double>(add));
}

uint32_t Vp::sx16(uint32_t x) {
    uint16_t v = static_cast<uint16_t>(x & 0xFFFFu);
    return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(v)));
}

uint32_t Vp::spad_hash(uint32_t lb) {
    return (lb & 1u ? 14u : 0u) ^ (lb & 2u ? 25u : 0u) ^
           (lb & 4u ? 1u : 0u) ^ (lb & 8u ? 20u : 0u) ^
           (lb & 16u ? 11u : 0u);
}

uint32_t Vp::spad_swz(uint32_t lb, uint32_t lw) {
    return lw ^ spad_hash(lb);
}

uint32_t Vp::logical_index(uint32_t bank_and_word) {
    /* host 窗口：0xA000 + word*4；bit11:10=页(S2 页数 2->4)，bit9:5=逻辑 bank，bit4:0=字 */
    return bank_and_word & 0xFFFu;
}

void Vp::advance(double cpu_cycles) {
    if (cpu_cycles <= 0.0) return;
    const uint64_t n = static_cast<uint64_t>(cpu_cycles + 0.5);
    if (n == 0u) return;
    cycle_ += n;
    cpu_busy_ += n;
    const uint32_t v = static_cast<uint32_t>(std::min<uint64_t>(n, 0xFFFFFFFFull));
    perf_[P_CYCLES] += v;
    perf_[P_STATE_CPU] += v;
}

/* CPU 执行体占用 AXI-Lite 总线：与 DMA 争用端口时按序串行化。 */
void Vp::cpu_axilite(double cycles) {
    if (cycles <= 0.0) return;
    const uint64_t n = static_cast<uint64_t>(cycles + 0.5);
    if (n == 0u) return;
    const uint64_t start = std::max(cycle_, axilite_busy_until_);
    if (axilite_busy_until_ > cycle_) port_conflict_++;
    cycle_ = start + n;
    cpu_busy_ += n;
    axilite_busy_until_ = cycle_;
    const uint32_t v = static_cast<uint32_t>(std::min<uint64_t>(n, 0xFFFFFFFFull));
    perf_[P_CYCLES] += v;
    perf_[P_STATE_CPU] += v;
}

/* 最终墙钟：三执行体完成时刻的最大值。 */
double Vp::wall_clock() const {
    return static_cast<double>(std::max(cycle_, std::max(array_done_, dma_done_)));
}

uint64_t Vp::overlap_saved() const {
    const uint64_t wall = static_cast<uint64_t>(wall_clock());
    const uint64_t sum = cpu_busy_ + array_busy_total_ + dma_busy_total_;
    return sum > wall ? sum - wall : 0u;
}

void Vp::push_event(uint64_t when, uint32_t prio) {
    events_.push(Event{when, prio});
}

void Vp::drain_events() {
    while (!events_.empty() && events_.top().when <= cycle_)
        events_.pop();
}

/* DMA 执行体登记完成时刻（非阻塞）；write 时按 spad 页串行化。 */
uint64_t Vp::dma_start(uint32_t words, bool write, int spad_page) {
    const uint64_t busy = dma_busy_cycles(words);
    uint64_t start = std::max(cycle_, dma_done_);
    if (axilite_busy_until_ > start) {
        start = axilite_busy_until_;
        port_conflict_++;
    }
    if (write && spad_page >= 0 && spad_page < 2 &&
        spad_page_busy_until_[spad_page] > start) {
        start = spad_page_busy_until_[spad_page];
        bank_conflict_++;
    }
    dma_done_ = start + busy;
    dma_busy_total_ += busy;
    kb_dma_[cur_kernel_] += busy;
    if (write && spad_page >= 0 && spad_page < 2)
        spad_page_busy_until_[spad_page] = dma_done_;
    axilite_busy_until_ = dma_done_;
    dma_registered_ = true;
    push_event(dma_done_, 2);
    return dma_done_;
}

/* T24：主机在上一层阵列在飞时准备下一组异步事务（DMA 描述符/上传）的 CPU 拍。
 * 阵列忙碌窗口内的部分可与阵列并行，只把超出窗口的余量推进系统时间轴，
 * 窗口内隐藏量记入 overlap_saved（泛化 apply_cross_slot_overlap 到组边界）。 */
void Vp::advance_cpu_overlap(double cycles) {
    cpu_axilite(cycles);
}

void Vp::mmio_write(uint32_t off, uint32_t val) {
    cpu_axilite(cfg_.axilite_write_cycles);
    switch (off) {
    case 0x00: reg_ctrl_ = val; if (val & 2u) reg_status_ &= ~2u; break;
    case 0x04: reg_num_cycles_ = val; break;
    case 0x08: reg_cycle_cnt_ = val; break;
    case 0x10: case 0x14: case 0x18: case 0x1C: break;   /* DMA 描述符 */
    case 0x20: reg_buf_page_ = val & 3u; break;      /* S2：页数 2->4 */
    case 0x24: reg_dma_page_ = val & 3u; break;
    case 0x28: case 0x2C: break;                          /* stride / row */
    case 0x40: reg_irq_status_ &= ~val; break;            /* W1C */
    case 0x44: reg_irq_enable_ = val; break;
    case 0x48: case 0x4C: case 0x50: case 0x54: case 0x58: case 0x5C: break;
    case 0x64: break;
    case 0x68: if (val & 1u) clear_perf(); break;
    case 0x6C: rot_zc_ = val ? (val & 0x3Fu) : 32u; break;
    case 0x74:
        reg_imem_bank_ = val & 1u;
        reg_imem_rowoff_ = (val >> 4) & 0xFFFu;   /* 主机窗口装载行偏移（分块装 >256 行） */
        break;
    case 0x78: reg_imem_run_bank_ = val & 1u; break;
    case 0x7C: /* REG_LOOP_CTRL：[8:0]=start, [17:9]=end, [31:18]=count */
        g_loop.start = val & 0x1FFu;
        g_loop.end   = (val >> 9) & 0x1FFu;
        g_loop.count = (val >> 18) & 0x3FFFu;
        break;
    case 0x70: reg_win_status_ = val & 1u ? 0u : reg_win_status_; break;
    case 0x80: case 0x84: /* 旋转表在 register 页，见 cgra_top.sv */
        break;
    default:
        if (off >= 0xA000u && off < 0xA000u + kSpadWords * 4u) {
            uint32_t idx = logical_index((off - 0xA000u) >> 2);
            uint32_t page = (idx >> 10) & 3u;
            uint32_t lb = (idx >> 5) & 0x1Fu;
            uint32_t lw = idx & 0x1Fu;
            spad_mem_[(page << 10) | (spad_swz(lb, lw) << 5) | lb] = val;
        } else if (off >= 0x2000u && off < 0x2000u + kImemWords * 8u) {
            /* IMEM 槽宽 64 bit（C-ISA40@1，40 bit 指令）；AXI 每次 32 bit
             * 写低/高半边。主机窗口按 REG_IMEM_BANK[15:4] 的行偏移分块，
             * 与 RTL 一致（>256 行镜像不触碰 SPAD 窗口）。 */
            uint32_t byte = off - 0x2000u;
            uint32_t idx = reg_imem_rowoff_ + (byte >> 3);
            if (idx < kImemWords) {
                uint64_t v = static_cast<uint64_t>(val);
                if (byte & 4u)
                    imem_[reg_imem_bank_][idx] =
                        (imem_[reg_imem_bank_][idx] & 0xFFFFFFFFull) | (v << 32);
                else
                    imem_[reg_imem_bank_][idx] =
                        (imem_[reg_imem_bank_][idx] & ~0xFFFFFFFFull) | (v & 0xFFFFFFFFull);
            }
        }
        break;
    }
}

uint32_t Vp::mmio_read(uint32_t off) {
    cpu_axilite(cfg_.axilite_read_cycles);
    switch (off) {
    case 0x00: return (reg_status_ & 3u) | ((reg_cycle_cnt_ & 0xFFFFu) << 16);
    case 0x04: return reg_num_cycles_;
    case 0x08: return reg_cycle_cnt_;
    case 0x0C: return 0x47504331u;                 /* 'GPC1' */
    case 0x1C: return reg_dma_ctrl_;
    case 0x40: return reg_irq_status_;
    case 0x44: return reg_irq_enable_;
    case 0x58: return 2u;                           /* ring idle */
    case 0x60: return 0u;
    case 0x70: return reg_win_status_;
    case 0x74: return (reg_imem_rowoff_ << 4) | reg_imem_bank_;
    case 0x100: default:
        if (off >= 0x100u && off < 0x100u + kPerfN * 4u)
            return perf((off - 0x100u) >> 2);
        if (off >= 0xA000u && off < 0xA000u + kSpadWords * 4u) {
            uint32_t idx = logical_index((off - 0xA000u) >> 2);
            uint32_t page = (idx >> 10) & 3u;
            uint32_t lb = (idx >> 5) & 0x1Fu;
            uint32_t lw = idx & 0x1Fu;
            return spad_mem_[(page << 10) | (spad_swz(lb, lw) << 5) | lb];
        }
        if (off >= 0x2000u && off < 0x2000u + kImemWords * 8u) {
            uint32_t byte = off - 0x2000u;
            uint32_t idx = reg_imem_rowoff_ + (byte >> 3);
            if (idx >= kImemWords) return 0u;
            uint64_t w = imem_[reg_imem_bank_][idx];
            return (byte & 4u) ? static_cast<uint32_t>(w >> 32)
                               : static_cast<uint32_t>(w);
        }
        return 0u;
    }
}

void Vp::dcache_flush() {
    advance(cfg_.dcache_flush_cycles);
}

/* 32 KiB / 512 行、全片 4096 拍 → 8 拍/64B 行；按地址范围维护同一口径。
 * 逐层 DMA 的接收/发送缓冲只有 KB 级，全片失效会放大两个数量级。 */
static uint64_t dcache_range_cycles(const Timing &cfg, uint32_t words) {
    const uint64_t lines = (static_cast<uint64_t>(words) * 4u + 63u) / 64u;
    const double per_line = cfg.dcache_flush_cycles / 512.0;
    return static_cast<uint64_t>(per_line * static_cast<double>(lines) + 0.5);
}

void Vp::dcache_flush_range(uint32_t words) {
    advance(static_cast<double>(dcache_range_cycles(cfg_, words)));
}

void Vp::dcache_clean_range(uint32_t words) {
    advance(static_cast<double>(dcache_range_cycles(cfg_, words)));
}

void Vp::dma_transfer(uint32_t *dst, const uint32_t *src, uint32_t words,
                      bool to_imem, uint32_t imem_bank, uint32_t word_offset) {
    /* 6 个寄存器写 + start + 2 次轮询读 + clr done；这些是 CPU 配置时间 */
    cpu_axilite(9.0 * cfg_.axilite_write_cycles + 0.5 * cfg_.fence_cycles);
    const uint64_t busy = static_cast<uint64_t>(cfg_.dma_fixed_cycles +
                                                cfg_.dma_cycles_per_word * words + 0.5);
    dma_start(words, false, -1);
    dma_wait();
    perf_[P_DMA_BUSY] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    /* DMA 等待是 state_dma 的子集：按每块传输 2 拍 AXI 背压估计 */
    perf_[P_STATE_DMA_WAIT] += static_cast<uint32_t>(std::min<uint64_t>(2u, busy));
    perf_[P_DMA_STARTS]++;
    perf_[P_DMA_BEATS] += static_cast<uint32_t>((words + 1u) / 2u);
    reg_dma_ctrl_ = 2u;

    for (uint32_t i = 0; i < words; ++i) {
        uint32_t v = src ? src[i] : 0u;
        if (to_imem) {
            if (word_offset + i < kImemWords)
                imem_[imem_bank & 1u][word_offset + i] = static_cast<uint64_t>(v);
        } else if (dst) {
            dst[i] = v;
        }
    }
    reg_dma_ctrl_ = 0u;
}

int Vp::upload(uint32_t spad_word, const uint32_t *src, uint32_t words) {
    if (spad_word + words > kSpadWords) { errors_++; return 1; }
    if (!src) { errors_++; return 1; }

    if (words <= 16u) {
        /* 小传输：MMIO 写窗口，等价于真实 HAL 的 CGRACC_MMIO_UP_WORDS 路径 */
        for (uint32_t i = 0; i < words; ++i)
            mmio_write(0xA000u + (spad_word + i) * 4u, src[i]);
        fence();
        return 0;
    }

    /* 大传输：DMA 直接把数据写进 spad（真实 HAL 的 rt_dma_run 路径），
     * CPU 不逐字搬——只付一次 DMA 时间；DMA 读 CPU 内存前按范围 clean D$。 */
    dcache_clean_range(words);
    dma_spad_write(spad_word, src, words);
    return 0;
}

int Vp::download(uint32_t spad_word, uint32_t *dst, uint32_t words) {
    if (spad_word + words > kSpadWords || !dst) { errors_++; return 1; }

    if (words <= 128u) {
        /* 小输出：MMIO 读窗口（避开整片 D$ 失效） */
        fence();
        for (uint32_t i = 0; i < words; ++i)
            dst[i] = mmio_read(0xA000u + (spad_word + i) * 4u);
        return 0;
    }

    /* 大输出：DMA 从 spad 直读 RAM + 按范围失效接收缓冲（真实 HAL 路径）。 */
    dma_spad_read(spad_word, dst, words);
    dcache_flush_range(words);
    return 0;
}

int Vp::upload_2d(uint32_t spad_word, const uint32_t *src,
                  uint32_t row_words, uint32_t n_rows, uint32_t stride) {
    if (!src || row_words == 0u || n_rows == 0u || stride < row_words) {
        errors_++;
        return 1;
    }
    if (spad_word + (n_rows - 1u) * stride + row_words > kSpadWords) {
        errors_++;
        return 1;
    }
    const uint64_t eff = static_cast<uint64_t>(row_words) * n_rows;
    cpu_axilite(9.0 * cfg_.axilite_write_cycles + 0.5 * cfg_.fence_cycles);
    dcache_clean_range(n_rows * stride);
    const uint64_t busy = dma_busy_cycles(static_cast<uint32_t>(eff));
    dma_start(static_cast<uint32_t>(eff), true, static_cast<int>(spad_page_of(spad_word)));
    dma_wait();
    perf_[P_DMA_BUSY] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA_WAIT] += static_cast<uint32_t>(std::min<uint64_t>(2u, busy));
    perf_[P_DMA_STARTS]++;
    perf_[P_DMA_BEATS] += static_cast<uint32_t>((eff + 1u) / 2u);
    trace_dma("in", spad_word, static_cast<uint32_t>(eff));
    for (uint32_t r = 0; r < n_rows; ++r)
        for (uint32_t c = 0; c < row_words; ++c)
            spad_write_word(spad_word + r * stride + c, src[r * stride + c]);
    return 0;
}

int Vp::download_2d(uint32_t spad_word, uint32_t *dst,
                    uint32_t row_words, uint32_t n_rows, uint32_t stride) {
    if (!dst || row_words == 0u || n_rows == 0u || stride < row_words) {
        errors_++;
        return 1;
    }
    if (spad_word + (n_rows - 1u) * stride + row_words > kSpadWords) {
        errors_++;
        return 1;
    }
    const uint64_t eff = static_cast<uint64_t>(row_words) * n_rows;
    cpu_axilite(9.0 * cfg_.axilite_write_cycles + 0.5 * cfg_.fence_cycles);
    for (uint32_t r = 0; r < n_rows; ++r)
        for (uint32_t c = 0; c < row_words; ++c)
            dst[r * stride + c] = spad_read_word(spad_word + r * stride + c);
    const uint64_t busy = dma_busy_cycles(static_cast<uint32_t>(eff));
    dma_start(static_cast<uint32_t>(eff), false, -1);
    dma_wait();
    perf_[P_DMA_BUSY] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA_WAIT] += static_cast<uint32_t>(std::min<uint64_t>(2u, busy));
    perf_[P_DMA_STARTS]++;
    perf_[P_DMA_BEATS] += static_cast<uint32_t>((eff + 1u) / 2u);
    trace_dma("out", spad_word, static_cast<uint32_t>(eff));
    dcache_flush_range(n_rows * stride);
    return 0;
}

int Vp::upload_2d_async(uint32_t spad_word, const uint32_t *src,
                        uint32_t row_words, uint32_t n_rows, uint32_t stride) {
    if (!src || row_words == 0u || n_rows == 0u || stride < row_words) { errors_++; return 1; }
    if (spad_word + (n_rows - 1u) * stride + row_words > kSpadWords) { errors_++; return 1; }
    const uint64_t eff = static_cast<uint64_t>(row_words) * n_rows;
    advance_cpu_overlap(9.0 * cfg_.axilite_write_cycles + 0.5 * cfg_.fence_cycles);
    dcache_clean_range(n_rows * stride);
    for (uint32_t r = 0; r < n_rows; ++r)
        for (uint32_t c = 0; c < row_words; ++c)
            spad_write_word(spad_word + r * stride + c, src[r * stride + c]);
    const uint64_t busy = dma_busy_cycles(static_cast<uint32_t>(eff));
    dma_start(static_cast<uint32_t>(eff), true, static_cast<int>(spad_page_of(spad_word)));
    perf_[P_DMA_BUSY] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA_WAIT] += static_cast<uint32_t>(std::min<uint64_t>(2u, busy));
    perf_[P_DMA_STARTS]++;
    perf_[P_DMA_BEATS] += static_cast<uint32_t>((eff + 1u) / 2u);
    trace_dma("in", spad_word, static_cast<uint32_t>(eff));
    return 0;
}

int Vp::download_2d_async(uint32_t spad_word, uint32_t *dst,
                          uint32_t row_words, uint32_t n_rows, uint32_t stride) {
    if (!dst || row_words == 0u || n_rows == 0u || stride < row_words) { errors_++; return 1; }
    if (spad_word + (n_rows - 1u) * stride + row_words > kSpadWords) { errors_++; return 1; }
    const uint64_t eff = static_cast<uint64_t>(row_words) * n_rows;
    advance_cpu_overlap(9.0 * cfg_.axilite_write_cycles + 0.5 * cfg_.fence_cycles);
    for (uint32_t r = 0; r < n_rows; ++r)
        for (uint32_t c = 0; c < row_words; ++c)
            dst[r * stride + c] = spad_read_word(spad_word + r * stride + c);
    const uint64_t busy = dma_busy_cycles(static_cast<uint32_t>(eff));
    dma_start(static_cast<uint32_t>(eff), false, -1);
    perf_[P_DMA_BUSY] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA_WAIT] += static_cast<uint32_t>(std::min<uint64_t>(2u, busy));
    perf_[P_DMA_STARTS]++;
    perf_[P_DMA_BEATS] += static_cast<uint32_t>((eff + 1u) / 2u);
    trace_dma("out", spad_word, static_cast<uint32_t>(eff));
    dcache_flush_range(n_rows * stride);
    return 0;
}

/* ---------------- 异步事务（建模 CPU/DMA/阵列重叠） ---------------- */

uint64_t Vp::dma_busy_cycles(uint32_t words) const {
    return static_cast<uint64_t>(cfg_.dma_fixed_cycles +
                                 cfg_.dma_cycles_per_word * words + 0.5);
}

void Vp::spad_write_word(uint32_t logical, uint32_t val) {
    if (logical >= kSpadWords) { errors_++; return; }
    uint32_t page = (logical >> 10) & 3u;
    uint32_t lb = (logical >> 5) & 0x1Fu;
    uint32_t lw = logical & 0x1Fu;
    spad_mem_[(page << 10) | (spad_swz(lb, lw) << 5) | lb] = val;
}

uint32_t Vp::spad_read_word(uint32_t logical) const {
    if (logical >= kSpadWords) return 0u;
    uint32_t page = (logical >> 10) & 3u;
    uint32_t lb = (logical >> 5) & 0x1Fu;
    uint32_t lw = logical & 0x1Fu;
    return spad_mem_[(page << 10) | (spad_swz(lb, lw) << 5) | lb];
}

void Vp::dma_begin_write(uint32_t spad_word, const uint32_t *src, uint32_t words) {
    /* 配置时间（CPU 侧）：上一层阵列在飞时可与阵列重叠（T24），只付余量。
     * 传输时间记到完成时刻，亦可与阵列重叠。 */
    advance_cpu_overlap(9.0 * cfg_.axilite_write_cycles);
    for (uint32_t i = 0; i < words; ++i) spad_write_word(spad_word + i, src[i]);

    uint64_t busy = dma_busy_cycles(words);
    dma_start(words, true, static_cast<int>(spad_page_of(spad_word)));
    trace_dma("in", spad_word, words);
    perf_[P_DMA_STARTS]++;
    perf_[P_DMA_BEATS] += (words + 1u) / 2u;
    perf_[P_DMA_BUSY] += static_cast<uint32_t>(busy);   /* 真实忙碌时长 */
}

void Vp::dma_begin_read(uint32_t spad_word, uint32_t *dst, uint32_t words) {
    advance_cpu_overlap(9.0 * cfg_.axilite_write_cycles);
    for (uint32_t i = 0; i < words; ++i) dst[i] = spad_read_word(spad_word + i);

    uint64_t busy = dma_busy_cycles(words);
    dma_start(words, false, -1);
    trace_dma("out", spad_word, words);
    perf_[P_DMA_STARTS]++;
    perf_[P_DMA_BEATS] += (words + 1u) / 2u;
    perf_[P_DMA_BUSY] += static_cast<uint32_t>(busy);
}

/* wait 语义：只阻塞 CPU 执行体到 DMA 完成时刻，不影响阵列执行体。 */
void Vp::dma_wait() {
    if (!dma_registered_) { errors_++; return; }
    if (dma_done_ > cycle_) cycle_ = dma_done_;
    drain_events();
}

void Vp::array_begin(uint32_t row, uint32_t cycles, uint32_t bank, uint32_t page) {
    if (cycles == 0u || cycles > kMaxRunCycles) { errors_++; return; }
    const uint64_t st0_ab = st_commits_;
    account_host_run();                          /* 主机 C 代码周期（异步路径） */
    /* 同上：PE 状态跨 run 保持（与 RTL 一致），仅 reset() 清零。 */
    /* 硬件循环（C-LOOP-REG@1）：与 array_run 同口径展开回跳，使异步发起
     * （run_row_page(_async)）也能执行 LDPC 层 hw-loop 微码。回跳那一拍也
     * 视为一个物理拍，故一次 array 的物理拍数 = cycles + 回跳次数。
     * count==0 时 off 逐拍递增、循环体只跑一遍，与原单段 for c<cycles 逐字等价。 */
    uint32_t loop_left = g_loop.count;
    uint32_t cyc = 0;
    uint32_t off = 0;
    uint64_t phys = 0;
    uint32_t physical = 0;
    /* 回跳拍不推进 cyc，最多 cycles*(count+1) 个物理拍；+16 是收尾余量 */
    const uint64_t max_phys = static_cast<uint64_t>(cycles) *
                                  (static_cast<uint64_t>(g_loop.count) + 1u) + 16u;
    trace_run_begin(page, cycles);
    while (true) {
        g_loop_idx = g_loop.count - loop_left;
        trace_cycle_off_ = off;
        exec_cycle(row + off, 0u, bank, page);
        physical++;
        if (loop_left != 0u && off == g_loop.end) {
            off = g_loop.start;
            cyc = g_loop.start;
            loop_left--;
        } else if (cyc == cycles - 1u) {
            break;
        } else {
            cyc++;
            off = cyc;
        }
        if (++phys > max_phys) { errors_++; break; }
    }
    trace_run_end(page);
    perf_[P_ARRAY_BUSY] += physical;
    perf_[P_ARRAY_RUNS]++;
    /* 防静默 no-op：跑了 cycles>0 的整段微码却无任何 spad st 提交，说明该内核
     * 未实际写回（典型如 IMEM 越界致程序空跑），与"运行了却没进计数"同型。
     * 记 errors 使其显式失败，避免静默产出错误数据。 */
    if (cycles > 0u && st_commits_ == st0_ab) {
        errors_++;
        if (trace_hal_enabled())
            std::fprintf(stderr, "ARRAY NO-OP row=%u cyc=%u bank=%u\n", row, cycles, bank);
    }

    const uint32_t pidx = page & 1u;
    uint64_t start = std::max(cycle_, array_done_);
    /* DMA 写同页 P 与阵列读/写同页 P 重叠：后到者抬到先进者完成，计 bank_conflict。 */
    if (spad_page_busy_until_[pidx] > start) {
        start = spad_page_busy_until_[pidx];
        bank_conflict_++;
    }
    const uint64_t busy = static_cast<uint64_t>(cfg_.run_fixed_cycles + 0.5) +
                          static_cast<uint64_t>(physical * cfg_.array_cycles_per_slot + 0.5);
    array_done_ = start + busy;
    array_busy_total_ += busy;
    kb_array_[cur_kernel_] += busy;
    kb_runs_[cur_kernel_]++;
    spad_page_busy_until_[pidx] = array_done_;
    array_registered_ = true;
    push_event(array_done_, 1);
}

/* wait 语义：只阻塞 CPU 执行体到阵列完成时刻，不影响 DMA 执行体。 */
void Vp::array_wait() {
    if (!array_registered_) { errors_++; return; }
    if (array_done_ > cycle_) cycle_ = array_done_;
    drain_events();
}

/* DMA 直接读写 spad（真实 HAL 的 rt_dma_run 路径）：
 * 只付一次 DMA 时间（固定开销 + 0.70 拍/字），CPU 不逐字搬。 */
void Vp::dma_spad_write(uint32_t spad_word, const uint32_t *src, uint32_t words) {
    const uint64_t busy = static_cast<uint64_t>(cfg_.dma_fixed_cycles +
                                                cfg_.dma_cycles_per_word * words + 0.5);
    cpu_axilite(9.0 * cfg_.axilite_write_cycles + 0.5 * cfg_.fence_cycles);
    dma_start(words, true, static_cast<int>(spad_page_of(spad_word)));
    trace_dma("in", spad_word, words);
    dma_wait();
    perf_[P_DMA_BUSY] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA_WAIT] += static_cast<uint32_t>(std::min<uint64_t>(2u, busy));
    perf_[P_DMA_STARTS]++;
    perf_[P_DMA_BEATS] += static_cast<uint32_t>((words + 1u) / 2u);

    for (uint32_t i = 0; i < words; ++i) {
        uint32_t logical = spad_word + i;
        uint32_t page = (logical >> 10) & 3u;
        uint32_t lb = (logical >> 5) & 0x1Fu;
        uint32_t lw = logical & 0x1Fu;
        spad_mem_[(page << 10) | (spad_swz(lb, lw) << 5) | lb] = src[i];
    }
}

void Vp::dma_spad_read(uint32_t spad_word, uint32_t *dst, uint32_t words) {
    const uint64_t busy = static_cast<uint64_t>(cfg_.dma_fixed_cycles +
                                                cfg_.dma_cycles_per_word * words + 0.5);
    cpu_axilite(9.0 * cfg_.axilite_write_cycles + 0.5 * cfg_.fence_cycles);
    dma_start(words, false, -1);
    trace_dma("out", spad_word, words);
    dma_wait();
    perf_[P_DMA_BUSY] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA_WAIT] += static_cast<uint32_t>(std::min<uint64_t>(2u, busy));
    perf_[P_DMA_STARTS]++;
    perf_[P_DMA_BEATS] += static_cast<uint32_t>((words + 1u) / 2u);

    for (uint32_t i = 0; i < words; ++i) {
        uint32_t logical = spad_word + i;
        uint32_t page = (logical >> 10) & 3u;
        uint32_t lb = (logical >> 5) & 0x1Fu;
        uint32_t lw = logical & 0x1Fu;
        dst[i] = spad_mem_[(page << 10) | (spad_swz(lb, lw) << 5) | lb];
    }
}

int Vp::imem_load(const uint64_t *prog, uint32_t words, uint32_t word_offset,
                  uint32_t bank) {
    if (!prog || words == 0u || word_offset + words > kImemWords) {
        if (trace_imem_enabled())
            std::fprintf(stderr, "imem_load FAIL off=%u words=%u bank=%u\n",
                         word_offset, words, bank);
        errors_++;
        return 1;
    }
    if (bank != reg_imem_bank_) mmio_write(0x74u, bank & 1u);

    if (trace_imem_enabled())
        std::fprintf(stderr, "imem_load %u\n", words);

    /* 40 bit 指令按 64 bit 槽直接装载（与真实 HAL/DMA 的 prog 宽度一致）。 */
    cpu_axilite(9.0 * cfg_.axilite_write_cycles + 0.5 * cfg_.fence_cycles);
    const uint64_t busy = dma_busy_cycles(words);
    dma_start(words, false, -1);
    dma_wait();
    perf_[P_DMA_BUSY] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA] += static_cast<uint32_t>(std::min<uint64_t>(busy, 0xFFFFFFFFull));
    perf_[P_STATE_DMA_WAIT] += static_cast<uint32_t>(std::min<uint64_t>(2u, busy));
    perf_[P_DMA_STARTS]++;
    perf_[P_DMA_BEATS] += static_cast<uint32_t>((words + 1u) / 2u);
    for (uint32_t i = 0; i < words; ++i)
#ifdef VP_FP32
        imem_[bank & 1u][word_offset + i] = prog[i] & 0x7FFFFFFFFull;   /* fp32: 35 位指令（op 5-bit，含 DIV=16） */
#else
        imem_[bank & 1u][word_offset + i] = prog[i] & 0x3FFFFFFFFull;   /* L2: 34 位指令 */
#endif
    return 0;
}

void Vp::count_inst(uint32_t op) {
    perf_[P_INST_ISSUED]++;
    switch (op) {
    case 0:  perf_[P_INST_NOP]++; break;
    case 5:  perf_[P_INST_MAC]++; break;
    case 4:  perf_[P_INST_MUL]++; break;
    case 14: perf_[P_INST_LD]++; perf_[P_SPAD_READ]++; break;
    case 15: perf_[P_INST_ST]++; perf_[P_SPAD_WRITE]++; break;
    default: perf_[P_INST_ALU]++; break;
    }
}

void Vp::exec_cycle(uint32_t row, uint32_t cycle, uint32_t bank, uint32_t page) {
    /* PE 访存 page 由地址 bit10 决定，exec_cycle 的 page 入参不再参与 LD/ST 寻址。 */
    (void)page;
    /* 本拍访存请求最多 kNPES 个，按请求表记录并用 O(kNPES²) 判冲突。
     * 旧实现每拍初始化 4 个 spad 全字（2048）数组，热点内核（42 层 LDPC
     * 硬件循环）下约 8192 次写/拍，主导仿真时间；请求表保持同一语义。 */
    std::array<uint32_t, kNPES> rd_q_phys{};
    std::array<uint32_t, kNPES> rd_q_word{};
    std::array<uint32_t, kNPES> wr_q_phys{};
    std::array<uint32_t, kNPES> wr_q_word{};
    uint32_t rd_n = 0, wr_n = 0;

    std::array<uint32_t, kNPES> st_values{};
    std::array<uint32_t, kNPES> st_addrs{};
    std::array<uint32_t, kNPES> st_logical{};
    std::array<uint8_t, kNPES> st_valid{};
    /* RTL 的 1R1W spad 是「仲裁 + 广播」：同一物理 bank 只选一个读地址，
     * 所有请求该 bank 的 PE 都拿到该地址的数据（cgra_array.sv:536-538）。
     * 旧模型让每个 PE 各读自己的 phys，冲突时数值与 RTL 不符。 */
    std::array<uint32_t, kNPES> ld_phys{};
    std::array<uint8_t, kNPES> ld_req{};
    std::array<uint32_t, kNPES> ld_dst{};
    std::array<uint32_t, kNPES> ld_logical{};

    for (uint32_t u = 0; u < kNPES; ++u) {
        /* IMEM 一行 = 16 个 32-bit 字（一个 cycle 的全部 PE 指令）。
         * HAL 的 row = word_offset / PES，正好等于 IMEM 行号。 */
        uint32_t idx = (row + cycle) * kNPES + u;
        uint64_t w = idx < kImemWords ? imem_[bank & 1u][idx] : 0ull;
        PeState &p = pe_[u];
        p.nr = p.r;
        p.nlink = p.link;
        p.nacc = p.acc;
        if (w == 0ull) {
            perf_[P_INST_NOP]++;
            perf_[P_INST_ISSUED]++;
            continue;
        }

        /* C-ISA40@1（cgra_pkg.sv）：op@[33:30] sa@[29:25] sb@[24:20]
         * dst@[19:16] imm@[15:0]，各字段 4/5/5/4/16 位。 */
        #ifdef VP_FP32
        uint32_t op = static_cast<uint32_t>((w >> 30) & 0x1Fu);   /* fp32: op 5-bit（含 DIV=16） */
#else
        uint32_t op = static_cast<uint32_t>((w >> 30) & 0xFu);
#endif
        uint32_t sa = static_cast<uint32_t>((w >> 25) & 0x1Fu);
        uint32_t sb = static_cast<uint32_t>((w >> 20) & 0x1Fu);
        uint32_t dst = static_cast<uint32_t>((w >> 16) & 0xFu);
        uint32_t imm = static_cast<uint32_t>(w & 0xFFFFu);
        count_inst(op);
        /* 与 cgra_array.sv:260-264 一致：非 NOP 记活跃，MAC/MACL 记 MAC */
        perf_[P_PE_ACTIVE0 + u]++;
        if (op == 5u || op == 13u) perf_[P_PE_MAC0 + u]++;

        auto src = [&](uint32_t sel) -> uint32_t {
            /* 5 位选择器：0..15 = r0..r15；16..19 邻居；20 zero；
             * 21 imm(sext16)；22 acc；23 link；24..31 读 0。 */
            if (sel < 16u) return p.r[sel];
            switch (sel) {
            case 16: return u >= kNCols ? pe_[u - kNCols].link : 0u;      /* N */
            case 17: return (u % kNCols) < kNCols - 1 ? pe_[u + 1].link : 0u; /* E */
            case 18: return u + kNCols < kNPES ? pe_[u + kNCols].link : 0u;   /* S */
            case 19: return (u % kNCols) > 0 ? pe_[u - 1].link : 0u;      /* W */
            case 20: return 0u;
            case 21: return sx16(imm);
            case 22: return static_cast<uint32_t>(p.acc);
            case 23: return p.link;
            default: return 0u;
            }
        };

        uint32_t a = src(sa), b = src(sb);
        uint32_t prod = sx16(a) * sx16(b);
#ifdef VP_FP32
        const float fa = f32_bits(a);
        const float fb = f32_bits(b);
        const float facc = f32_bits(static_cast<uint32_t>(p.acc));
#endif
        bool wr = false, acc_wr = false, link_wr = false;
        uint32_t v = 0u, acc_nxt = static_cast<uint32_t>(p.acc),
                 link_nxt = p.link;

        switch (op) {
        case 1:  v = a; wr = true; break;
        #ifdef VP_FP32
        case 2:  v = f32_from(fa + fb); wr = true; break;
        case 3:  v = f32_from(fa - fb); wr = true; break;
        case 4:  v = f32_from(fa * fb); wr = true; break;
        case 16: v = f32_from(fa / fb); wr = true; break;
#else
        case 2:  v = static_cast<uint32_t>(static_cast<int32_t>(a) + static_cast<int32_t>(b)); wr = true; break;
        case 3:  v = static_cast<uint32_t>(static_cast<int32_t>(a) - static_cast<int32_t>(b)); wr = true; break;
        case 4:  v = prod; wr = true; break;
#endif
        case 7:  v = static_cast<uint32_t>(static_cast<int32_t>(a) >> (imm & 0x1Fu)); wr = true; break;
        case 8:  v = a << (imm & 0x1Fu); wr = true; break;
        case 9:  v = a & b; wr = true; break;
        case 10: v = a ^ b; wr = true; break;
        #ifdef VP_FP32
        case 11: v = f32_max(a, b); wr = true; break;
        case 12: v = f32_min(a, b); wr = true; break;
#else
        case 11: v = static_cast<int32_t>(a) > static_cast<int32_t>(b) ? a : b; wr = true; break;
        case 12: v = static_cast<int32_t>(a) < static_cast<int32_t>(b) ? a : b; wr = true; break;
#endif
#ifdef VP_FP32
        case 5:  acc_wr = true; acc_nxt = f32_from(facc + fa * fb); break;
        case 13: acc_wr = true; acc_nxt = f32_from(facc + fa * fb);
                 link_wr = true; link_nxt = acc_nxt; break;
#else
        case 5:  acc_wr = true; acc_nxt = static_cast<uint32_t>(static_cast<int32_t>(p.acc) + static_cast<int32_t>(prod)); break;
        case 13: acc_wr = true; acc_nxt = static_cast<uint32_t>(static_cast<int32_t>(p.acc) + static_cast<int32_t>(prod));
                 link_wr = true; link_nxt = acc_nxt; break;
#endif
        case 6:  acc_wr = true; acc_nxt = a; link_wr = true; link_nxt = a; break;
        case 14: case 15: {
            bool rot = (imm & 0x8000u) != 0u;
            /* imm[13] IND：间接寻址，地址取操作数低 11 位（LD=操作数A，ST=操作数B），
             * 优先于 imm[14] loop-idx；imm[13]=0 时维持原 imm[14]/imm[10:0] 逻辑。 */
            uint32_t addr = ((imm & 0x2000u) != 0u)
                                ? (((op == 14u) ? a : b) & 0x7FFu)
                                : (((imm & 0x4000u) != 0u)
                                       ? (((imm & 0x7FFu) + g_loop_idx) & 0x7FFu)
                                       : (imm & 0x7FFu));
            uint32_t lb = (addr >> 5) & 0x1Fu;
            uint32_t lw = addr & 0x1Fu;
            const RotEnt &re = rot_[lb];
            if (rot && re.rd) {
                uint32_t z = rot_zc_ ? rot_zc_ : 32u;
                uint32_t s = (lw + re.rd) % z;
                lw = s;
            }
            if (rot && re.wr) {
                uint32_t z = rot_zc_ ? rot_zc_ : 32u;
                lw = (lw + re.wr) % z;
            }
            /* 路径B：阵列运行视图基址 = {view, 逻辑地址}；view 0/1 -> spad 基址 +0/+2048(page0/1 vs 2/3)。 */
            uint32_t a2 = addr + run_view_off_;
            uint32_t pg = (a2 >> 10) & 3u;
            uint32_t phys = ((pg & 3u) << 10) | (spad_swz(lb, lw) << 5) | lb;
            /* trace 的逻辑地址与 RTL pe_r/waddr_eff[9:0] 同口径：bank 用逻辑值，
             * word 用旋转后的有效值（page 位保留在 addr 高位，输出时单列）。 */
            uint32_t laddr = (a2 & ~0x3FFu) | ((lb & 0x1Fu) << 5) | (lw & 0x1Fu);
            if (op == 14) {
                if (!(rot && re.invalid)) {
                    /* 具体读值在 PE 循环后按 bank 仲裁 + 广播决定 */
                    ld_req[u] = 1u;
                    ld_phys[u] = phys;
                    ld_dst[u] = dst;
                    ld_logical[u] = laddr;
                    wr = true;
                    if (rd_n < kNPES) {
                        rd_q_phys[rd_n] = phys;
                        rd_q_word[rd_n] = lb;
                        rd_n++;
                    }
                }
            } else {
                if (!(rot && re.keep)) {
                    st_valid[u] = 1u;
                    st_addrs[u] = phys;
                    st_logical[u] = laddr;
                    st_values[u] = a;
                    if (wr_n < kNPES) {
                        wr_q_phys[wr_n] = phys;
                        wr_q_word[wr_n] = lb;
                        wr_n++;
                    }
                }
            }
            break;
        }
        default: break;
        }
        if (wr) { p.nr[dst] = v; link_wr = true; link_nxt = v; }
        if (acc_wr) p.nacc = static_cast<int32_t>(acc_nxt);
        if (link_wr) p.nlink = link_nxt;
    }

    /* 1R1W 读口仲裁：同一物理 bank 按 PE 索引升序选唯一读地址，
     * 所有请求该 bank 的 PE 广播读到赢家地址（cgra_array.sv:350-364, 536-538）。
     * 这样冲突场景的数值与真 RTL 一致；无冲突时退化为每个 PE 读自己。 */
    for (uint32_t u = 0; u < kNPES; ++u) {
        if (!ld_req[u]) continue;
        uint32_t b = (ld_phys[u] >> 5) & 0x3Fu;
        uint32_t win = ld_phys[u];
        for (uint32_t v = 0; v < u; ++v) {
            if (ld_req[v] && (((ld_phys[v] >> 5) & 0x3Fu) == b)) {
                win = ld_phys[v];
                break;
            }
        }
        uint32_t rd = spad_mem_[win];
        pe_[u].nr[ld_dst[u]] = rd;
        /* 与 cgra_pe.sv 一致：LD 写寄存器的同时写 link，邻居下一拍可见 */
        pe_[u].nlink = rd;
        /* LD 提交（含冲突广播后的读值）即一条 spad_rd，与 RTL 每拍每 PE 一条同口径。 */
        if ((trace_mask_ & kTraceSpad) != 0u)
            trace_pending_.push_back(TraceSpadRec{
                trace_run_start_cyc_ + trace_cycle_off_, u, ld_logical[u], rd, true});
        if (trace_hal_enabled() && win >= 1024u && cycle < 2u)
            std::fprintf(stderr, "LD c%u pe%u phys=%u -> %u (arb win=%u)\n",
                         cycle, u, ld_phys[u], rd, win);
    }

    /* 1R1W：同一物理 bank 上不同字 >1 个读/写请求即超预算。
     * 每个 unique phys 最多记一次 bank 冲突；word 冲突取该 phys 的
     * 首个读/写字的原判据（与旧的 2048 字数组口径逐字等价）。 */
    for (uint32_t i = 0; i < rd_n; ++i) {
        bool first = true;
        for (uint32_t j = 0; j < i; ++j)
            if (rd_q_phys[j] == rd_q_phys[i]) { first = false; break; }
        if (!first) continue;
        uint32_t rcnt = 0, wcnt = 0, wfirst = 0;
        for (uint32_t j = 0; j < rd_n; ++j)
            if (rd_q_phys[j] == rd_q_phys[i]) rcnt++;
        for (uint32_t j = 0; j < wr_n; ++j)
            if (wr_q_phys[j] == rd_q_phys[i]) {
                if (wcnt == 0) wfirst = wr_q_word[j];
                wcnt++;
            }
        if (rcnt > 1) perf_[P_SPAD_BANK_CONFLICT]++;
        if (wcnt > 1 && wfirst == rd_q_word[i])
            perf_[P_SPAD_WORD_CONFLICT]++;
    }
    for (uint32_t i = 0; i < wr_n; ++i) {
        bool first = true;
        for (uint32_t j = 0; j < i; ++j)
            if (wr_q_phys[j] == wr_q_phys[i]) { first = false; break; }
        if (!first) continue;
        uint32_t wcnt = 0;
        for (uint32_t j = 0; j < wr_n; ++j)
            if (wr_q_phys[j] == wr_q_phys[i]) wcnt++;
        if (wcnt > 1) perf_[P_SPAD_BANK_CONFLICT]++;
    }

    /* 下一拍可见：统一提交寄存器/acc/link/store */
    for (uint32_t u = 0; u < kNPES; ++u) {
        PeState &p = pe_[u];
        p.r = p.nr;
        p.link = p.nlink;
        p.acc = p.nacc;
        if (st_valid[u]) {
            /* 写口同样按 bank 仲裁（cgra_array.sv:406-425）：低索引 PE 赢，
             * 同 bank 的其余写丢弃；无冲突时行为不变。 */
            uint32_t b = (st_addrs[u] >> 5) & 0x3Fu;
            bool win = true;
            for (uint32_t v = 0; v < u; ++v) {
                if (st_valid[v] && (((st_addrs[v] >> 5) & 0x3Fu) == b)) {
                    win = false;
                    break;
                }
            }
            if (win) {
                if (trace_hal_enabled() && st_addrs[u] >= 1024u)
                    std::fprintf(stderr, "ST phys=%u <- %u\n", st_addrs[u], st_values[u]);
                spad_mem_[st_addrs[u]] = st_values[u];
                st_commits_++;
                if ((trace_mask_ & kTraceSpad) != 0u)
                    trace_pending_.push_back(TraceSpadRec{
                        trace_run_start_cyc_ + trace_cycle_off_, u, st_logical[u],
                        st_values[u], false});
            }
        }
    }

    /* C-RFTRACE@1 / C-VPRF@1：每拍每 PE 输出执行后寄存器堆 rf[0..15]，
     * toff = 本 run 内拍号（对齐键）；mask rf 默认关，不打乱既有账本。 */
    if ((trace_mask_ & kTraceRf) != 0u &&
        trace_in_window(trace_run_start_cyc_ + trace_cycle_off_)) {
        char line[512];
        for (uint32_t u = 0; u < kNPES; ++u) {
            int n = std::snprintf(line, sizeof(line),
                                  "TRACE kind=rf run=%llu toff=%u pe=%u",
                                  static_cast<unsigned long long>(trace_run_),
                                  trace_cycle_off_, u);
            for (uint32_t k = 0; k < kRegs; ++k) {
                if (n < 0 || static_cast<size_t>(n) >= sizeof(line)) break;
                n += std::snprintf(line + n, sizeof(line) - static_cast<size_t>(n),
                                   " r%u=0x%08x", k, pe_[u].r[k]);
            }
            std::fprintf(trace_out(), "%s\n", line);
        }
    }
}

/* ---------------- C-VPTR@1 / C-TRACE@1：同格式 trace ---------------- */

void Vp::trace_configure(const char *mask, const char *file,
                         uint64_t from, uint64_t to) {
    uint32_t bits = 0u;
    if (mask) {
        const char *p = mask;
        while (*p) {
            while (*p == ',' || *p == ' ' || *p == '\t') ++p;
            const char *q = p;
            while (*q && *q != ',' && *q != ' ' && *q != '\t') ++q;
            const size_t len = static_cast<size_t>(q - p);
            auto eq = [&](const char *s) {
                return std::strlen(s) == len && std::strncmp(p, s, len) == 0;
            };
            if (eq("run")) bits |= kTraceRun;
            else if (eq("spad")) bits |= kTraceSpad;
            else if (eq("dma")) bits |= kTraceDma;
            else if (eq("rf")) bits |= kTraceRf;
            else if (eq("reg")) bits |= kTraceReg;
            else if (eq("commit")) bits |= kTraceCommit;
            p = q;
        }
    }
    if (trace_fp_ && trace_fp_owned_) std::fclose(trace_fp_);
    trace_fp_ = nullptr;
    trace_fp_owned_ = false;
    trace_mask_ = bits;
    trace_from_ = from;
    trace_to_ = (to == 0ull) ? ~0ull : to;
    trace_run_ = 0;
    trace_pending_.clear();
    if (bits == 0u) return;                    /* 关：不建文件，零输出 */
    if (file && file[0]) {
        FILE *f = std::fopen(file, "w");
        if (f) { trace_fp_ = f; trace_fp_owned_ = true; }
    }
}

void Vp::trace_run_begin(uint32_t page, uint32_t cycles) {
    if (trace_mask_ == 0u) return;
    const uint64_t cyc = static_cast<uint64_t>(cycle_);
    /* spad 事件的 cyc 基准（即使只开了 spad 位也要记），本 run 起始周期。 */
    trace_run_start_cyc_ = cyc;
    trace_cycle_off_ = 0u;
    trace_pending_.clear();
    if (!(trace_mask_ & kTraceRun) || !trace_in_window(cyc)) return;
    std::fprintf(trace_out(),
                 "TRACE kind=run_begin cyc=%llu run=%llu page=%u cycles=%u\n",
                 static_cast<unsigned long long>(cyc),
                 static_cast<unsigned long long>(trace_run_), page, cycles);
}

void Vp::trace_run_end(uint32_t page) {
    if (trace_mask_ == 0u) return;
    const uint64_t cyc = static_cast<uint64_t>(cycle_);
    /* C-VPSEQ@1：本 run 的 spad 事件必须先于 run_end 输出，按 cyc 升序、
     * 同 cyc 按 PE 升序；同 (cyc,pe) 只有一条（LD 或 ST），stable 保持
     * rd/wr 发生先后。addr 输出 page 相对逻辑字，page 单独给。 */
    if ((trace_mask_ & kTraceSpad) != 0u) {
        std::stable_sort(trace_pending_.begin(), trace_pending_.end(),
                         [](const TraceSpadRec &a, const TraceSpadRec &b) {
                             if (a.cyc != b.cyc) return a.cyc < b.cyc;
                             return a.pe < b.pe;
                         });
        for (const TraceSpadRec &e : trace_pending_) {
            if (!trace_in_window(e.cyc)) continue;
            std::fprintf(trace_out(),
                         "TRACE kind=spad_%s cyc=%llu run=%llu page=%u "
                         "pe=%u addr=%u data=0x%08x\n",
                         e.is_rd ? "rd" : "wr",
                         static_cast<unsigned long long>(e.cyc),
                         static_cast<unsigned long long>(trace_run_),
                         (e.addr >> 10) & 3u, e.pe, e.addr & 0x3FFu, e.data);
        }
    }
    if ((trace_mask_ & kTraceRun) && trace_in_window(cyc)) {
        std::fprintf(trace_out(),
                     "TRACE kind=run_end cyc=%llu run=%llu page=%u\n",
                     static_cast<unsigned long long>(cyc),
                     static_cast<unsigned long long>(trace_run_), page);
    }
    trace_pending_.clear();
    trace_run_++;
}

void Vp::trace_dma(const char *dir, uint32_t addr, uint32_t nwords) {
    if (!(trace_mask_ & kTraceDma)) return;
    const uint64_t cyc = static_cast<uint64_t>(cycle_);
    if (!trace_in_window(cyc)) return;
    std::fprintf(trace_out(),
                 "TRACE kind=dma cyc=%llu run=%llu dir=%s addr=%u nwords=%u\n",
                 static_cast<unsigned long long>(cyc),
                 static_cast<unsigned long long>(trace_run_), dir, addr, nwords);
}

int Vp::array_run(uint32_t row, uint32_t cycles, uint32_t bank, uint32_t page) {
    if (cycles == 0u || cycles > kMaxRunCycles) { errors_++; return 1; }
    const uint64_t st0_ar = st_commits_;
    if ((uint64_t)(row + cycles) * kNPES > kImemWords) {
        if (trace_imem_enabled())
            std::fprintf(stderr, "run FAIL row=%u cycles=%u bank=%u\n",
                         row, cycles, bank);
        errors_++;
        return 1;
    }

    /* RTL 的 PE 寄存器堆/acc/link 只在 rst_n 复位时清零（cgra_pe.sv），run 之间
     * 保持；VP 曾在此每 run 清零，导致金标 rf 与 DUT 不一致。清零只留 reset()。 */

    uint64_t start = cycle_;
    account_host_run();                          /* 主机 C 代码：准备/收尾该段的周期 */
    advance(cfg_.run_fixed_cycles);              /* 启动/等待的固定开销算 CPU 侧 */
    /* 硬件循环（C-LOOP-REG@1）：与 RTL 序列器同口径——回跳那一拍也消耗一个
     * 物理拍，但逻辑拍号 cycle_cnt 直接回到 loop_start，因此一次 run 的物理
     * 拍数 = num_cycles + 回跳次数。cyc 等价 cycle_cnt，off 是相对本次 run
     * 起始行的执行行。count=0 时 off 逐拍递增，与改动前逐字等价。 */
    uint32_t loop_left = g_loop.count;
    uint32_t cyc = 0;
    uint32_t off = 0;
    uint64_t phys = 0;
    uint32_t physical = 0;
    /* 回跳拍不推进 cyc，最多 cycles*(count+1) 个物理拍；+16 是收尾余量 */
    const uint64_t max_phys = static_cast<uint64_t>(cycles) *
                                  (static_cast<uint64_t>(g_loop.count) + 1u) + 16u;
    trace_run_begin(page, cycles);
    while (true) {
        g_loop_idx = g_loop.count - loop_left;
        trace_cycle_off_ = off;
        exec_cycle(row + off, 0u, bank, page);
        perf_[P_ARRAY_BUSY]++;
        physical++;
        if (loop_left != 0u && off == g_loop.end) {
            off = g_loop.start;
            cyc = g_loop.start;
            loop_left--;
        } else if (cyc == cycles - 1u) {
            break;
        } else {
            cyc++;
            off = cyc;
        }
        if (++phys > max_phys) { errors_++; break; }
    }
    trace_run_end(page);
    perf_[P_ARRAY_RUNS]++;
    if (cycles > 0u && st_commits_ == st0_ar) {
        errors_++;
        if (trace_hal_enabled())
            std::fprintf(stderr, "ARRAY NO-OP row=%u cyc=%u bank=%u\n", row, cycles, bank);
    }
    /* 阵列执行体独立登记完成时刻；DMA 写同页 P 重叠则后到者抬到先进者完成。 */
    const uint32_t pidx = page & 1u;
    uint64_t astart = std::max(cycle_, array_done_);
    if (spad_page_busy_until_[pidx] > astart) {
        astart = spad_page_busy_until_[pidx];
        bank_conflict_++;
    }
    const uint64_t busy = static_cast<uint64_t>(physical * cfg_.array_cycles_per_slot + 0.5);
    array_done_ = astart + busy;
    array_busy_total_ += busy;
    kb_array_[cur_kernel_] += busy;
    kb_runs_[cur_kernel_]++;
    spad_page_busy_until_[pidx] = array_done_;
    array_registered_ = true;
    push_event(array_done_, 1);

    reg_cycle_cnt_ = cycles - 1u;
    reg_status_ = 2u;
    reg_irq_status_ |= reg_irq_enable_ & 1u;

    array_wait();
    runs_.push_back(RunRecord{start, cycles, cycle_ - start, bank, row, cycles * kNPES});
    return 0;
}

int Vp::run_from_host(const uint64_t *prog, uint32_t prog_words, uint32_t cycles) {
    /* 与真实 HAL 相同的 IMEM 镜像缓存：同一指针 + 同一长度不重装 */
    if (prog != loaded_prog_ || prog_words != loaded_words_) {
        if (imem_load(prog, prog_words, 0u, 0u)) return -1;
        loaded_prog_ = prog;
        loaded_words_ = prog_words;
    }
    mmio_write(0x04u, cycles);              /* NUM_CYCLES: 一次 store 启动 */
    return array_run(0u, cycles, 0u, reg_buf_page_);
}

/* ---------------- C-VPSTEP@1：co-sim 单拍步进与状态访问 ----------------
 * 与 array_run 的功能语义逐拍对齐（exec_cycle 一拍 = RTL 一次阵列执行拍），
 * 但不进时间账本：CPU 时间轴/array busy/run 记录由 tb 的 DUT 时钟负责。 */

void Vp::co_sim_begin(uint32_t page, uint32_t cycles, const uint64_t *prog,
                      uint32_t prog_words) {
    cs_active_ = false;
    if (!prog || cycles == 0u || cycles > kMaxRunCycles || prog_words == 0u) {
        errors_++;
        return;
    }
    const uint64_t need = static_cast<uint64_t>(cycles) * kNPES;
    if (prog_words > kImemWords || need > kImemWords) {
        errors_++;
        return;
    }
    /* 与 imem_load 相同的槽位与位宽掩码（bank0、字偏移 0），但不记装载
     * 事务账本：co-sim 的 prog 由 tb 同源注入 DUT，VP 侧只镜像微码。
     * prog 未覆盖的执行区清零为 NOP，避免读到上一 run 的残留指令。 */
    for (uint32_t i = 0; i < prog_words; ++i)
#ifdef VP_FP32
        imem_[0][i] = prog[i] & 0x7FFFFFFFFull;   /* fp32: 35 位指令 */
#else
        imem_[0][i] = prog[i] & 0x3FFFFFFFFull;   /* L2: 34 位指令 */
#endif
    for (uint32_t i = prog_words; i < static_cast<uint32_t>(need); ++i)
        imem_[0][i] = 0ull;

    cs_page_ = page & 1u;
    cs_cycles_ = cycles;
    cs_cyc_ = 0u;
    cs_off_ = 0u;
    cs_loop_left_ = g_loop.count;
    cs_phys_ = 0ull;
    cs_active_ = true;
}

bool Vp::co_sim_step() {
    if (!cs_active_) return false;
    /* 回跳拍不推进逻辑拍号，物理拍上限与 array_run 同口径（cycles*(count+1)+16）。 */
    const uint64_t max_phys = static_cast<uint64_t>(cs_cycles_) *
                                  (static_cast<uint64_t>(g_loop.count) + 1u) + 16u;
    if (cs_phys_ >= max_phys) {
        errors_++;
        cs_active_ = false;
        return false;
    }
    g_loop_idx = g_loop.count - cs_loop_left_;
    exec_cycle(cs_off_, 0u, 0u, cs_page_);
    ++cs_phys_;
    if (cs_loop_left_ != 0u && cs_off_ == g_loop.end) {
        cs_off_ = g_loop.start;
        cs_cyc_ = g_loop.start;
        --cs_loop_left_;
    } else if (cs_cyc_ == cs_cycles_ - 1u) {
        cs_active_ = false;
    } else {
        ++cs_cyc_;
        cs_off_ = cs_cyc_;
    }
    return true;
}

void Vp::co_sim_init_spad(uint32_t addr, uint32_t words, const uint32_t *data) {
    if (!data || words == 0u || addr >= kSpadWords ||
        static_cast<uint64_t>(addr) + words > kSpadWords) {
        errors_++;
        return;
    }
    for (uint32_t i = 0; i < words; ++i) spad_write_word(addr + i, data[i]);
}

void Vp::co_sim_init_regs(const uint32_t rf[16][16], const uint32_t acc[16],
                          const uint32_t link[16]) {
    for (uint32_t u = 0; u < kNPES; ++u) {
        PeState &p = pe_[u];
        for (uint32_t k = 0; k < kRegs; ++k) {
            const uint32_t v = (rf && k < 16u) ? rf[u][k] : 0u;
            p.r[k] = v;
            p.nr[k] = v;
        }
        const int32_t a = acc ? static_cast<int32_t>(acc[u]) : 0;
        p.acc = a;
        p.nacc = a;
        const uint32_t l = link ? link[u] : 0u;
        p.link = l;
        p.nlink = l;
    }
}

uint16_t Vp::co_sim_get_pe(int pe, uint32_t rf_out[16], uint32_t *acc,
                           uint32_t *link, uint32_t *flags) {
    if (acc) *acc = 0u;
    if (link) *link = 0u;
    if (flags) *flags = 0u;
    if (rf_out)
        for (uint32_t k = 0; k < 16u; ++k) rf_out[k] = 0u;
    if (pe < 0 || static_cast<uint32_t>(pe) >= kNPES) return 0u;
    const PeState &p = pe_[static_cast<uint32_t>(pe)];
    if (rf_out)
        for (uint32_t k = 0; k < 16u; ++k) rf_out[k] = (k < kRegs) ? p.r[k] : 0u;
    if (acc) *acc = static_cast<uint32_t>(p.acc);
    if (link) *link = p.link;
    return 0u;
}

void Vp::co_sim_get_spad(uint32_t addr, uint32_t words, uint32_t *out) {
    if (!out) { errors_++; return; }
    for (uint32_t i = 0; i < words; ++i) out[i] = spad_read_word(addr + i);
}

uint32_t Vp::co_sim_get_dma(uint64_t *done_cycle, uint32_t *starts,
                            uint32_t *beats) {
    if (done_cycle) *done_cycle = dma_done_;
    if (starts) *starts = perf_[P_DMA_STARTS];
    if (beats) *beats = perf_[P_DMA_BEATS];
    return (dma_done_ > cycle_) ? 1u : 0u;
}

}  /* namespace gpcp */

/* ------------------------- C HAL ------------------------- */
static gpcp::Vp &g_vp = gpcp::vp();

extern "C" {

/* 硬件循环寄存器写（REG_LOOP_CTRL 0x7C 等）：host_stubs 在每次 run 前
 * 写入 loop_ctrl，VP 的 mmio_write 影子对应 LoopReg，供 array_run 回跳。 */
int cgracc_target_reg_write(uintptr_t base, uint32_t reg, uint32_t value) {
    (void)base;
    if (trace_hal_enabled())
        std::fprintf(stderr, "HAL regwrite  r=0x%x v=0x%x\n", reg, value);
    g_vp.mmio_write(reg, value);
    return 0;
}

static uint32_t g_hal_view = 0;   /* 全链视图：upload/download/run 统一 +view*2048 */
int cgracc_target_upload(uintptr_t base, uint32_t spad_word,
                         const uint32_t *src, uint32_t words) {
    (void)base;
    if (trace_hal_enabled())
        std::fprintf(stderr, "HAL upload   w=%u n=%u first=%08x\n",
                     spad_word, words, src ? src[0] : 0u);
    return g_vp.upload(spad_word + g_hal_view * 2048u, src, words);
}

int cgracc_target_download(uintptr_t base, uint32_t spad_word,
                           uint32_t *dst, uint32_t words) {
    (void)base;
    if (trace_hal_enabled())
        std::fprintf(stderr, "HAL download w=%u n=%u\n", spad_word, words);
    return g_vp.download(spad_word + g_hal_view * 2048u, dst, words);
}

int cgracc_target_upload_2d(uintptr_t base, uint32_t spad_word,
                            const uint32_t *src, uint32_t row_words,
                            uint32_t n_rows, uint32_t stride) {
    (void)base;
    return g_vp.upload_2d(spad_word + g_hal_view * 2048u, src, row_words, n_rows, stride);
}

int cgracc_target_download_2d(uintptr_t base, uint32_t spad_word,
                              uint32_t *dst, uint32_t row_words,
                              uint32_t n_rows, uint32_t stride) {
    (void)base;
    return g_vp.download_2d(spad_word + g_hal_view * 2048u, dst, row_words, n_rows, stride);
}

int cgracc_target_upload_2d_async(uintptr_t base, uint32_t spad_word,
                                  const uint32_t *src, uint32_t row_words,
                                  uint32_t n_rows, uint32_t stride) {
    (void)base;
    return g_vp.upload_2d_async(spad_word + g_hal_view * 2048u, src, row_words, n_rows, stride);
}

int cgracc_target_download_2d_async(uintptr_t base, uint32_t spad_word,
                                    uint32_t *dst, uint32_t row_words,
                                    uint32_t n_rows, uint32_t stride) {
    (void)base;
    return g_vp.download_2d_async(spad_word + g_hal_view * 2048u, dst, row_words, n_rows, stride);
}

int cgracc_target_run(uintptr_t base, const uint64_t *prog,
                      uint32_t prog_words, uint32_t cycles) {
    (void)base;
    g_vp.set_array_view(g_hal_view);
    return g_vp.run_from_host(prog, prog_words, cycles);
}

int cgracc_target_load_segment(uintptr_t base, const uint64_t *seg,
                               uint32_t words, uint32_t word_offset) {
    return cgracc_target_load_segment_bank(base, seg, words, word_offset, 0u);
}

int cgracc_target_run_row(uintptr_t base, uint32_t row, uint32_t cycles) {
    return cgracc_target_run_row_bank(base, row, cycles, 0u);
}

int cgracc_target_load_segment_bank(uintptr_t base, const uint64_t *seg,
                                    uint32_t words, uint32_t word_offset,
                                    uint32_t bank) {
    (void)base;
    if (trace_hal_enabled())
        std::fprintf(stderr, "HAL loadseg  off=%u n=%u first=%09llx bank=%u\n",
                     word_offset, words,
                     seg ? static_cast<unsigned long long>(seg[0] & 0x3FFFFFFFFull) : 0ull,   /* L2: 34 位 */
                     bank);
    return g_vp.imem_load(seg, words, word_offset, bank);
}

int cgracc_target_run_row_bank(uintptr_t base, uint32_t row, uint32_t cycles,
                               uint32_t bank) {
    (void)base;
    if (bank != g_vp.mmio_read(0x78u)) g_vp.mmio_write(0x78u, bank & 1u);
    uint32_t start_row = (row & 0x3FFFu) << 17u;
    g_vp.mmio_write(0x04u, (cycles & 0xFFFFu) | 0x80000000u | start_row);
    if (trace_hal_enabled())
        std::fprintf(stderr, "HAL run      row=%u cyc=%u bank=%u\n", row, cycles, bank);
    g_vp.set_array_view(g_hal_view);
    int rc = g_vp.array_run(row, cycles, bank, 0u);
    g_vp.mmio_read(0x00u);                  /* wait done */
    g_vp.mmio_write(0x00u, 2u);             /* clear done */
    return rc;
}

/* 同步版：启动并等待（指定页） */
int cgracc_target_run_row_page(uintptr_t base, uint32_t row, uint32_t cycles,
                               uint32_t page) {
    (void)base;
    if (trace_hal_enabled())
        std::fprintf(stderr, "HAL run_page row=%u cyc=%u page=%u\n", row, cycles, page);
    g_vp.set_array_view(g_hal_view); g_vp.array_begin(row, cycles, 0u, page & 1u);
    g_vp.array_wait();
    return 0;
}

/* 异步版：启动后立即返回，由 cgracc_target_wait 收敛 */
int cgracc_target_run_row_page_async(uintptr_t base, uint32_t row,
                                     uint32_t cycles, uint32_t page) {
    (void)base;
    g_vp.set_array_view(g_hal_view); g_vp.array_begin(row, cycles, 0u, page & 1u);
    return 0;
}

/* 带 IMEM bank 的异步发起（T9）：bank 选择取指镜像（0/1），page 选择 spad 页；
 * 使 IMEM 落在 bank1 的层也能走非阻塞异步阵列（不再强制 bank0）。旧无 bank
 * 接口保持 bank0 兼容。 */
int cgracc_target_run_row_page_bank_async(uintptr_t base, uint32_t row,
                                          uint32_t cycles, uint32_t bank,
                                          uint32_t page) {
    (void)base;
    if (trace_hal_enabled())
        std::fprintf(stderr, "HAL run_page_bank_async row=%u cyc=%u bank=%u page=%u\n",
                     row, cycles, bank, page);
    g_vp.set_array_view(g_hal_view);
    g_vp.array_begin(row, cycles, bank & 1u, page & 1u);
    return 0;
}

int cgracc_target_wait(uintptr_t base) {
    (void)base;
    g_vp.array_wait();
    return 0;
}

int cgracc_target_upload_async(uintptr_t base, uint32_t spad_word,
                               const uint32_t *src, uint32_t words) {
    (void)base;
    if (!src || spad_word + g_hal_view * 2048u + words > gpcp::kSpadWords) return 1;
    g_vp.dma_begin_write(spad_word + g_hal_view * 2048u, src, words);
    return 0;
}

int cgracc_target_download_async(uintptr_t base, uint32_t spad_word,
                                 uint32_t *dst, uint32_t words) {
    (void)base;
    if (!dst || spad_word + g_hal_view * 2048u + words > gpcp::kSpadWords) return 1;
    g_vp.dma_begin_read(spad_word + g_hal_view * 2048u, dst, words);
    return 0;
}

int cgracc_target_dma_wait(uintptr_t base) {
    (void)base;
    g_vp.dma_wait();
    return 0;
}

void cgracc_target_forget_prog(void) {
    g_vp.forget_prog();
}

void gpcp_vp_reset(void) { g_vp.reset(); }
void gpcp_vp_trace_config(const char *mask, const char *file,
                          unsigned long long from, unsigned long long to) {
    g_vp.trace_configure(mask, file, static_cast<uint64_t>(from),
                         static_cast<uint64_t>(to));
}
uint64_t gpcp_vp_cycles(void) { return g_vp.cycles(); }
uint32_t gpcp_vp_perf(uint32_t idx) { return g_vp.perf(idx); }
uint32_t gpcp_vp_errors(void) { return g_vp.errors(); }
uint32_t gpcp_vp_run_count(void) {
    return static_cast<uint32_t>(g_vp.runs().size());
}
void gpcp_vp_perf_clear(void) { g_vp.clear_perf(); }
void gpcp_vp_account_array(uint32_t cycles, uint32_t runs) { g_vp.account_array(cycles, runs); }
void gpcp_vp_enter_kernel(const char *name) { g_vp.enter_kernel(name ? name : ""); }

void gpcp_vp_dump(const char *path) {
    if (!path) return;
    FILE *f = std::fopen(path, "w");
    if (!f) return;
    std::fprintf(f, "# GPCP virtual prototype report\n");
    std::fprintf(f, "cycles %llu\n", static_cast<unsigned long long>(g_vp.cycles()));
    std::fprintf(f, "wall %llu\n", static_cast<unsigned long long>(g_vp.cycles()));
    std::fprintf(f, "array_busy %llu\n",
                 static_cast<unsigned long long>(g_vp.array_busy_total()));
    std::fprintf(f, "dma_busy %llu\n",
                 static_cast<unsigned long long>(g_vp.dma_busy_total()));
    /* per-kernel busy 分解（C-KBUSY@1）：仅追加，不改既有行。 */
    g_vp.dump_kernel_busy(f);
    std::fprintf(f, "bank_conflict %llu\n",
                 static_cast<unsigned long long>(g_vp.bank_conflict()));
    std::fprintf(f, "port_conflict %llu\n",
                 static_cast<unsigned long long>(g_vp.port_conflict()));
    std::fprintf(f, "overlap_saved %llu\n",
                 static_cast<unsigned long long>(g_vp.overlap_saved()));
    std::fprintf(f, "errors %u\n", g_vp.errors());
    /* CPU 指令周期折算（Q1 拍板：CPU 单行）：只增行不改旧行，下游
     * cgra_util/cycle_report 不感知；未命中时 cpu 项为 0 且 calib_status
     * 显式标记缺失原因（禁止静默 0）。 */
    std::fprintf(f, "cpu_insn %llu\n",
                 static_cast<unsigned long long>(g_vp.cpu_insn()));
    std::fprintf(f, "cpu_cycles %llu\n",
                 static_cast<unsigned long long>(g_vp.cpu_cycles()));
    /* offload 审计：cpu_insn 是"计入周期的有效指令数"，被下沉内核的 self 指令
     * 记在 cpu_offload_insn；两者之和 = 该 preset 的纯 C CPU 总指令数。 */
    std::fprintf(f, "cpu_offload_insn %llu\n",
                 static_cast<unsigned long long>(g_vp.cpu_offload_insn()));
    std::fprintf(f, "cpu_insn_effective %llu\n",
                 static_cast<unsigned long long>(g_vp.cpu_insn()));
    std::fprintf(f, "calib_status %s\n", g_vp.calib_status().c_str());
    /* 旧 64 计数器段（C-LEDGER@1 兼容段）：始终写 0..63。
     * VP_NPES==16 时与既有输出逐值一致；其它配置仅把前 16 个 PE 的
     * active/mac 与 state 映射到旧索引，仅供旧工具兜底，真值见 perf_ext。 */
    for (uint32_t i = 0; i < 64u; ++i) {
        uint32_t v = 0u;
        if (i < 22u) {
            v = g_vp.perf(i);
        } else if (i < 38u) {
            v = g_vp.perf(VP_PERF_PE_ACTIVE(i - 22u));
        } else if (i < 54u) {
            v = g_vp.perf(VP_PERF_PE_MAC(i - 38u));
        } else if (i == 54u) {
            v = g_vp.perf(VP_PERF_STATE_DMA);
        } else if (i == 55u) {
            v = g_vp.perf(VP_PERF_STATE_DMA_WAIT);
        } else if (i == 56u) {
            v = g_vp.perf(VP_PERF_STATE_CPU);
        }
        std::fprintf(f, "perf %u %u\n", i, v);
    }
    /* 全量扩展段：perf_npes 元数据 + 0..VP_PERF_N-1 真实计数。 */
    std::fprintf(f, "perf_npes %u\n", static_cast<unsigned>(gpcp::kNPES));
    for (uint32_t i = 0; i < gpcp::kPerfN; ++i)
        std::fprintf(f, "perf_ext %u %u\n", i, g_vp.perf(i));
    uint32_t n = 0;
    for (const auto &r : g_vp.runs()) {
        std::fprintf(f, "run %u %llu %u %u %u %u\n", n++,
                     static_cast<unsigned long long>(r.start_cycle),
                     static_cast<unsigned>(r.array_cycles),
                     static_cast<unsigned>(r.total_cycles),
                     r.bank, r.row);
    }
    std::fclose(f);
}

/* C-VPSTEP@1：co-sim 单拍步进的 C 包装（语义见 Vp 同名方法）。 */
void co_sim_begin(uint32_t page, uint32_t cycles, const uint64_t *prog,
                  uint32_t prog_words) {
    g_vp.co_sim_begin(page, cycles, prog, prog_words);
}
bool co_sim_step(void) { return g_vp.co_sim_step(); }
void co_sim_init_spad(uint32_t addr, uint32_t words, const uint32_t *data) {
    g_vp.co_sim_init_spad(addr, words, data);
}
void co_sim_init_regs(const uint32_t rf[16][16], const uint32_t acc[16],
                      const uint32_t link[16]) {
    g_vp.co_sim_init_regs(rf, acc, link);
}
uint16_t co_sim_get_pe(int pe, uint32_t rf_out[16], uint32_t *acc,
                       uint32_t *link, uint32_t *flags) {
    return g_vp.co_sim_get_pe(pe, rf_out, acc, link, flags);
}
void co_sim_get_spad(uint32_t addr, uint32_t words, uint32_t *out) {
    g_vp.co_sim_get_spad(addr, words, out);
}
uint32_t co_sim_get_dma(uint64_t *done_cycle, uint32_t *starts,
                        uint32_t *beats) {
    return g_vp.co_sim_get_dma(done_cycle, starts, beats);
}

/* 异步/重叠接口：供生成的双页流水桩使用 */
void gpcp_vp_dma_begin_write(uint32_t spad_word, const uint32_t *src, uint32_t words) {
    g_vp.dma_begin_write(spad_word, src, words);
}
void gpcp_vp_dma_begin_read(uint32_t spad_word, uint32_t *dst, uint32_t words) {
    g_vp.dma_begin_read(spad_word, dst, words);
}
void gpcp_vp_dma_wait(void) { g_vp.dma_wait(); }
void gpcp_vp_array_begin(uint32_t row, uint32_t cycles, uint32_t bank, uint32_t page) {
    g_vp.array_begin(row, cycles, bank, page);
}
void gpcp_vp_array_wait(void) { g_vp.array_wait(); }
uint64_t gpcp_vp_overlap_saved(void) { return g_vp.overlap_saved(); }
void gpcp_vp_slot_mark(void) { g_vp.slot_mark(); }
uint32_t gpcp_vp_spad_dbg(uint32_t idx) { return g_vp.spad(idx); }
uint32_t gpcp_vp_imem_dbg(uint32_t b, uint32_t w) { return g_vp.imem(b, w); }
int gpcp_vp_dma_busy_flag(void) { return g_vp.dma_busy() ? 1 : 0; }
int gpcp_vp_array_busy_flag(void) { return g_vp.array_busy() ? 1 : 0; }

void gpcp_vp_set_axilite_write(double cycles) { g_vp.timing().axilite_write_cycles = cycles; }
void gpcp_vp_set_dma_per_word(double cycles) { g_vp.timing().dma_cycles_per_word = cycles; }
void gpcp_vp_set_run_fixed(double cycles) { g_vp.timing().run_fixed_cycles = cycles; }
void gpcp_vp_set_array_view(uint32_t view) { g_vp.set_array_view(view); }   /* 路径B：运行视图 0/1 */
void gpcp_vp_set_view(uint32_t view) { g_hal_view = view & 1u; }   /* 全链 HAL 视图（upload/download/run） */
int cgracc_target_set_view(uintptr_t base, uint32_t view) { (void)base; g_hal_view = view & 1u; return 0; }
void gpcp_vp_set_dcache_flush(double cycles) { g_vp.timing().dcache_flush_cycles = cycles; }
void gpcp_vp_set_host_cycles_per_run(double cycles) { g_vp.set_host_cycles_per_run(cycles); }
void gpcp_vp_set_ipc(double ipc) { g_vp.set_ipc(ipc); }
void gpcp_vp_account_cpu(uint64_t insn) { g_vp.account_cpu(insn); }
void gpcp_vp_set_calib_status(const char *status) {
    g_vp.set_calib_status(status ? status : "none");
}
void gpcp_vp_set_cpu_offload(uint64_t insn) { g_vp.set_cpu_offload(insn); }

}  /* extern "C" */

namespace gpcp {
Vp &vp() {
    static Vp instance;
    return instance;
}
}  /* namespace gpcp */
