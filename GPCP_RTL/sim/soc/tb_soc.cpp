// -----------------------------------------------------------------------------
// GPCP SoC testbench (B3: Linux)
//
// Loads one or more images into the SoC RAM through the backdoor port, releases
// the CVA6 core and runs until the program writes the simulation exit register
// (0x4001_0000) or the cycle budget is exhausted.
//
// Usage:
//   ./Vgpcp_soc --load fw.bin@0x80000000 --load kernel@0x80200000 \
//               --load dtb@0x82000000 --load initrd@0x84000000 \
//               --max-cycles N [--results 0x... --nwords N] [--dump out.txt]
// -----------------------------------------------------------------------------
#include <verilated.h>
#include "Vgpcp_soc.h"

#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>
#include <utility>
#include <array>
#include <deque>
#include <map>
#include <algorithm>

// VP reference model header (C-VPSTEP@1). Single-step co-sim API is declared
// locally below because it may not yet be present in the installed header.
#include "../../../vp/include/gpcp_vp.h"
// MVP microcode for the tb-controlled cgracc_dot bench (C-COSIMINIT@1).
#include "../../sw/soc/gen/cgracc_dot_prog.h"

static Vgpcp_soc* dut = nullptr;

// -----------------------------------------------------------------------------
// Structured trace (C-TRACE@1)
//
// The RTL calls these hooks unconditionally (inside `ifndef SYNTHESIS); the mask,
// the cycle window and the output file all live here, so a trace mask of 0 costs
// one empty function call per event and prints/behaves exactly as before.
// -----------------------------------------------------------------------------
enum : uint32_t {
    TRACE_RUN    = 1u << 0,   // run_begin / run_end
    TRACE_SPAD   = 1u << 1,   // spad_wr / spad_rd
    TRACE_DMA    = 1u << 2,   // dma
    TRACE_REG    = 1u << 3,   // reg_wr
    TRACE_COMMIT = 1u << 4,   // commit
    TRACE_RF     = 1u << 5,   // rf (per-cycle, per-PE register file)
    TRACE_MEM    = 1u << 6,   // AXI RAM transaction (burst start)
    TRACE_ALL    = 0x7fu
};

static uint32_t trace_mask = 0;
static uint64_t trace_from = 0;
static uint64_t trace_to   = ~0ull;
static FILE*    trace_fp   = nullptr;
// 0-based id of the current array run; advanced by run_end so both the DUT and
// the VP reference number runs identically even when only some kinds are on.
static uint64_t trace_run  = 0;

static bool trace_emit(uint32_t bit, long long cyc) {
    if (!(trace_mask & bit) || cyc < 0) return false;
    const uint64_t c = (uint64_t)cyc;
    return c >= trace_from && c <= trace_to;
}

extern "C" void tb_trace_run(int is_end, long long cyc, int page, int cycles) {
    if (!is_end) {
        if (trace_emit(TRACE_RUN, cyc))
            std::fprintf(trace_fp, "TRACE kind=run_begin cyc=%llu run=%llu page=%d cycles=%d\n",
                         (unsigned long long)cyc, (unsigned long long)trace_run, page, cycles);
    } else {
        if (trace_emit(TRACE_RUN, cyc))
            std::fprintf(trace_fp, "TRACE kind=run_end cyc=%llu run=%llu page=%d\n",
                         (unsigned long long)cyc, (unsigned long long)trace_run, page);
        trace_run++;
    }
}

extern "C" void tb_trace_spad(int is_wr, long long cyc, int page, int pe,
                              int addr, int data) {
    if (!trace_emit(TRACE_SPAD, cyc)) return;
    std::fprintf(trace_fp,
                 "TRACE kind=spad_%s cyc=%llu run=%llu page=%d pe=%d addr=%d data=0x%08x\n",
                 is_wr ? "wr" : "rd", (unsigned long long)cyc,
                 (unsigned long long)trace_run, page, pe, addr, (unsigned)data);
}

extern "C" void tb_trace_dma(int dir_in, long long cyc, int addr, int nwords) {
    if (!trace_emit(TRACE_DMA, cyc)) return;
    std::fprintf(trace_fp, "TRACE kind=dma cyc=%llu run=%llu dir=%s addr=%d nwords=%d\n",
                 (unsigned long long)cyc, (unsigned long long)trace_run,
                 dir_in ? "in" : "out", addr, nwords);
}

extern "C" void tb_trace_reg(long long cyc, int reg_addr, int data) {
    if (!trace_emit(TRACE_REG, cyc)) return;
    std::fprintf(trace_fp, "TRACE kind=reg_wr cyc=%llu reg=0x%x data=0x%08x\n",
                 (unsigned long long)cyc, (unsigned)reg_addr, (unsigned)data);
}

extern "C" void tb_trace_commit(long long cyc, long long pc, int inst) {
    if (!trace_emit(TRACE_COMMIT, cyc)) return;
    std::fprintf(trace_fp, "TRACE kind=commit cyc=%llu pc=0x%016llx inst=0x%08x valid=1\n",
                 (unsigned long long)cyc, (unsigned long long)pc, (unsigned)inst);
}

// C-MEMTRACE@1: one line per AXI RAM transaction (burst start).  The DDR model
// consumes addr/beats/size; `cyc` is the issue cycle in SoC clock domain.
extern "C" void tb_trace_mem(int is_wr, int master, long long cyc, long long addr,
                             int beats, int size) {
    if (!trace_emit(TRACE_MEM, cyc)) return;
    std::fprintf(trace_fp, "MEM kind=%s master=%s cyc=%llu addr=0x%llx beats=%d size=%d\n",
                 is_wr ? "wr" : "rd", master ? "cgra" : "cpu",
                 (unsigned long long)cyc, (unsigned long long)addr,
                 beats, size);
}

// C-RFTRACE@1: 每 PE 每执行拍一行，值=执行后 rf[0..15]；run/toff 由 RTL 提供
// （toff 为 run 内拍号，0-based）。rf 事件不带 cyc，故不做 --trace-from/to 的
// 周期窗口过滤（默认窗口即全通过）。
extern "C" void tb_trace_rf(int run, int toff, int pe,
                            int r0, int r1, int r2, int r3,
                            int r4, int r5, int r6, int r7,
                            int r8, int r9, int r10, int r11,
                            int r12, int r13, int r14, int r15) {
    if (!(trace_mask & TRACE_RF)) return;
    std::fprintf(trace_fp,
                 "TRACE kind=rf run=%d toff=%d pe=%d "
                 "r0=0x%08x r1=0x%08x r2=0x%08x r3=0x%08x "
                 "r4=0x%08x r5=0x%08x r6=0x%08x r7=0x%08x "
                 "r8=0x%08x r9=0x%08x r10=0x%08x r11=0x%08x "
                 "r12=0x%08x r13=0x%08x r14=0x%08x r15=0x%08x\n",
                 run, toff, pe,
                 (unsigned)r0, (unsigned)r1, (unsigned)r2, (unsigned)r3,
                 (unsigned)r4, (unsigned)r5, (unsigned)r6, (unsigned)r7,
                 (unsigned)r8, (unsigned)r9, (unsigned)r10, (unsigned)r11,
                 (unsigned)r12, (unsigned)r13, (unsigned)r14, (unsigned)r15);
}

static uint32_t parse_trace_mask(const std::string& spec) {
    uint32_t m = 0;
    size_t pos = 0;
    while (true) {
        size_t comma = spec.find(',', pos);
        std::string tok = spec.substr(pos, comma == std::string::npos ? std::string::npos
                                                                      : comma - pos);
        while (!tok.empty() && (tok.front() == ' ' || tok.front() == '\t')) tok.erase(tok.begin());
        while (!tok.empty() && (tok.back() == ' ' || tok.back() == '\t')) tok.pop_back();
        if (!tok.empty()) {
            if      (tok == "run")    m |= TRACE_RUN;
            else if (tok == "spad")   m |= TRACE_SPAD;
            else if (tok == "dma")    m |= TRACE_DMA;
            else if (tok == "reg")    m |= TRACE_REG;
            else if (tok == "commit") m |= TRACE_COMMIT;
            else if (tok == "rf")     m |= TRACE_RF;
            else if (tok == "mem")    m |= TRACE_MEM;
            else if (tok == "all")    m |= TRACE_ALL;
            else if (tok == "none")   m = 0;
            else {
                char* end = nullptr;
                unsigned long v = std::strtoul(tok.c_str(), &end, 0);
                if (end == tok.c_str() || !end || *end != '\0') {
                    std::fprintf(stderr, "bad --trace token '%s' (want run|spad|dma|reg|commit|rf|mem|all|mask)\n",
                                 tok.c_str());
                    std::exit(1);
                }
                m |= (uint32_t)v;
            }
        }
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return m;
}

// =============================================================================
// Co-simulation difftest (C-COSIM@1 / C-COSIMINIT@1)
//
// Lockstep: on every DUT CGRA array execution cycle the RTL (C-DUTDBG2@1) pushes
// the per-PE state to the tb via tb_cosim_* ; the tb then advances the VP one
// cycle (co_sim_step, C-VPSTEP@1) and compares the masked fields. The first
// mismatch aborts with the offending pe/field/idx/exp/got plus the last N
// cycles of context; a clean run prints "[COSIM] PASS".
//
// When --co-sim is absent (cosim_mask == 0) every hook returns immediately, so
// the default run and the existing `run-cgracc-dot` are byte-for-byte unchanged.
// =============================================================================
enum : uint32_t {
    COSIM_RF     = 1u << 0,
    COSIM_ACC    = 1u << 1,
    COSIM_SPAD   = 1u << 2,
    COSIM_DMA    = 1u << 3,
    COSIM_COMMIT = 1u << 4,
    COSIM_ALL    = 0x1fu,
};

// VP single-step reference API (C-VPSTEP@1). Weak references keep this tb
// linkable before the VP objects define these symbols; once gpcp_vp.o carries
// them (T1 landed) the calls bind to the strong definitions.
extern "C" {
void     co_sim_begin(uint32_t page, uint32_t cycles, const uint64_t* prog, uint32_t prog_words);
bool     co_sim_step(void);
void     co_sim_init_spad(uint32_t addr, uint32_t words, const uint32_t* data);
void     co_sim_init_regs(const uint32_t rf[16][16], const uint32_t acc[16], const uint32_t link[16]);
uint16_t co_sim_get_pe(int pe, uint32_t rf_out[16], uint32_t* acc, uint32_t* link, uint32_t* flags);
void     co_sim_get_spad(uint32_t addr, uint32_t words, uint32_t* out);
}
#pragma weak co_sim_begin
#pragma weak co_sim_step
#pragma weak co_sim_init_spad
#pragma weak co_sim_init_regs
#pragma weak co_sim_get_pe
#pragma weak co_sim_get_spad

static const int CS_MAX_PE = 16;

// COSIM_MIRROR_CGRACC_DOT is the pre-C-COSIMMIRROR@1 compatibility path: it
// injects the tb-known cgracc_dot prog/inputs when the RTL does not hand over a
// run-boundary mirror. The normal path is the RTL snapshot below.
enum CosimMirror { COSIM_MIRROR_NONE = 0, COSIM_MIRROR_CGRACC_DOT = 1 };

struct CosimPeState { uint32_t rf[16]; uint32_t acc, link, flags; };
struct CosimSpadEv  { int is_wr, pe, addr; uint32_t data; };
struct CosimCtx     { int run, toff; CosimPeState dut[CS_MAX_PE]; };

static uint32_t     cosim_mask = 0;
static int          cosim_context = 4;
static CosimMirror  cosim_mirror = COSIM_MIRROR_NONE;
static bool         cosim_synth = false;   // synthetic self-test reference

static int          cs_run = -1;
static bool         cs_pe_seen[CS_MAX_PE];
static CosimPeState cs_dut_cur[CS_MAX_PE];
static std::vector<CosimSpadEv> cs_spad_cur;
static std::deque<CosimCtx>     cs_ring;

static uint64_t     cs_cycles_total = 0;
static uint64_t     cs_runs_total = 0;

static int          cs_synth_run = -1;
static int          cs_synth_toff = -1;

// C-COSIMMIRROR@1: run-boundary snapshot handed over by the RTL. The setup for
// the current run primes the VP session directly; while it is missing, runs
// fall back to the --co-sim-mirror compat injection (see tb_cosim_run_begin).
static int          cs_mirror_run_ready = -1;
static bool         cs_vp_not_primed = false;

static uint32_t cs_parse_mask(const std::string& spec) {
    uint32_t m = 0;
    size_t pos = 0;
    while (true) {
        size_t comma = spec.find(',', pos);
        std::string tok = spec.substr(pos, comma == std::string::npos ? std::string::npos
                                                                     : comma - pos);
        while (!tok.empty() && (tok.front() == ' ' || tok.front() == '\t')) tok.erase(tok.begin());
        while (!tok.empty() && (tok.back() == ' ' || tok.back() == '\t')) tok.pop_back();
        if (!tok.empty()) {
            if      (tok == "rf")     m |= COSIM_RF;
            else if (tok == "acc")    m |= COSIM_ACC;
            else if (tok == "spad")   m |= COSIM_SPAD;
            else if (tok == "dma")    m |= COSIM_DMA;
            else if (tok == "commit") m |= COSIM_COMMIT;
            else if (tok == "all")    m |= COSIM_ALL;
            else if (tok == "none")   m = 0;
            else {
                std::fprintf(stderr, "bad --co-sim token '%s' (want rf|acc|spad|dma|commit|all)\n",
                             tok.c_str());
                std::exit(1);
            }
        }
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return m;
}

static uint32_t cs_synth_reg(int run, int toff, int pe, int r) {
    return 0x10000000u ^ ((uint32_t)run * 0x1000u) ^ ((uint32_t)toff * 0x100u)
         ^ ((uint32_t)pe * 0x10u) ^ (uint32_t)r;
}

static void cs_synth_get(int pe, CosimPeState& s) {
    for (int r = 0; r < 16; r++) s.rf[r] = cs_synth_reg(cs_synth_run, cs_synth_toff, pe, r);
    s.acc   = (uint32_t)(pe * 3 + cs_synth_toff);
    s.link  = (uint32_t)pe;
    s.flags = (uint32_t)(pe & 1);
}

static void cs_ref_get(int pe, CosimPeState& s) {
    std::memset(&s, 0, sizeof(s));
    if (cosim_synth) { cs_synth_get(pe, s); return; }
    uint32_t acc = 0, link = 0, flags = 0;
    co_sim_get_pe(pe, s.rf, &acc, &link, &flags);
    s.acc = acc; s.link = link; s.flags = flags;
}

static void cs_push_ctx(int run, int toff) {
    if (cosim_context <= 0) return;
    CosimCtx c;
    c.run = run; c.toff = toff;
    for (int pe = 0; pe < CS_MAX_PE; pe++) c.dut[pe] = cs_dut_cur[pe];
    cs_ring.push_back(c);
    while ((int)cs_ring.size() > cosim_context) cs_ring.pop_front();
}

// Print the first mismatch in the contract format, dump the last N cycles of
// DUT state for the offending PE, then exit non-zero.
static void cs_report(int run, int toff, int pe, const char* field,
                      int idx, uint32_t exp, uint32_t got) {
    std::fprintf(stderr,
                 "[COSIM] mismatch run=%d ct=%d pe=%d field=%s idx/addr=%d exp=0x%08x got=0x%08x\n",
                 run, toff, pe, field, idx, (unsigned)exp, (unsigned)got);
    std::fprintf(stderr, "[COSIM] context: last %zu cycle(s)\n", cs_ring.size());
    for (const auto& c : cs_ring) {
        const CosimPeState& s = c.dut[pe];
        std::fprintf(stderr, "[COSIM]   ctx run=%d ct=%d pe=%d rf=", c.run, c.toff, pe);
        for (int r = 0; r < 16; r++)
            std::fprintf(stderr, "%s0x%08x", r ? "," : "", (unsigned)s.rf[r]);
        std::fprintf(stderr, " acc=0x%08x link=0x%08x flags=0x%08x\n",
                     (unsigned)s.acc, (unsigned)s.link, (unsigned)s.flags);
    }
    std::fflush(stderr);
    std::exit(1);
}

// One lockstep step: gather the DUT cycle (already pushed by tb_cosim_pe/spad),
// advance the reference one cycle, then compare the masked fields per PE.
static void cs_cycle_end(int run, int toff) {
    if (cs_vp_not_primed) {
        std::fprintf(stderr,
                     "[COSIM] ERROR: no run-boundary mirror for run=%d and no --co-sim-mirror compat\n", run);
        std::fflush(stderr);
        std::exit(1);
    }
    if (!cosim_synth) {
        if (!co_sim_step || !co_sim_get_pe) {
            std::fprintf(stderr, "[COSIM] ERROR: VP co_sim symbols not linked (build with gpcp_vp.o)\n");
            std::fflush(stderr);
            std::exit(1);
        }
        if (!co_sim_step()) {
            std::fprintf(stderr, "[COSIM] ERROR: VP co_sim_step ended before DUT (run=%d ct=%d)\n", run, toff);
            std::fflush(stderr);
            std::exit(1);
        }
    } else {
        cs_synth_toff = toff;
    }

    cs_push_ctx(run, toff);

    for (int pe = 0; pe < CS_MAX_PE; pe++) {
        if (!cs_pe_seen[pe]) continue;
        CosimPeState ref;
        cs_ref_get(pe, ref);
        const CosimPeState& d = cs_dut_cur[pe];
        if (cosim_mask & COSIM_RF) {
            for (int r = 0; r < 16; r++)
                if (d.rf[r] != ref.rf[r]) cs_report(run, toff, pe, "rf", r, ref.rf[r], d.rf[r]);
        }
        if (cosim_mask & COSIM_ACC) {
            if (d.acc   != ref.acc)   cs_report(run, toff, pe, "acc",   0, ref.acc,   d.acc);
            if (d.link  != ref.link)  cs_report(run, toff, pe, "link",  0, ref.link,  d.link);
            if (d.flags != ref.flags) cs_report(run, toff, pe, "flags", 0, ref.flags, d.flags);
        }
    }

    // spad: compare each DUT access's data against the VP spad memory (golden).
    // Only when the VP exposes co_sim_get_spad; DMA/commit have no VP reference
    // in this MVP, so their mask bits only gate event recording.
    if ((cosim_mask & COSIM_SPAD) && co_sim_get_spad) {
        for (const auto& ev : cs_spad_cur) {
            uint32_t v = 0;
            co_sim_get_spad((uint32_t)ev.addr, 1u, &v);
            if (v != ev.data) cs_report(run, toff, ev.pe, "spad", ev.addr, v, ev.data);
        }
    }

    cs_spad_cur.clear();
    for (int pe = 0; pe < CS_MAX_PE; pe++) cs_pe_seen[pe] = false;
    cs_cycles_total++;
}

// ---- C-COSIMMIRROR@1: run-boundary snapshot from the RTL ----
// The RTL reports, once per run, the IMEM words this run executes (cycles*16,
// page bit already resolved into each instruction), the full 1024-word spad
// page it runs on, and every PE's rf/acc/link. The tb primes the VP session
// from that same snapshot so FFT/DMA-loaded benches need no tb-side knowledge.
extern "C" void tb_cosim_run_setup(uint32_t run, uint32_t page, uint32_t cycles,
                                   const uint64_t* prog, uint32_t prog_words,
                                   const uint32_t* spad_page, uint32_t spad_words,
                                   const uint32_t* rf, const uint32_t* acc,
                                   const uint32_t* link) {
    if (cosim_mask == 0 || cosim_synth) return;
    if (!co_sim_begin || !co_sim_init_spad || !co_sim_init_regs) {
        std::fprintf(stderr, "[COSIM] ERROR: VP co_sim symbols not linked (build with gpcp_vp.o)\n");
        std::fflush(stderr);
        std::exit(1);
    }
    if (!prog || prog_words == 0u || cycles == 0u) {
        std::fprintf(stderr,
                     "[COSIM] ERROR: run=%u mirror missing prog/cycles (prog=%p words=%u cycles=%u)\n",
                     run, (const void*)prog, prog_words, cycles);
        std::fflush(stderr);
        std::exit(1);
    }

    // The DUT executes {imem[W-1:11], buf_page, imem[9:0]} (cgra_top's
    // inst_flat_pg), so force the page bit into the mirrored words: this is a
    // no-op if the snapshot already carries it and fixes a raw-IMEM snapshot.
    static std::vector<uint64_t> mp;
    mp.assign(prog, prog + prog_words);
    for (auto& w : mp) w = (w & ~(1ull << 10)) | ((uint64_t)(page & 1u) << 10);
    co_sim_begin(page, cycles, mp.data(), prog_words);

    // The mirrored spad is page-relative (bank*32+word); VP keeps pages at
    // page*1024 in its flat logical space, so a run on page 1 must land there.
    if (spad_page && spad_words) {
        const uint32_t n = (spad_words > 1024u) ? 1024u : spad_words;
        co_sim_init_spad((page & 1u) * 1024u, n, spad_page);
    }

    static uint32_t mrf[16][16], macc[16], mlink[16];
    std::memset(mrf, 0, sizeof(mrf));
    std::memset(macc, 0, sizeof(macc));
    std::memset(mlink, 0, sizeof(mlink));
    if (rf)
        for (int pe = 0; pe < 16; pe++)
            for (int r = 0; r < 16; r++) mrf[pe][r] = rf[pe * 16 + r];
    if (acc) std::memcpy(macc, acc, sizeof(macc));
    if (link) std::memcpy(mlink, link, sizeof(mlink));
    co_sim_init_regs(mrf, macc, mlink);

    cs_mirror_run_ready = (int)run;
    cs_vp_not_primed = false;
}

// ---- DPI callbacks the RTL (C-DUTDBG2@1) invokes each array execution cycle ----
extern "C" void tb_cosim_run_begin(int run, int page, int cycles) {
    if (cosim_mask == 0) return;
    cs_run = run;
    cs_runs_total++;
    for (int pe = 0; pe < CS_MAX_PE; pe++) cs_pe_seen[pe] = false;
    cs_spad_cur.clear();

    if (cosim_synth) { cs_synth_run = run; cs_synth_toff = -1; return; }

    if (cs_mirror_run_ready == run) return;   // tb_cosim_run_setup already primed VP

    if (cosim_mirror == COSIM_MIRROR_CGRACC_DOT) {
        // Compatibility: mirror the tb-known cgracc_dot prog/inputs into VP.
        if (!co_sim_begin) {
            std::fprintf(stderr, "[COSIM] ERROR: VP co_sim symbols not linked (build with gpcp_vp.o)\n");
            std::fflush(stderr);
            std::exit(1);
        }
        const uint32_t ncyc = (cycles > 0) ? (uint32_t)cycles : (uint32_t)IMEM_DOT_PROG_CYCLES;
        co_sim_begin((uint32_t)page, ncyc, imem_dot_prog,
                     (uint32_t)(IMEM_DOT_PROG_CYCLES * IMEM_DOT_PROG_PES));
        static uint32_t rf[16][16];
        std::memset(rf, 0, sizeof(rf));
        for (int pe = 0; pe < 16; pe++) { rf[pe][0] = 3u; rf[pe][1] = 5u; }
        uint32_t acc[16] = {0}, link[16] = {0};
        co_sim_init_regs(rf, acc, link);
        static uint32_t zspad[16] = {0};
        co_sim_init_spad(0u, 16u, zspad);
        cs_mirror_run_ready = run;
    } else {
        // No mirror yet; tb_cosim_run_setup may still follow in this run.
        cs_vp_not_primed = true;
    }
}

extern "C" void tb_cosim_pe(int run, int toff, int pe,
                            int r0, int r1, int r2, int r3,
                            int r4, int r5, int r6, int r7,
                            int r8, int r9, int r10, int r11,
                            int r12, int r13, int r14, int r15,
                            int acc, int link, int flags) {
    if (cosim_mask == 0) return;
    if (pe < 0 || pe >= CS_MAX_PE) return;
    CosimPeState& s = cs_dut_cur[pe];
    s.rf[0]  = (uint32_t)r0;  s.rf[1]  = (uint32_t)r1;
    s.rf[2]  = (uint32_t)r2;  s.rf[3]  = (uint32_t)r3;
    s.rf[4]  = (uint32_t)r4;  s.rf[5]  = (uint32_t)r5;
    s.rf[6]  = (uint32_t)r6;  s.rf[7]  = (uint32_t)r7;
    s.rf[8]  = (uint32_t)r8;  s.rf[9]  = (uint32_t)r9;
    s.rf[10] = (uint32_t)r10; s.rf[11] = (uint32_t)r11;
    s.rf[12] = (uint32_t)r12; s.rf[13] = (uint32_t)r13;
    s.rf[14] = (uint32_t)r14; s.rf[15] = (uint32_t)r15;
    s.acc = (uint32_t)acc; s.link = (uint32_t)link; s.flags = (uint32_t)flags;
    cs_pe_seen[pe] = true;
}

extern "C" void tb_cosim_spad(int run, int toff, int is_wr, int pe, int addr, int data) {
    if ((cosim_mask & COSIM_SPAD) == 0) return;
    cs_spad_cur.push_back(CosimSpadEv{is_wr, pe, addr, (uint32_t)data});
}

extern "C" void tb_cosim_cycle_end(int run, int toff) {
    if (cosim_mask == 0) return;
    cs_cycle_end(run, toff);
}

extern "C" void tb_cosim_run_end(int run) {
    if (cosim_mask == 0) return;
    cs_run = -1;
}

extern "C" void tb_cosim_dma(int run, int dir_in, int addr, int nwords) {
    (void)run; (void)dir_in; (void)addr; (void)nwords;
    if ((cosim_mask & COSIM_DMA) == 0) return;
    // No VP DMA reference in this MVP; the mask bit gates recording only.
}

extern "C" void tb_cosim_commit(long long cyc, long long pc, int inst) {
    (void)cyc; (void)pc; (void)inst;
    if ((cosim_mask & COSIM_COMMIT) == 0) return;
    // No VP commit (ISA) reference in this MVP; gated for future extension.
}

// Synthetic self-test that exercises the exact gather/step/compare/report path
// without RTL or VP: feeds known per-PE state through the same tb_cosim_* hooks
// and uses a deterministic synthetic reference. `pass` -> [COSIM] PASS ;
// `mismatch` -> injects one wrong rf[2] on pe 5, ct 1 and reports it.
static int cs_selftest(const std::string& mode) {
    cosim_synth = true;
    cosim_mask = COSIM_RF | COSIM_ACC;
    const bool inject = (mode == "mismatch");
    std::fprintf(stderr, "[COSIM] selftest mode=%s mask=0x%x context=%d\n",
                 mode.c_str(), cosim_mask, cosim_context);

    tb_cosim_run_begin(0, 0, 3);
    for (int toff = 0; toff < 3; toff++) {
        for (int pe = 0; pe < CS_MAX_PE; pe++) {
            uint32_t rf[16];
            for (int r = 0; r < 16; r++) rf[r] = cs_synth_reg(0, toff, pe, r);
            if (inject && toff == 1 && pe == 5) rf[2] ^= 0xdeadbeefu;
            tb_cosim_pe(0, toff, pe,
                        (int)rf[0], (int)rf[1], (int)rf[2], (int)rf[3],
                        (int)rf[4], (int)rf[5], (int)rf[6], (int)rf[7],
                        (int)rf[8], (int)rf[9], (int)rf[10], (int)rf[11],
                        (int)rf[12], (int)rf[13], (int)rf[14], (int)rf[15],
                        (int)(uint32_t)(pe * 3 + toff), pe, (pe & 1));
        }
        tb_cosim_cycle_end(0, toff);
    }
    tb_cosim_run_end(0);

    std::fprintf(stderr, "[COSIM] PASS runs=%llu cycles=%llu\n",
                 (unsigned long long)cs_runs_total, (unsigned long long)cs_cycles_total);
    return 0;
}

static void tick() {
    dut->clk_i = 0;
    dut->eval();
    dut->clk_i = 1;
    dut->eval();
}

static std::vector<uint8_t> load_bin(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { std::fprintf(stderr, "cannot open %s\n", path.c_str()); std::exit(1); }
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)),
                                std::istreambuf_iterator<char>());
}

// -----------------------------------------------------------------------------
// C-FNPROF@1: zero-perturbation function profiler (testbench side)
//
// 只在 testbench 内存里累加：每拍读 dbg_pc_o（最近提交指令 PC）与 dbg_perf_o
// （CGRA 计数器只读 taps）；PC 变化时把「距上次变化的拍数」和「10 个计数器
// 增量」记到上一个 PC 所属函数的桶。不改固件、不进总线、不开波形、不写逐拍
// 日志，运行结束一次性落 CSV。函数区间来自 ELF 符号表（tools/fn_prof_syms.py）：
//   <hex_start> <hex_size> <name>
// -----------------------------------------------------------------------------
struct FnRange { uint64_t start, end; std::string name; };

static const char* kFnProfName[10] = {
    "cgra_cycles", "array_busy", "inst_issued", "inst_nop", "dma_beats",
    "shuf", "state_dma", "state_cpu", "agu_busy", "bus_busy"
};

static bool load_fn_ranges(const std::string& path, std::vector<FnRange>& out) {
    std::ifstream f(path);
    if (!f) {
        std::fprintf(stderr, "[tb] fn-prof: cannot open syms %s\n", path.c_str());
        return false;
    }
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream is(line);
        std::string a, sz, nm;
        if (!(is >> a >> sz >> nm)) continue;
        uint64_t st = std::strtoull(a.c_str(), nullptr, 16);
        uint64_t len = std::strtoull(sz.c_str(), nullptr, 16);
        if (len == 0) continue;
        out.push_back(FnRange{st, st + len, nm});
    }
    std::sort(out.begin(), out.end(), [](const FnRange& x, const FnRange& y) {
        return x.start < y.start;
    });
    return true;
}

struct Image { std::string path; uint64_t addr; };

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);

    std::vector<Image> images;
    std::string dump_path;
    uint64_t max_cycles = 200000000ull;
    uint64_t trace_every = 0;
    uint64_t pc_hist_every = 0;   // --pc-hist N：每 N 拍采样一次 PC
    bool fn_prof = false;         // --fn-prof：C-FNPROF@1 逐拍函数归因
    std::string fn_syms_path;     // --fn-syms <file>：ELF 函数区间表
    std::string fn_prof_out;      // --fn-prof-out <csv>（默认 <dump>.fnprof.csv）
    uint32_t results_addr = 0x80002000u;
    uint32_t nwords = 0;
    // DDR4-3200 fast-model defaults = M profile (rank: DDR4-3200AA, 8B/64B):
    // rd_base 8, wr_base 6, single-beat extra 30, row/refresh tail +80 @ 5%.
    // All transactions (CPU + CGRA) are modelled unless overridden.  Pass
    // `--mem-rd-base 0 --mem-wr-base 0 --mem-single-extra 0 --mem-tail-add 0
    // --mem-tail-pct 0` to get the old ideal (1 beat/cycle) storage.
    int mem_rd_base = 8, mem_wr_base = 6, mem_single_extra = 30;
    int mem_tail_add = 80, mem_tail_pct = 5;
    int mem_cpu_en = 1, mem_cgra_en = 1;
    std::string trace_spec;
    std::string trace_path;
    std::string co_sim_spec;
    std::string co_sim_selftest;

    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) { std::fprintf(stderr, "missing value for %s\n", a.c_str()); std::exit(1); }
            return argv[++i];
        };
        if (a == "--load") {
            std::string spec = next();
            size_t at = spec.rfind('@');
            if (at == std::string::npos) { std::fprintf(stderr, "bad --load %s\n", spec.c_str()); return 1; }
            images.push_back({spec.substr(0, at), std::strtoull(spec.c_str() + at + 1, nullptr, 0)});
        } else if (a == "--dump") dump_path = next();
        else if (a == "--max-cycles") max_cycles = std::strtoull(next().c_str(), nullptr, 0);
        else if (a == "--results") results_addr = (uint32_t)std::strtoul(next().c_str(), nullptr, 0);
        else if (a == "--nwords") nwords = (uint32_t)std::strtoul(next().c_str(), nullptr, 0);
        else if (a == "--mem-rd-base") mem_rd_base = (int)std::strtol(next().c_str(), nullptr, 0);
        else if (a == "--mem-wr-base") mem_wr_base = (int)std::strtol(next().c_str(), nullptr, 0);
        else if (a == "--mem-single-extra") mem_single_extra = (int)std::strtol(next().c_str(), nullptr, 0);
        else if (a == "--mem-tail-add") mem_tail_add = (int)std::strtol(next().c_str(), nullptr, 0);
        else if (a == "--mem-tail-pct") mem_tail_pct = (int)std::strtol(next().c_str(), nullptr, 0);
        else if (a == "--mem-cpu-en") mem_cpu_en = (int)std::strtol(next().c_str(), nullptr, 0);
        else if (a == "--mem-cgra-en") mem_cgra_en = (int)std::strtol(next().c_str(), nullptr, 0);
        else if (a == "--trace-pc") trace_every = std::strtoull(next().c_str(), nullptr, 0);
        else if (a == "--pc-hist") pc_hist_every = std::strtoull(next().c_str(), nullptr, 0);
        else if (a == "--fn-prof") fn_prof = true;
        else if (a == "--fn-syms") fn_syms_path = next();
        else if (a == "--fn-prof-out") fn_prof_out = next();
        else if (a == "--trace") trace_spec = next();
        else if (a == "--trace-file") trace_path = next();
        else if (a == "--trace-from") trace_from = std::strtoull(next().c_str(), nullptr, 0);
        else if (a == "--trace-to") trace_to = std::strtoull(next().c_str(), nullptr, 0);
        else if (a == "--co-sim") co_sim_spec = next();
        else if (a == "--co-sim-context") cosim_context = (int)std::strtol(next().c_str(), nullptr, 0);
        else if (a == "--co-sim-mirror") {
            std::string m = next();
            if (m == "cgracc_dot" || m == "cgracc-dot") cosim_mirror = COSIM_MIRROR_CGRACC_DOT;
            else { std::fprintf(stderr, "bad --co-sim-mirror '%s' (want cgracc_dot)\n", m.c_str()); return 1; }
        }
        else if (a == "--co-sim-selftest") co_sim_selftest = next();
    }

    if (cosim_context < 0) cosim_context = 0;
    if (fn_prof && fn_syms_path.empty()) {
        std::fprintf(stderr, "[tb] --fn-prof requires --fn-syms <syms-file>\n");
        return 1;
    }
    if (!co_sim_selftest.empty()) return cs_selftest(co_sim_selftest);
    if (!co_sim_spec.empty()) {
        cosim_mask = cs_parse_mask(co_sim_spec);
        if (cosim_mask != 0)
            std::fprintf(stderr, "[tb] co-sim mask=0x%x context=%d mirror=%s\n",
                         cosim_mask, cosim_context,
                         cosim_mirror == COSIM_MIRROR_CGRACC_DOT ? "cgracc_dot" : "none");
    }

    if (images.empty()) {
        std::fprintf(stderr, "no images; use --load file@addr\n");
        return 1;
    }

    if (!trace_spec.empty()) trace_mask = parse_trace_mask(trace_spec);
    if (trace_mask != 0) {
        trace_fp = trace_path.empty() ? stderr : std::fopen(trace_path.c_str(), "w");
        if (!trace_fp) {
            std::fprintf(stderr, "cannot open trace file %s\n", trace_path.c_str());
            return 1;
        }
        std::setvbuf(trace_fp, nullptr, _IOLBF, 0);
        std::fprintf(stderr, "[tb] trace mask=0x%x from=%llu to=%llu -> %s\n",
                     trace_mask, (unsigned long long)trace_from,
                     (unsigned long long)trace_to,
                     trace_path.empty() ? "stderr" : trace_path.c_str());
    } else if (!trace_path.empty()) {
        std::fprintf(stderr, "[tb] --trace-file ignored: --trace mask is empty\n");
    }

    dut = new Vgpcp_soc;
    dut->clk_i = 0;
    dut->rst_ni = 0;
    dut->ram_we = 0;
    dut->mem_rd_base = (uint8_t)mem_rd_base;
    dut->mem_wr_base = (uint8_t)mem_wr_base;
    dut->mem_single_extra = (uint8_t)mem_single_extra;
    dut->mem_tail_add = (uint8_t)mem_tail_add;
    dut->mem_tail_pct = (uint8_t)mem_tail_pct;
    dut->mem_cpu_en = (uint8_t)(mem_cpu_en != 0);
    dut->mem_cgra_en = (uint8_t)(mem_cgra_en != 0);
    dut->eval();

    // ---- preload images while reset is asserted
    for (const auto& img : images) {
        if (img.addr & 0x7ull) {
            std::fprintf(stderr, "[tb] %s: address 0x%llx is not 8-byte aligned\n",
                         img.path.c_str(), (unsigned long long)img.addr);
            return 2;
        }
        std::vector<uint8_t> data = load_bin(img.path);
        uint32_t words = (uint32_t)((data.size() + 7) / 8);
        data.resize(words * 8, 0);
        uint32_t base = (uint32_t)(img.addr >> 3);
        for (uint32_t w = 0; w < words; w++) {
            uint64_t v = 0;
            for (int b = 0; b < 8; b++) v |= (uint64_t)data[w * 8 + b] << (8 * b);
            dut->ram_we = 1;
            dut->ram_waddr = (uint32_t)(base + w) & 0x7FFFFF;
            dut->ram_wdata = v;
            tick();
        }
        dut->ram_we = 0;
        std::fprintf(stderr, "[tb] loaded %-40s %8zu bytes @ 0x%08llx\n",
                     img.path.c_str(), data.size(), (unsigned long long)img.addr);
    }

    // ---- release reset
    for (int i = 0; i < 4; i++) tick();
    dut->rst_ni = 1;
    for (int i = 0; i < 4; i++) tick();

    // ---- C-FNPROF@1 状态（reset 后、主循环前取初值）
    std::vector<FnRange> fn_ranges;
    std::vector<uint64_t> fn_cyc, fn_entries;
    std::vector<std::array<uint64_t, 10>> fn_cnt;
    size_t fn_unk = 0, fn_cur = 0;
    uint64_t fn_last_pc = 0, fn_last_cyc = 0;
    std::array<uint32_t, 10> fn_prev_cnt{};
    if (fn_prof) {
        if (!load_fn_ranges(fn_syms_path, fn_ranges)) return 1;
        fn_unk = fn_ranges.size();
        fn_cyc.assign(fn_unk + 1, 0);
        fn_cnt.assign(fn_unk + 1, std::array<uint64_t, 10>{});
        fn_entries.assign(fn_unk + 1, 0);
        fn_cur = fn_unk;
        for (int k = 0; k < 10; k++) fn_prev_cnt[k] = (uint32_t)dut->dbg_perf_o[k];
        std::fprintf(stderr, "[tb] fn-prof: %zu symbols <- %s\n",
                     fn_ranges.size(), fn_syms_path.c_str());
    }

    uint64_t cycles = 0;
    // ---- PC 采样直方图（--pc-hist N）：每 N 拍取一次 PC 累加计数
    // 目的：给“周期都花在哪个函数”一个可量化的答案，而不必开全量指令 trace
    // （全量 trace 每条指令一次 $fwrite，本身就把仿真拖慢 ~1.7x）。
    // 输出按次数降序的 (count, pc) 行到 stderr 与 <dump>.pchist，配合
    // `riscv64-linux-gnu-nm -n` 即可归属到函数。
    std::map<uint64_t, uint64_t> pc_hist;   // pc -> 采样次数
    while (!dut->exit_o && cycles < max_cycles) {
        tick();
        cycles++;
        if ((cycles % 10000000ull) == 0)
            std::fprintf(stderr, "[tb] %llu cycles...\n", (unsigned long long)cycles);
        if (trace_every && (cycles % trace_every) == 0)
            std::fprintf(stderr, "[pc] cyc=%llu pc=0x%016llx\n",
                         (unsigned long long)cycles, (unsigned long long)dut->dbg_pc_o);
        if (pc_hist_every && (cycles % pc_hist_every) == 0)
            pc_hist[(uint64_t)dut->dbg_pc_o]++;
        if (fn_prof) {
            uint64_t pc = (uint64_t)dut->dbg_pc_o;
            if (pc != fn_last_pc) {
                fn_cyc[fn_cur] += cycles - fn_last_cyc;
                for (int k = 0; k < 10; k++) {
                    uint32_t now = (uint32_t)dut->dbg_perf_o[k];
                    uint32_t dd = (now >= fn_prev_cnt[k]) ? (now - fn_prev_cnt[k]) : now;
                    fn_cnt[fn_cur][k] += dd;
                    fn_prev_cnt[k] = now;
                }
                fn_last_pc = pc;
                fn_last_cyc = cycles;
                size_t lo = 0, hi = fn_ranges.size();
                while (lo < hi) {
                    size_t mid = (lo + hi) / 2;
                    if (fn_ranges[mid].start <= pc) lo = mid + 1;
                    else hi = mid;
                }
                size_t nb = fn_unk;
                if (lo > 0 && pc < fn_ranges[lo - 1].end) nb = lo - 1;
                if (nb != fn_cur) fn_entries[nb]++;
                fn_cur = nb;
            }
        }
        {
            static uint32_t last_snap = 0xFFFFFFFFu;
            uint32_t snap = dut->dbg_cgra_o;
            if (std::getenv("CGRA_DMA_TRACE") && snap != last_snap) {
                std::fprintf(stderr, "[cgdbg] snap=%08x len=%u beat=%u left=%u\n",
                             snap, (snap >> 22) & 0x1FF, (snap >> 9) & 0x1FF, snap & 0xFFFF);
                last_snap = snap;
            }
        }

    }

    // C-FNPROF@1 收尾：结算最后一段并一次性落 CSV
    if (fn_prof) {
        fn_cyc[fn_cur] += cycles - fn_last_cyc;
        for (int k = 0; k < 10; k++) {
            uint32_t now = (uint32_t)dut->dbg_perf_o[k];
            uint32_t dd = (now >= fn_prev_cnt[k]) ? (now - fn_prev_cnt[k]) : now;
            fn_cnt[fn_cur][k] += dd;
        }
        std::vector<size_t> ord;
        for (size_t b = 0; b < fn_unk + 1; b++)
            if (fn_cyc[b] > 0 || fn_entries[b] > 0) ord.push_back(b);
        std::sort(ord.begin(), ord.end(), [&](size_t x, size_t y) {
            return fn_cyc[x] > fn_cyc[y];
        });
        std::string out_path = fn_prof_out;
        if (out_path.empty()) {
            out_path = dump_path.empty() ? std::string("fnprof.csv")
                                         : dump_path + ".fnprof.csv";
        }
        std::ofstream fo(out_path);
        fo << "# C-FNPROF@1 cycles=" << cycles << " funcs=" << ord.size()
           << " syms=" << fn_syms_path << "\n";
        fo << "name,start,cycles";
        for (int k = 0; k < 10; k++) fo << "," << kFnProfName[k];
        fo << ",entries\n";
        for (size_t b : ord) {
            if (b == fn_unk) fo << "??,0";
            else fo << fn_ranges[b].name << ",0x" << std::hex
                    << fn_ranges[b].start << std::dec;
            fo << "," << fn_cyc[b];
            for (int k = 0; k < 10; k++) fo << "," << fn_cnt[b][k];
            fo << "," << fn_entries[b] << "\n";
        }
        std::fprintf(stderr, "\n[tb] fn-prof: %zu funcs, %llu cycles -> %s\n",
                     ord.size(), (unsigned long long)cycles, out_path.c_str());
        for (size_t i = 0; i < ord.size() && i < 10; i++) {
            size_t b = ord[i];
            std::fprintf(stderr, "[fnprof] %6.2f%% %9llu  %s\n",
                         100.0 * (double)fn_cyc[b] / (double)(cycles ? cycles : 1),
                         (unsigned long long)fn_cyc[b],
                         b == fn_unk ? "??" : fn_ranges[b].name.c_str());
        }
    }

    // 采样直方图落盘：每行 "count pc"，按次数降序（与 dump 同目录，.pchist 后缀）
    if (pc_hist_every && !pc_hist.empty() && !dump_path.empty()) {
        std::vector<std::pair<uint64_t, uint64_t>> rows;   // (count, pc)
        for (const auto& kv : pc_hist) rows.emplace_back(kv.second, kv.first);
        std::sort(rows.begin(), rows.end(),
                  [](const std::pair<uint64_t, uint64_t>& a,
                     const std::pair<uint64_t, uint64_t>& b) { return a.first > b.first; });
        std::ofstream hp(dump_path + ".pchist");
        hp << "# pc-hist every " << pc_hist_every << " cycles, "
           << rows.size() << " distinct pcs\n";
        for (const auto& r : rows)
            hp << r.first << " 0x" << std::hex << r.second << std::dec << "\n";
        std::fprintf(stderr, "\n[tb] pc-hist: %zu distinct PCs -> %s.pchist\n",
                     rows.size(), dump_path.c_str());
        for (size_t i = 0; i < rows.size() && i < 15; i++)
            std::fprintf(stderr, "[pchist] %8llu  0x%llx\n",
                         (unsigned long long)rows[i].first,
                         (unsigned long long)rows[i].second);
    }

    std::ostringstream os;
    os << "cycles " << cycles << "\n";
    if (!dut->exit_o) {
        os << "timeout 1\n";
    } else {
        os << "timeout 0\n";
        os << "exit_code " << std::hex << dut->exit_code_o << "\n";
    }

    // let any store still resident in the write-through buffer land before the
    // backdoor reads the result area
    for (int i = 0; i < 256; i++) tick();

    for (uint32_t i = 0; i < nwords; i++) {
        dut->ram_raddr = (uint32_t)((results_addr >> 3) + i) & 0x7FFFFF;
        dut->eval();
        std::printf("word %u 0x%016llx\n", i, (unsigned long long)dut->ram_rdata);
        os << "word " << i << " 0x" << std::hex << std::setw(16) << std::setfill('0')
           << (unsigned long long)dut->ram_rdata << std::dec << "\n";
    }

    if (!dump_path.empty()) {
        std::ofstream f(dump_path);
        f << os.str();
    }

    std::fprintf(stderr, "\n[tb] %s after %llu cycles\n",
                 dut->exit_o ? "exit" : "TIMEOUT", (unsigned long long)cycles);

    if (cosim_mask != 0)
        std::fprintf(stderr, "[COSIM] PASS runs=%llu cycles=%llu\n",
                     (unsigned long long)cs_runs_total, (unsigned long long)cs_cycles_total);

    if (trace_fp && trace_fp != stderr) std::fclose(trace_fp);

    delete dut;
    return 0;
}
