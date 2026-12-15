// -----------------------------------------------------------------------------
// GPCP CGRA - processing element, 3-stage pipeline
//
//   IF  : tile 的 IMEM 取指（cgra_top_tiled 里，inst_q 寄存输出）
//   ID  : 译码 + 寄存器堆读（组合），并把操作数锁进 EX 级
//   EX  : ALU / MAC / LD 数据捕获 / 写回寄存器堆
//
// 与单周期 cgra_pe 的区别：
//   - ALU 在 EX 级算，结果在 EX 末尾写回；
//   - EX 级结果直接前递给正在 ID 的指令（bypass），所以 ALU 依赖仍是 1 拍；
//   - LD 的地址仍在 ID 级送出，数据在 EX 级捕获，所以 LD 仍是 2 拍；
//   - ST 在 ID 级完成（地址+数据），与单周期行为一致；
//   - acc/link 在 EX 级更新，因此 link 对邻居可见的延迟是 2 拍（原为 1 拍）。
//
// 共享架构（cgra_array）继续用单周期的 cgra_pe，本模块只给 cgra_top_tiled。
// -----------------------------------------------------------------------------
`ifndef CGRA_PE_P3_SV
`define CGRA_PE_P3_SV

`ifdef PE_BLACKBOX
(* blackbox *)
`endif
module cgra_pe_p3 (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        en,              // execute instruction this cycle
    input  logic [3:0]  op,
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
    input  logic [4:0]  host_waddr,
    input  logic [31:0] host_wdata,
    input  logic [4:0]  host_raddr,
    output logic [31:0] host_rdata,
    output logic        spad_rot,
    output logic [10:0] spad_raddr,
    input  logic [31:0] spad_rdata,
    output logic        spad_we,
    output logic [10:0] spad_waddr,
    output logic [31:0] spad_wdata,
    output logic [31:0] link_out,
    output logic [15:0][31:0] dbg_rf,
    output logic [31:0] dbg_acc,
    output logic [31:0] dbg_link,
    output logic [31:0] dbg_flags
);

`ifndef PE_BLACKBOX

  import cgra_pkg::*;

  logic [31:0] rf [0:15];
  logic [31:0] acc;
  logic [31:0] link;

  // ---- ID 级 ----
  logic [31:0] id_a, id_b;        // 操作数（含前递）
  logic        fwd_a, fwd_b;
  logic [10:0] spad_ea;

  // ---- ID -> EX 流水寄存器 ----
  logic        ex_valid_q;
  logic [3:0]  ex_op_q;
  logic [31:0] ex_a_q, ex_b_q;
  logic [3:0]  ex_dst_q;
  logic [15:0] ex_imm_q;

  // ---- EX 级 ----
  logic [3:0]  x_op;
  logic [31:0] x_a, x_b;
  logic [15:0] x_imm;
  logic [31:0] prod;
  logic        wr, acc_wr, link_wr;
  logic [31:0] wval, acc_nxt, link_nxt;
  logic [31:0] ex_result;         // 前递给 ID 的值

  assign x_op  = ex_op_q;
  assign x_a   = ex_a_q;
  assign x_b   = ex_b_q;
  assign x_imm = ex_imm_q;

  // imm[14]：索引寻址（ID 级，地址当拍送出）
  assign spad_ea    = (((op == OP_LD) || (op == OP_ST)) && imm[14])
                    ? ((imm[10:0] + loop_idx[10:0]) & 11'h7FF) : imm[10:0];
  assign spad_raddr = ((op == OP_LD) && imm[13]) ? id_a[10:0] : spad_ea;
  assign spad_rot   = ((op == OP_LD) || (op == OP_ST)) && imm[15];

  // ---------------- ID: operand selection + forwarding ----------------
  // EX 级写寄存器且目标号匹配 -> 直接把 EX 的结果接过来，不等写回。
  assign fwd_a = ex_valid_q && wr && (ex_dst_q == src_a[3:0]) && (src_a < SRC_N);
  assign fwd_b = ex_valid_q && wr && (ex_dst_q == src_b[3:0]) && (src_b < SRC_N);

  always_comb begin
    id_a = 32'b0;
    if (src_a < SRC_N) id_a = fwd_a ? ex_result : rf[src_a[3:0]];
    else unique case (src_a)
      SRC_N:    id_a = in_n;
      SRC_E:    id_a = in_e;
      SRC_S:    id_a = in_s;
      SRC_W:    id_a = in_w;
      SRC_ZERO: id_a = 32'b0;
      SRC_IMM:  id_a = {{16{imm[15]}}, imm};
      SRC_ACC:  id_a = acc;
      SRC_LINK: id_a = link;
      default:  id_a = 32'b0;
    endcase

    id_b = 32'b0;
    if (src_b < SRC_N) id_b = fwd_b ? ex_result : rf[src_b[3:0]];
    else unique case (src_b)
      SRC_N:    id_b = in_n;
      SRC_E:    id_b = in_e;
      SRC_S:    id_b = in_s;
      SRC_W:    id_b = in_w;
      SRC_ZERO: id_b = 32'b0;
      SRC_IMM:  id_b = {{16{imm[15]}}, imm};
      SRC_ACC:  id_b = acc;
      SRC_LINK: id_b = link;
      default:  id_b = 32'b0;
    endcase
  end

  // ---------------- EX: execution ----------------
  assign prod = sx16(x_a) * sx16(x_b);

  always_comb begin
    wr      = 1'b0;
    acc_wr  = 1'b0;
    link_wr = 1'b0;
    // ST 在 ID 级做，这里只保留默认值
    spad_we    = 1'b0;
    spad_waddr = 11'b0;
    spad_wdata = 32'b0;
    wval    = 32'b0;
    acc_nxt = acc;
    link_nxt = link;

    unique case (x_op)
      OP_NOP: ;
      OP_MOV: begin wr = 1'b1; wval = x_a; end
      OP_ADD: begin wr = 1'b1; wval = x_a + x_b; end
      OP_SUB: begin wr = 1'b1; wval = x_a - x_b; end
      OP_MUL: begin wr = 1'b1; wval = prod; end
      OP_SHR: begin wr = 1'b1; wval = $signed(x_a) >>> x_imm[4:0]; end
      OP_SHL: begin wr = 1'b1; wval = x_a << x_imm[4:0]; end
      OP_AND: begin wr = 1'b1; wval = x_a & x_b; end
      OP_XOR: begin wr = 1'b1; wval = x_a ^ x_b; end
      OP_MAX: begin wr = 1'b1; wval = ($signed(x_a) > $signed(x_b)) ? x_a : x_b; end
      OP_MIN: begin wr = 1'b1; wval = ($signed(x_a) < $signed(x_b)) ? x_a : x_b; end
      OP_MAC: begin
        acc_wr  = 1'b1;
        acc_nxt = acc + prod;
      end
      OP_MACL: begin
        acc_wr   = 1'b1;
        acc_nxt  = acc + prod;
        link_wr  = 1'b1;
        link_nxt = acc + prod;
      end
      OP_LD: begin
        // EX 级这一拍 spad_rdata 正是 ID 级送出的地址的数据
        wr   = 1'b1;
        wval = spad_rdata;
      end
      OP_LACC: begin
        acc_wr   = 1'b1;
        acc_nxt  = x_a;
        link_wr  = 1'b1;
        link_nxt = x_a;
      end
      default: ;
    endcase

    if (wr) begin
      link_wr  = 1'b1;
      link_nxt = wval;
    end
  end

  assign ex_result = wval;

  // ---------------- ST: 仍在 ID 级完成 ----------------
  always_comb begin
    spad_we    = 1'b0;
    spad_waddr = 11'b0;
    spad_wdata = 32'b0;
    if (op == OP_ST) begin
      spad_we    = 1'b1;
      spad_waddr = imm[13] ? id_b[10:0] : spad_ea;
      spad_wdata = id_a;
    end
  end

  // ---------------- state ----------------
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      for (int i = 0; i < 16; i++) rf[i] <= 32'b0;
      acc       <= 32'b0;
      link      <= 32'b0;
      ex_valid_q <= 1'b0;
      ex_op_q    <= OP_NOP;
      ex_a_q     <= 32'b0;
      ex_b_q     <= 32'b0;
      ex_dst_q   <= 4'b0;
      ex_imm_q   <= 16'b0;
    end else begin
      if (host_we) begin
        if (host_waddr[4]) acc <= host_wdata;
        else               rf[host_waddr[3:0]] <= host_wdata;
      end
      if (en) begin
        // EX 级写回
        if (wr)     rf[ex_dst_q] <= wval;
        if (acc_wr) acc          <= acc_nxt;
        if (link_wr) link        <= link_nxt;
        // ID -> EX
        ex_valid_q <= 1'b1;
        ex_op_q    <= op;
        ex_a_q     <= id_a;
        ex_b_q     <= id_b;
        ex_dst_q   <= dst;
        ex_imm_q   <= imm;
      end else begin
        ex_valid_q <= 1'b0;
      end
    end
  end

  assign host_rdata = host_raddr[4] ? acc : rf[host_raddr[3:0]];
  assign link_out   = link;

`ifdef SYNTHESIS
  assign dbg_rf    = '0;
  assign dbg_acc   = 32'b0;
  assign dbg_link  = 32'b0;
  assign dbg_flags = 32'b0;
`else
  generate
    genvar gi;
    for (gi = 0; gi < 16; gi++) assign dbg_rf[gi] = rf[gi];
  endgenerate

  assign dbg_acc   = acc;
  assign dbg_link  = link;
  assign dbg_flags = 32'b0;
`endif

`endif  // !PE_BLACKBOX

endmodule

`endif
