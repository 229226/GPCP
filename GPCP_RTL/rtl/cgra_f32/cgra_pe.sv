// -----------------------------------------------------------------------------
// GPCP CGRA (chip B) - float32 processing element
//
// Identical port list / register map / neighbour routing as the chip-A int32 PE
// (see rtl/cgra/cgra_pe.sv), but the 32-bit data lines now hold IEEE-754
// binary32 bit patterns and the ALU is the fp32 adder / multiplier / divider.
//
//   OP_ADD/SUB/MUL/DIV  -> correctly rounded fp32 add / sub / mul / div
//   OP_MAC/MACL          -> acc += fp32(a*b)
//   OP_MAX/MIN           -> fp32 max / min (NaN -> other operand)
//   OP_MOV/LACC/LD/ST    -> 32-bit bit copy, no interpretation
//   OP_SHR/SHL/AND/XOR   -> kept as raw bit operations
// -----------------------------------------------------------------------------
`ifndef CGRA_PE_SV
`define CGRA_PE_SV

module cgra_pe (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        en,
    input  logic [4:0]  op,
    input  logic [4:0]  src_a,
    input  logic [4:0]  src_b,
    input  logic [3:0]  dst,
    input  logic [15:0] imm,
    input  logic [15:0] loop_idx,
    input  logic [31:0] in_n,
    input  logic [31:0] in_e,
    input  logic [31:0] in_s,
    input  logic [31:0] in_w,
    input  logic        host_we,
    input  logic [4:0]  host_waddr,      // [3:0] = r0..r15, bit4 = acc
    input  logic [31:0] host_wdata,
    input  logic [4:0]  host_raddr,      // [3:0] = r0..r15, bit4 = acc
    output logic [31:0] host_rdata,
    output logic        spad_rot,
    output logic [10:0] spad_raddr,
    input  logic [31:0] spad_rdata,
    output logic        spad_we,
    output logic [10:0] spad_waddr,
    output logic [31:0] spad_wdata,
    output logic [31:0] link_out
);

  import cgra_pkg::*;

  logic [31:0] rf [0:15];
  logic [31:0] acc;
  logic [31:0] link;

  logic [31:0] val_a, val_b;
  logic        wr, acc_wr, link_wr;
  logic [31:0] wval, acc_nxt, link_nxt;
  logic [10:0] spad_ea;

  // fp32 ALU
  logic [31:0] fadd, fsub, fmul, fdiv, fmac;

  fp32_add u_add (
      .a (val_a),
      .b (val_b),
      .y (fadd)
  );

  fp32_add u_sub (
      .a (val_a),
      .b ({~val_b[31], val_b[30:0]}),
      .y (fsub)
  );

  fp32_mul u_mul (
      .a (val_a),
      .b (val_b),
      .y (fmul)
  );

  fp32_div u_div (
      .a (val_a),
      .b (val_b),
      .y (fdiv)
  );

  fp32_add u_mac (
      .a (acc),
      .b (fmul),
      .y (fmac)
  );

  // imm[14]：索引寻址标志（仅 LD/ST）
  assign spad_ea    = (((op == OP_LD) || (op == OP_ST)) && imm[14])
                    ? ((imm[10:0] + loop_idx[10:0]) & 11'h7FF) : imm[10:0];
  assign spad_raddr = ((op == OP_LD) && imm[13]) ? val_a[10:0] : spad_ea;
  assign spad_rot   = ((op == OP_LD) || (op == OP_ST)) && imm[15];

  // ---------------- operand selection ----------------
  always_comb begin
    val_a = 32'b0;
    if (src_a < SRC_N) val_a = rf[src_a[3:0]];
    else unique case (src_a)
      SRC_N:    val_a = in_n;
      SRC_E:    val_a = in_e;
      SRC_S:    val_a = in_s;
      SRC_W:    val_a = in_w;
      SRC_ZERO: val_a = 32'b0;
      SRC_IMM:  val_a = {{16{imm[15]}}, imm};
      SRC_ACC:  val_a = acc;
      SRC_LINK: val_a = link;
      default:  val_a = 32'b0;
    endcase

    val_b = 32'b0;
    if (src_b < SRC_N) val_b = rf[src_b[3:0]];
    else unique case (src_b)
      SRC_N:    val_b = in_n;
      SRC_E:    val_b = in_e;
      SRC_S:    val_b = in_s;
      SRC_W:    val_b = in_w;
      SRC_ZERO: val_b = 32'b0;
      SRC_IMM:  val_b = {{16{imm[15]}}, imm};
      SRC_ACC:  val_b = acc;
      SRC_LINK: val_b = link;
      default:  val_b = 32'b0;
    endcase
  end

  // ---------------- execution ----------------
  always_comb begin
    wr        = 1'b0;
    acc_wr    = 1'b0;
    link_wr   = 1'b0;
    spad_we   = 1'b0;
    spad_waddr = 11'b0;
    spad_wdata = 32'b0;
    wval      = 32'b0;
    acc_nxt   = acc;
    link_nxt  = link;

    unique case (op)
      OP_NOP: ;
      OP_MOV: begin wr = 1'b1; wval = val_a; end
      OP_ADD: begin wr = 1'b1; wval = fadd; end
      OP_SUB: begin wr = 1'b1; wval = fsub; end
      OP_MUL: begin wr = 1'b1; wval = fmul; end
      OP_DIV: begin wr = 1'b1; wval = fdiv; end
      OP_SHR: begin wr = 1'b1; wval = val_a >> imm[4:0]; end
      OP_SHL: begin wr = 1'b1; wval = val_a << imm[4:0]; end
      OP_AND: begin wr = 1'b1; wval = val_a & val_b; end
      OP_XOR: begin wr = 1'b1; wval = val_a ^ val_b; end
      OP_MAX: begin wr = 1'b1; wval = fp32_max(val_a, val_b); end
      OP_MIN: begin wr = 1'b1; wval = fp32_min(val_a, val_b); end
      OP_MAC: begin
        acc_wr  = 1'b1;
        acc_nxt = fmac;
      end
      OP_MACL: begin
        acc_wr   = 1'b1;
        acc_nxt  = fmac;
        link_wr  = 1'b1;
        link_nxt = fmac;
      end
      OP_LD: begin
        wr   = 1'b1;
        wval = spad_rdata;
      end
      OP_ST: begin
        spad_we    = 1'b1;
        spad_waddr = imm[13] ? val_b[10:0] : spad_ea;
        spad_wdata = val_a;
      end
      OP_LACC: begin
        acc_wr   = 1'b1;
        acc_nxt  = val_a;
        link_wr  = 1'b1;
        link_nxt = val_a;
      end
      default: ;
    endcase

    if (wr) begin
      link_wr  = 1'b1;
      link_nxt = wval;
    end
  end

  // ---------------- state ----------------
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      for (int i = 0; i < 16; i++) rf[i] <= 32'b0;
      acc  <= 32'b0;
      link <= 32'b0;
    end else begin
      if (host_we) begin
        if (host_waddr[4]) acc <= host_wdata;
        else               rf[host_waddr[3:0]] <= host_wdata;
      end
      if (en) begin
        if (wr)     rf[dst] <= wval;
        if (acc_wr) acc     <= acc_nxt;
        if (link_wr) link   <= link_nxt;
      end
    end
  end

  assign host_rdata = host_raddr[4] ? acc : rf[host_raddr[3:0]];
  assign link_out   = link;

endmodule

`endif