// -----------------------------------------------------------------------------
// GPCP CGRA - processing element
//
// 16 x 32-bit registers (r0..r15), one 32-bit accumulator, one 32-bit "link"
// register.  The link register holds the value emitted in the previous cycle and
// is what the N/E/S/W neighbours observe, i.e. nearest-neighbour routing with a
// one-cycle latency.
// -----------------------------------------------------------------------------
`ifndef CGRA_PE_SV
`define CGRA_PE_SV

`ifdef PE_BLACKBOX
(* blackbox *)
`endif
module cgra_pe (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        en,              // execute instruction this cycle
    input  logic [3:0]  op,
    input  logic [4:0]  src_a,
    input  logic [4:0]  src_b,
    input  logic [3:0]  dst,
    input  logic [15:0] imm,
    // 循环索引（loop_count - loop_left）：imm[14]=1 的 LD/ST 地址按它平移
    input  logic [15:0] loop_idx,
    // neighbour links (previous-cycle values)
    input  logic [31:0] in_n,
    input  logic [31:0] in_e,
    input  logic [31:0] in_s,
    input  logic [31:0] in_w,
    // host debug / preload window
    input  logic        host_we,
    input  logic [4:0]  host_waddr,      // [3:0] = r0..r15, bit4 = acc
    input  logic [31:0] host_wdata,
    input  logic [4:0]  host_raddr,      // [3:0] = r0..r15, bit4 = acc
    output logic [31:0] host_rdata,
    // scratchpad interface (11-bit logical address, page = addr[10])
    output logic        spad_rot,        // imm[15]=1：本次 LD/ST 参与循环旋转
    output logic [10:0] spad_raddr,
    input  logic [31:0] spad_rdata,
    output logic        spad_we,
    output logic [10:0] spad_waddr,
    output logic [31:0] spad_wdata,
    // emitted value for neighbours
    output logic [31:0] link_out,
    // 仿真用寄存器堆观测端口：值 = rf[0..15]（不改功能逻辑）
    output logic [15:0][31:0] dbg_rf,
    // 仿真用状态观测端口：值 = 当前 acc / link / 状态标志（不改功能逻辑）
    output logic [31:0] dbg_acc,
    output logic [31:0] dbg_link,
    output logic [31:0] dbg_flags
);

`ifndef PE_BLACKBOX

  import cgra_pkg::*;

  logic [31:0] rf [0:15];
  logic [31:0] acc;
  logic [31:0] link;

  logic [31:0] val_a, val_b, prod;
  logic        wr, acc_wr, link_wr;
  logic [31:0] wval, acc_nxt, link_nxt;
  logic [10:0] spad_ea;

  // imm[14]：索引寻址标志（仅 LD/ST）。有效地址 = (imm[10:0] + loop_idx) & 0x7FF，
  // 跨 1024 边界正确进位（page = addr[10]）；旋转仍由 cgra_array 在银行的
  // bank/word 上完成（先加 idx 后旋转），page 不参与旋转。
  assign spad_ea    = (((op == OP_LD) || (op == OP_ST)) && imm[14])
                    ? ((imm[10:0] + loop_idx[10:0]) & 11'h7FF) : imm[10:0];
  // imm[13]=1：LD 的地址取自操作数 A 的低 11 位，IND 优先于 imm[14]（完全忽略 loop-idx）。
  assign spad_raddr = ((op == OP_LD) && imm[13]) ? val_a[10:0] : spad_ea;
  // 只有显式访存指令把 imm[15] 当“参与旋转”标志；其它算子的 imm[15] 仍是立即数符号位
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

  assign prod = sx16(val_a) * sx16(val_b);

  // ---------------- execution ----------------
  always_comb begin
    wr      = 1'b0;
    acc_wr  = 1'b0;
    link_wr = 1'b0;
    spad_we = 1'b0;
    spad_waddr = 11'b0;
    spad_wdata = 32'b0;
    wval    = 32'b0;
    acc_nxt = acc;
    link_nxt = link;

    unique case (op)
      OP_NOP: ;
      OP_MOV: begin wr = 1'b1; wval = val_a; end
      OP_ADD: begin wr = 1'b1; wval = val_a + val_b; end
      OP_SUB: begin wr = 1'b1; wval = val_a - val_b; end
      OP_MUL: begin wr = 1'b1; wval = prod; end
      OP_SHR: begin wr = 1'b1; wval = $signed(val_a) >>> imm[4:0]; end
      OP_SHL: begin wr = 1'b1; wval = val_a << imm[4:0]; end
      OP_AND: begin wr = 1'b1; wval = val_a & val_b; end
      OP_XOR: begin wr = 1'b1; wval = val_a ^ val_b; end
      OP_MAX: begin wr = 1'b1; wval = ($signed(val_a) > $signed(val_b)) ? val_a : val_b; end
      OP_MIN: begin wr = 1'b1; wval = ($signed(val_a) < $signed(val_b)) ? val_a : val_b; end
      OP_MAC: begin
        // accumulate only: the link keeps the value emitted by the previous
        // register-writing instruction, so a shifted sample stays visible to
        // the neighbours while the MAC is executing
        acc_wr   = 1'b1;
        acc_nxt  = acc + prod;
      end
      OP_MACL: begin
        acc_wr   = 1'b1;
        acc_nxt  = acc + prod;
        link_wr  = 1'b1;
        link_nxt = acc + prod;
      end
      OP_LD: begin
        // load from the distributed scratchpad (combinational read)
        wr   = 1'b1;
        wval = spad_rdata;
      end
      OP_ST: begin
        // store operand A into the scratchpad; imm[13]=1 时地址取自操作数 B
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

`ifdef SYNTHESIS
  // 综合时调试口全部置 0：避免 16×32 的 rf 观测网络进入网表、抬高面积/扇出。
  assign dbg_rf    = '0;
  assign dbg_acc   = 32'b0;
  assign dbg_link  = 32'b0;
  assign dbg_flags = 32'b0;
`else
  // 把 16 个寄存器导出给 cgra_array 的每拍 rf trace（纯观测）
  generate
    genvar gi;
    for (gi = 0; gi < 16; gi++) assign dbg_rf[gi] = rf[gi];
  endgenerate

  // acc/link/状态标志的纯观测导出。PE 没有架构可见的状态标志寄存器，
  // dbg_flags 恒 0，供 co-sim 与 VP 参考模型对齐；不影响任何功能逻辑。
  assign dbg_acc   = acc;
  assign dbg_link  = link;
  assign dbg_flags = 32'b0;
`endif

`endif  // !PE_BLACKBOX

endmodule

`endif
