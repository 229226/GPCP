// Verilator 版 cgracc_target_* HAL：把编译器生成的主机桩直接跑在真实 RTL 上。
//
// 与 sim_hal 的区别：这里驱动的是 cgra_top_tiled 的真实端口（host_imem_*、
// host_spad_*、wr_addr 控制寄存器），不是软件模型。
//
// tiled 没有 imem_base（每次 run 的 PC 都从 0 开始），所以：
//   load_segment 只把段缓存在主机侧；
//   run_row(row) 把该段铺到 IMEM 的 row 0，再从 0 跑 cycles 拍。
#include "Vtb_tiled.h"
#include "verilated.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

extern "C" {
#include "host_stubs.c"
}

static Vtb_tiled *dut;
static vluint64_t sim_time = 0;

static void tick() {
    dut->clk = 0;
    dut->eval();
    sim_time++;
    dut->clk = 1;
    dut->eval();
    sim_time++;
}

static void tick_n(int n) { for (int i = 0; i < n; i++) tick(); }

static void load_inst(int tile, int row, uint64_t w) {
    dut->host_imem_we = 1;
    dut->host_imem_tile = tile & 0xF;
    dut->host_imem_addr = row & 0x1FF;
    dut->host_imem_data = w;
    tick();
    dut->host_imem_we = 0;
}

static void spad_write(int tile, int bank, int word, uint32_t v) {
    dut->host_spad_we = 1;
    dut->host_spad_tile = tile & 0xF;
    dut->host_spad_bank = bank & 1;
    dut->host_spad_word = word & 0x3F;
    dut->host_spad_wdata = v;
    tick();
    dut->host_spad_we = 0;
}

static uint32_t spad_read(int tile, int bank, int word) {
    dut->host_spad_tile = tile & 0xF;
    dut->host_spad_bank = bank & 1;
    dut->host_spad_word = word & 0x3F;
    dut->host_spad_re = 1;
    tick();
    dut->host_spad_re = 0;
    tick();
    return dut->host_spad_rdata;
}

static void run_cycles(uint32_t cycles) {
    dut->wr_en = 1;
    dut->wr_addr = 0x0004;
    dut->wr_data = (uint64_t)(cycles & 0xFFFF);
    tick();
    dut->wr_en = 1;
    dut->wr_addr = 0x0000;
    dut->wr_data = 1;
    tick();
    dut->wr_en = 0;
    for (int i = 0; i < 200000 && !dut->done; i++) tick();
    tick();
}

/* ---- cgracc_target_* HAL ---- */
static std::map<uint32_t, std::vector<uint64_t> > g_segs;

extern "C" int cgracc_target_upload(uintptr_t base, uint32_t spad_word,
                                    const uint32_t *src, uint32_t words) {
    (void)base;
    for (uint32_t i = 0; i < words; i++) {
        uint32_t a = spad_word + i;
        spad_write(0, (a >> 6) & 1, a & 0x3F, src[i]);
    }
    return 0;
}

extern "C" int cgracc_target_download(uintptr_t base, uint32_t spad_word,
                                      uint32_t *dst, uint32_t words) {
    (void)base;
    for (uint32_t i = 0; i < words; i++) {
        uint32_t a = spad_word + i;
        dst[i] = spad_read(0, (a >> 6) & 1, a & 0x3F);
    }
    return 0;
}

extern "C" int cgracc_target_load_segment(uintptr_t base, const uint64_t *seg,
                                          uint32_t words, uint32_t word_offset) {
    (void)base;
    g_segs[word_offset] = std::vector<uint64_t>(seg, seg + words);
    return 0;
}

extern "C" int cgracc_target_load_segment_bank(uintptr_t base, const uint64_t *seg,
                                               uint32_t words, uint32_t word_offset,
                                               uint32_t bank) {
    (void)bank;
    return cgracc_target_load_segment(base, seg, words, word_offset);
}

extern "C" int cgracc_target_run(uintptr_t base, const uint64_t *prog,
                                 uint32_t prog_words, uint32_t cycles) {
    (void)base; (void)prog;
    run_cycles(cycles);
    return 0;
}

extern "C" int cgracc_target_run_row(uintptr_t base, uint32_t row, uint32_t cycles) {
    (void)base;
    uint32_t off = row * 16u;
    std::map<uint32_t, std::vector<uint64_t> >::iterator it = g_segs.find(off);
    if (it == g_segs.end()) return 1;
    for (size_t k = 0; k < it->second.size(); k++) {
        load_inst((int)(k % 16), (int)(k / 16), it->second[k]);
    }
    run_cycles(cycles);
    return 0;
}

extern "C" int cgracc_target_run_row_bank(uintptr_t base, uint32_t row,
                                          uint32_t cycles, uint32_t bank) {
    (void)bank;
    return cgracc_target_run_row(base, row, cycles);
}

extern "C" int cgracc_target_reg_write(uintptr_t base, uint32_t reg, uint32_t value) {
    (void)base;
    if (reg == 0x7Cu) {
        dut->wr_en = 1;
        dut->wr_addr = 0x007C;
        dut->wr_data = value;
        tick();
        dut->wr_en = 0;
    }
    return 0;
}

static void report(const char *name, double got, double exp, int *bad) {
    double d = got > exp ? got - exp : exp - got;
    if (!(d < 1e-3)) (*bad)++;
    printf("%-11s out=%.6f exp=%.6f diff=%.2e %s\n",
           name, got, exp, d, d < 1e-3 ? "PASS" : "FAIL");
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    dut = new Vtb_tiled;
    dut->rst_n = 0;
    tick_n(4);
    dut->rst_n = 1;
    tick_n(2);

    int bad = 0;
    // 1) 单链归约（分支循环）：out = Σ a[i]*b[i]
    {
        double a[8], b[8], out = -1;
        for (int i = 0; i < 8; i++) { a[i] = 0.01 * (i + 1); b[i] = 0.02 * (8 - i); }
        double exp = 0;
        for (int i = 0; i < 8; i++) exp += a[i] * b[i];
        dot8_plain(a, b, &out);
        report("dot8_plain", out, exp, &bad);
    }
    // 2) 多累加器（两条独立链）：out[0]=Σa·b, out[1]=Σc·d
    {
        double a[4], b[4], c[4], d[4], out[2] = {-1, -1};
        for (int i = 0; i < 4; i++) {
            a[i] = 0.01 * (i + 1); b[i] = 0.02 * (i + 1);
            c[i] = 0.03 * (i + 1); d[i] = 0.01 * (i + 1);
        }
        double e0 = 0, e1 = 0;
        for (int i = 0; i < 4; i++) { e0 += a[i] * b[i]; e1 += c[i] * d[i]; }
        dot2(a, b, c, d, out);
        report("dot2.out0", out[0], e0, &bad);
        report("dot2.out1", out[1], e1, &bad);
    }
    // 3) FIR 多 tap + 步长：4 组 × 3 tap，x 步长 2
    {
        double h[3], x[24], out = -1;
        for (int i = 0; i < 3; i++) h[i] = 0.01 * (i + 1);
        for (int i = 0; i < 24; i++) x[i] = 0.01 * (i + 1);
        double exp = 0;
        for (int g = 0; g < 4; g++)
            for (int k = 0; k < 3; k++) exp += h[k] * x[2 * (g * 3 + k)];
        fir4(h, x, &out);
        report("fir4", out, exp, &bad);
    }
    // 4) 不同 trip 双链：dot4 + dot8 分两个 phase
    {
        double a[4], b[4], c[8], d[8], out[2] = {-1, -1};
        for (int i = 0; i < 4; i++) {
            a[i] = 0.01 * (i + 1); b[i] = 0.02 * (4 - i);
        }
        for (int i = 0; i < 8; i++) {
            c[i] = 0.01 * (i + 1); d[i] = 0.02 * (8 - i);
        }
        double e0 = 0, e1 = 0;
        for (int i = 0; i < 4; i++) e0 += a[i] * b[i];
        for (int i = 0; i < 8; i++) e1 += c[i] * d[i];
        twotrip(a, b, c, d, out);
        report("twotrip.o0", out[0], e0, &bad);
        report("twotrip.o1", out[1], e1, &bad);
    }
    // 5) 常数乘数操作数（invariant 流）+ Q 缩放：dot4 + Σ x[i]*3
    {
        double a[4], b[4], x[8], out[2] = {-1, -1};
        for (int i = 0; i < 4; i++) {
            a[i] = 0.01 * (i + 1); b[i] = 0.02 * (i + 1);
        }
        double e1 = 0;
        for (int i = 0; i < 8; i++) { x[i] = 0.01 * (i + 1); e1 += x[i] * 3.0; }
        double e0 = 0;
        for (int i = 0; i < 4; i++) e0 += a[i] * b[i];
        mixc(a, b, x, out);
        report("mixc.out0", out[0], e0, &bad);
        report("mixc.out1", out[1], e1, &bad);
    }
    // 6) 4 条同 trip 独立链（矩阵向量乘）：自动拆 2+2 phase
    {
        double m[16], x[4], y[4] = {-1, -1, -1, -1};
        for (int i = 0; i < 16; i++) m[i] = 0.01 * ((i * 7) % 11 + 1);
        for (int i = 0; i < 4; i++) x[i] = 0.02 * (i + 1);
        double exp[4] = {0, 0, 0, 0};
        for (int i = 0; i < 4; i++)
            for (int k = 0; k < 4; k++) exp[i] += m[i * 4 + k] * x[k];
        matvec4(m, x, y);
        for (int i = 0; i < 4; i++) {
            char nm[16];
            std::snprintf(nm, sizeof nm, "matvec4.y%d", i);
            report(nm, y[i], exp[i], &bad);
        }
    }
    return bad ? 1 : 0;
}
