// -----------------------------------------------------------------------------
// GPCP CGRA (chip B) - global definitions, IEEE-754 binary32 data path
//
// Same array geometry / routing / ISA shape as the int32 chip-A package, but
// the 32-bit data path now carries raw float32 bit patterns.  Only the opcode
// space is extended by one entry (OP_DIV), so `op` grows from 4 to 5 bits.
// -----------------------------------------------------------------------------
`ifndef CGRA_PKG_SV
`define CGRA_PKG_SV

package cgra_pkg;

  // ---------------- array geometry ----------------
  parameter int CGRA_N          = 4;            // N x N PE array
  parameter int CGRA_NPES       = CGRA_N * CGRA_N;
  parameter int CGRA_DW         = 32;           // register / data path width (float32 bit pattern)
  parameter int CGRA_IMM_W      = 16;
  parameter int CGRA_IMEM_WORDS = 32768;        // 2048 cycles x 16 PEs, per bank
  parameter int CGRA_MAX_CYCLES = CGRA_IMEM_WORDS / CGRA_NPES;
  parameter int CGRA_INST_W     = 35;           // packed instruction word (5-bit op)
  parameter int CGRA_IMEM_SLOT_W = 64;          // one instruction per IMEM/AXI slot

  // ---------------- L1 取指缓存（两层微码） ----------------
  parameter int CGRA_L1_ROWS = 512;
  parameter int CGRA_L1_AW   = 9;

  // ---------------- instruction word layout (5-bit opcode) ----------------
  // [15: 0] imm      16-bit immediate / shift amount
  // [19:16] dst      destination register r0..r15
  // [24:20] src_b    operand B selector (5 bit)
  // [29:25] src_a    operand A selector (5 bit)
  // [34:30] op       opcode (5 bit, extra slot = OP_DIV)
  parameter int INST_IMM_LSB = 0;
  parameter int INST_DST_LSB = 16;
  parameter int INST_SRCB_LSB = 20;
  parameter int INST_SRCA_LSB = 25;
  parameter int INST_OP_LSB  = 30;
  parameter int INST_OP_W    = 5;

  // imm[13]=1: LD addr=operand_A[10:0], ST addr=operand_B[10:0]（间接）
  localparam int INST_IMM_IND = 13;

  // ---------------- opcodes (5 bit, IEEE-754 semantics for the float ALU) -----
  localparam logic [4:0] OP_NOP  = 5'd0;   // no write, link holds previous value
  localparam logic [4:0] OP_MOV  = 5'd1;   // dst = a          (bit copy)
  localparam logic [4:0] OP_ADD  = 5'd2;   // dst = fp32 add(a,b)
  localparam logic [4:0] OP_SUB  = 5'd3;   // dst = fp32 sub(a,b)
  localparam logic [4:0] OP_MUL  = 5'd4;   // dst = fp32 mul(a,b)
  localparam logic [4:0] OP_MAC  = 5'd5;   // acc += fp32 mul(a,b), link holds
  localparam logic [4:0] OP_LACC = 5'd6;   // acc = a
  localparam logic [4:0] OP_SHR  = 5'd7;   // dst = a >> imm[4:0] (bit op)
  localparam logic [4:0] OP_SHL  = 5'd8;   // dst = a << imm[4:0] (bit op)
  localparam logic [4:0] OP_AND  = 5'd9;   // dst = a & b      (bit op)
  localparam logic [4:0] OP_XOR  = 5'd10;  // dst = a ^ b      (bit op)
  localparam logic [4:0] OP_MAX  = 5'd11;  // dst = fp32 max(a,b)
  localparam logic [4:0] OP_MIN  = 5'd12;  // dst = fp32 min(a,b)
  localparam logic [4:0] OP_MACL = 5'd13;  // acc += a*b and emit acc to the link
  localparam logic [4:0] OP_LD   = 5'd14;  // dst = scratchpad[imm[10:0]]
  localparam logic [4:0] OP_ST   = 5'd15;  // scratchpad[imm[10:0]] = a
  localparam logic [4:0] OP_DIV  = 5'd16;  // dst = fp32 div(a,b)

  // ---------------- operand selectors (5 bit) ----------------
  localparam logic [4:0] SRC_R0   = 5'd0;
  localparam logic [4:0] SRC_N    = 5'd16;
  localparam logic [4:0] SRC_E    = 5'd17;
  localparam logic [4:0] SRC_S    = 5'd18;
  localparam logic [4:0] SRC_W    = 5'd19;
  localparam logic [4:0] SRC_ZERO = 5'd20;
  localparam logic [4:0] SRC_IMM  = 5'd21;
  localparam logic [4:0] SRC_ACC  = 5'd22;
  localparam logic [4:0] SRC_LINK = 5'd23;

  // ---------------- host register map (byte addresses) ----------------
  localparam logic [15:0] REG_CTRL       = 16'h0000;
  localparam logic [15:0] REG_STATUS     = 16'h0000;
  localparam logic [15:0] REG_NUM_CYCLES = 16'h0004;
  localparam logic [15:0] REG_CYCLE_CNT  = 16'h0008;
  localparam logic [15:0] REG_ID         = 16'h000C;
  localparam logic [15:0] REG_DMA_SRC    = 16'h0010;
  localparam logic [15:0] REG_DMA_DST    = 16'h0014;
  localparam logic [15:0] REG_DMA_LEN    = 16'h0018;
  localparam logic [15:0] REG_DMA_CTRL   = 16'h001C;
  localparam logic [15:0] REG_BUF_PAGE   = 16'h0020;
  localparam logic [15:0] REG_DMA_PAGE   = 16'h0024;
  localparam logic [15:0] REG_DMA_STRIDE = 16'h0028;
  localparam logic [15:0] REG_DMA_ROW    = 16'h002C;
  localparam logic [15:0] REG_L1_CTRL    = 16'h0030;
  localparam logic [15:0] REG_L1_SRC     = 16'h0034;
  localparam logic [15:0] REG_L1_STATUS  = 16'h0038;
  localparam logic [15:0] REG_L1_NEXT    = 16'h003C;
  localparam logic [15:0] REG_IRQ_STATUS = 16'h0040;
  localparam logic [15:0] REG_IRQ_ENABLE = 16'h0044;
  localparam logic [15:0] REG_RING_BASE  = 16'h0048;
  localparam logic [15:0] REG_RING_SIZE  = 16'h004C;
  localparam logic [15:0] REG_RING_HEAD  = 16'h0050;
  localparam logic [15:0] REG_RING_TAIL  = 16'h0054;
  localparam logic [15:0] REG_RING_CTRL  = 16'h0058;
  localparam logic [15:0] REG_RING_DONE  = 16'h005C;
  localparam logic [15:0] REG_DBG_STATE  = 16'h0060;
  localparam logic [15:0] REG_DESC_MODE  = 16'h0064;
  localparam logic [15:0] REG_PERF_CTRL  = 16'h0068;
  localparam logic [15:0] REG_ROT_ZC     = 16'h006C;
  localparam logic [15:0] REG_WIN_STATUS = 16'h0070;
  localparam logic [15:0] REG_IMEM_BANK  = 16'h0074;
  localparam logic [15:0] REG_IMEM_RUN_BANK = 16'h0078;
  localparam logic [15:0] REG_LOOP_CTRL  = 16'h007C;
  localparam logic [15:0] REG_ROT_BASE   = 16'h0080;
  localparam logic [15:0] REG_PERF_BASE  = 16'h0100;
  localparam int          ROT_ENTRIES    = 32;
  localparam int          PERF_N         = 64;

  localparam logic [31:0] DESC_STATUS_MAGIC = 32'hC0DE_0000;

  // ---------------- scratchpad (distributed, banked) ----------------
  parameter int SPAD_BANKS = 64;
  parameter int SPAD_WORDS = 32;
  parameter int SPAD_PAGES = 2;
  parameter int SPAD_BYTES = SPAD_BANKS * SPAD_WORDS * 4;   // 8 KiB
  localparam logic [15:0] REG_SPAD_BASE    = 16'hA000;
  localparam logic [15:0] REG_PE_BASE      = 16'h1000;
  localparam logic [15:0] REG_PE_HI_BASE   = 16'h1500;
  localparam logic [15:0] REG_PE_ACC       = 16'h1200;
  localparam logic [15:0] REG_PE_ACC_END   = 16'h1240;
  localparam logic [15:0] REG_IMEM_BASE    = 16'h2000;
  parameter int CGRA_IMEM_BYTES = CGRA_IMEM_WORDS * CGRA_IMEM_SLOT_W / 8;

  localparam logic [7:0]  CGRA_MAGIC   = 8'hCA;
  localparam logic [7:0]  CGRA_ISA_VER = 8'h02;   // 02 = float32 data path

  // ---------------- helpers ----------------
  function automatic logic [CGRA_INST_W-1:0] pack_inst(
      input logic [4:0]  op,
      input logic [4:0]  src_a,
      input logic [4:0]  src_b,
      input logic [3:0]  dst,
      input logic [15:0] imm
  );
    pack_inst = {op, src_a, src_b, dst, imm};   // 5+5+5+4+16 = 35 位
  endfunction

  function automatic logic [15:0] spad_addr(input logic [4:0] bank, input logic [4:0] word);
    spad_addr = {6'b0, bank, word};
  endfunction

  // ---------------- fp32 predicates / min-max ----------------
  function automatic logic fp32_isnan(input logic [31:0] a);
    fp32_isnan = (a[30:23] == 8'hFF) && (a[22:0] != 23'd0);
  endfunction

  // numeric less-than, total ordering of non-NaN values (caller filters NaN)
  function automatic logic fp32_lt(input logic [31:0] a, input logic [31:0] b);
    logic sa, sb;
    sa = a[31];
    sb = b[31];
    if (a[30:0] == 31'd0) begin
      fp32_lt = (!sb) && (b[30:0] != 31'd0);
    end else if (b[30:0] == 31'd0) begin
      fp32_lt = sa && (a[30:0] != 31'd0);
    end else if (sa != sb) begin
      fp32_lt = sa;
    end else if (sa) begin
      fp32_lt = (b[30:0] < a[30:0]);
    end else begin
      fp32_lt = (a[30:0] < b[30:0]);
    end
  endfunction

  function automatic logic [31:0] fp32_max(input logic [31:0] a, input logic [31:0] b);
    if (fp32_isnan(a))      fp32_max = b;
    else if (fp32_isnan(b)) fp32_max = a;
    else if ((a[30:0] == 31'd0) && (b[30:0] == 31'd0)) fp32_max = 32'd0; // +0
    else if (fp32_lt(a, b)) fp32_max = b;
    else                    fp32_max = a;
  endfunction

  function automatic logic [31:0] fp32_min(input logic [31:0] a, input logic [31:0] b);
    if (fp32_isnan(a))      fp32_min = b;
    else if (fp32_isnan(b)) fp32_min = a;
    else if ((a[30:0] == 31'd0) && (b[30:0] == 31'd0)) fp32_min = 32'h8000_0000; // -0
    else if (fp32_lt(a, b)) fp32_min = a;
    else                    fp32_min = b;
  endfunction

  // ---------------- 拷贝引擎：突发规划（与芯片 A 一致） ----------------
  typedef struct packed {
    logic [7:0]  nb;
    logic        odd;
    logic [15:0] bw;
  } dma_burst_t;

  function automatic dma_burst_t dma_plan_burst(
      input logic [15:0] wleft,
      input logic [11:0] lo,
      input int unsigned beats,
      input int unsigned per_beat
  );
    logic [15:0] to4k, words;
    dma_burst_t p;
    to4k = (16'd4096 - {4'b0, lo}) >> 3;
    if (per_beat == 1) begin
      words = (wleft >= 16'(beats)) ? 16'(beats) : wleft;
      p.nb  = 8'(words);
      p.odd = 1'b0;
    end else begin
      words = (wleft >= 16'(2 * beats)) ? 16'(2 * beats) : wleft;
      p.nb  = 8'((words + 16'd1) >> 1);
      p.odd = (wleft < 16'(2 * beats)) ? wleft[0] : 1'b0;
    end
    if ({8'b0, p.nb} > to4k) begin
      p.nb  = 8'(to4k);
      p.odd = 1'b0;
    end
    p.bw = (per_beat == 1) ? {8'b0, p.nb}
                           : ({8'b0, p.nb} * 16'd2 - {15'b0, p.odd});
    dma_plan_burst = p;
  endfunction

endpackage

`endif