// Functional smoke test for cgra_top_tiled (Verilator harness).
//
// Verilator 5.035 cannot handle the iverilog path here (always_comb array
// indexing), and the project already standardises on Verilator, so the test
// is a C++ harness with the same five checks:
//   1. host microcode load into per-tile IMEM
//   2. per-tile PC stepping
//   3. ALU writeback to the local RF
//   4. microcode-embedded jump target (jtgt)
//   5. private per-tile scratchpad isolation
#include "Vtb_tiled.h"
#include "verilated.h"

#include <cstdio>
#include <cstdint>
#include <string>

static Vtb_tiled *dut;
static vluint64_t sim_time = 0;
static int errors = 0;

static void tick() {
  dut->clk = 0;
  dut->eval();
  sim_time++;
  dut->clk = 1;
  dut->eval();
  sim_time++;
}

static void tick_n(int n) {
  for (int i = 0; i < n; i++) tick();
}

// ---- instruction encoding (mirrors the RTL bit fields) ----
static const uint8_t OP_NOP = 0;
static const uint8_t OP_MOV = 1;
static const uint8_t OP_ADD = 2;
static const uint8_t OP_LD  = 14;
static const uint8_t OP_ST  = 15;

static const uint8_t SRC_ZERO = 20;
static const uint8_t SRC_IMM  = 21;

static uint64_t enc(uint8_t op, uint8_t sa, uint8_t sb, uint8_t dst,
                    uint16_t imm, bool jmp, uint16_t jtgt) {
  uint64_t w = 0;
  w |= (uint64_t)(op  & 0xF);
  w |= (uint64_t)(sa  & 0x1F) << 4;
  w |= (uint64_t)(sb  & 0x1F) << 9;
  w |= (uint64_t)(dst & 0xF)  << 14;
  w |= (uint64_t)imm          << 18;
  w |= (uint64_t)(jmp ? 1 : 0) << 34;
  w |= (uint64_t)(jtgt & 0x7FF) << 35;
  return w;
}

static void load_inst(int tile, int row, uint64_t w) {
  dut->host_imem_we   = 1;
  dut->host_imem_tile = tile & 0xF;
  dut->host_imem_addr = row & 0x1FF;
  dut->host_imem_data = w;
  tick();
  dut->host_imem_we = 0;
}

static void preload_rf(int tile, int idx, uint32_t v) {
  dut->host_dbg_tile  = tile & 0xF;
  dut->host_dbg_we    = 1;
  dut->host_dbg_waddr = idx & 0x1F;
  dut->host_dbg_wdata = v;
  tick();
  dut->host_dbg_we = 0;
}

static uint32_t read_rf(int tile, int idx) {
  dut->host_dbg_tile  = tile & 0xF;
  dut->host_dbg_raddr = idx & 0x1F;
  dut->eval();
  return dut->host_dbg_rdata;
}

static void check_rf(int tile, int idx, uint32_t exp, const char *name) {
  uint32_t got = read_rf(tile, idx);
  if (got != exp) {
    printf("FAIL %-28s tile=%d r%d got=%08x exp=%08x\n", name, tile, idx, got, exp);
    errors++;
  } else {
    printf("PASS %-28s tile=%d r%d = %08x\n", name, tile, idx, got);
  }
}

static void run(int cycles) {
  dut->wr_en   = 1;
  dut->wr_addr = 0x0004;
  dut->wr_data = (uint64_t)(cycles & 0xFFFF);
  tick();
  dut->wr_en   = 1;
  dut->wr_addr = 0x0000;
  dut->wr_data = 1;
  tick();
  dut->wr_en = 0;
  for (int i = 0; i < 10000 && !dut->done; i++) tick();
  tick();
}

int main(int argc, char **argv) {
  Verilated::commandArgs(argc, argv);
  dut = new Vtb_tiled;

  dut->rst_n = 0;
  tick_n(4);
  dut->rst_n = 1;
  tick_n(2);

  // ---- test 1: MOV immediate, all tiles ----
  for (int t = 0; t < 16; t++) {
    load_inst(t, 0, enc(OP_MOV, SRC_IMM, SRC_ZERO, 0, 0x1234, false, 0));
    load_inst(t, 1, enc(OP_NOP, SRC_ZERO, SRC_ZERO, 0, 0, false, 0));
  }
  run(4);
  check_rf(0, 0, 0x00001234, "mov imm r0");
  check_rf(15, 0, 0x00001234, "mov imm r0 all tiles");

  // ---- test 2: ADD of two immediates ----
  for (int t = 0; t < 16; t++)
    load_inst(t, 0, enc(OP_ADD, SRC_IMM, SRC_IMM, 1, 0x0010, false, 0));
  run(4);
  check_rf(0, 1, 0x00000020, "add imm+imm r1");

  // ---- test 3: embedded jump target ----
  for (int t = 0; t < 16; t++) {
    load_inst(t, 0, enc(OP_MOV, SRC_IMM, SRC_ZERO, 2, 0x0055, true, 3));
    load_inst(t, 1, enc(OP_MOV, SRC_IMM, SRC_ZERO, 2, 0x00AA, false, 0));
    load_inst(t, 2, enc(OP_MOV, SRC_IMM, SRC_ZERO, 2, 0x00BB, false, 0));
    load_inst(t, 3, enc(OP_MOV, SRC_IMM, SRC_ZERO, 3, 0x0077, false, 0));
  }
  preload_rf(0, 2, 0xDEADBEEF);
  preload_rf(0, 3, 0xDEADBEEF);
  run(6);
  check_rf(0, 2, 0x00000055, "jump skips rows 1-2");
  check_rf(0, 3, 0x00000077, "jump lands on row 3");

  // ---- test 4: per-tile independence ----
  load_inst(0, 0, enc(OP_MOV, SRC_IMM, SRC_ZERO, 4, 0x1111, false, 0));
  load_inst(1, 0, enc(OP_MOV, SRC_IMM, SRC_ZERO, 4, 0x2222, false, 0));
  load_inst(2, 0, enc(OP_MOV, SRC_IMM, SRC_ZERO, 4, 0x3333, false, 0));
  run(3);
  check_rf(0, 4, 0x00001111, "per-tile program 0");
  check_rf(1, 4, 0x00002222, "per-tile program 1");
  check_rf(2, 4, 0x00003333, "per-tile program 2");

  // ---- test 5: private scratchpad isolation ----
  for (int t = 0; t < 16; t++) {
    load_inst(t, 0, enc(OP_MOV, SRC_IMM, SRC_ZERO, 6, (uint16_t)(t + 1), false, 0));
    load_inst(t, 1, enc(OP_ST,  6, SRC_ZERO, 0, 0x0000, false, 0));
    // the bank's rdata is registered, so LD needs one NOP after ST
    load_inst(t, 2, enc(OP_NOP, SRC_ZERO, SRC_ZERO, 0, 0x0000, false, 0));
    load_inst(t, 3, enc(OP_LD,  SRC_ZERO, SRC_ZERO, 5, 0x0000, false, 0));
  }
  run(8);
  check_rf(0,  5, 0x00000001, "private spad tile 0");
  check_rf(5,  5, 0x00000006, "private spad tile 5");
  check_rf(15, 5, 0x00000010, "private spad tile 15");

  printf("\n");
  if (errors == 0) printf("RESULT: PASS (5 groups)\n");
  else             printf("RESULT: FAIL (%d errors)\n", errors);

  delete dut;
  return errors == 0 ? 0 : 1;
}
