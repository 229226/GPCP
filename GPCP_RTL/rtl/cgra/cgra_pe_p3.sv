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
    input  logic [4:0]  op,              // ISA v2: op[4]=1 扩展半区（ABS/变量移位/CLZ/POPC/BSWAP）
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
  logic [4:0]  ex_op_q;
  logic [31:0] ex_a_q, ex_b_q;
  logic [3:0]  ex_dst_q;
  logic [15:0] ex_imm_q;

  // ---- EX 级 ----
  logic [4:0]  x_op;
  logic [31:0] x_a, x_b;
  logic [15:0] x_imm;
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
  /* tiled 路径不实现可选的循环访问扩展：imm[15] 在这里不参与地址。 */

  // ---------------- ID: operand selection + forwarding ----------------
  // EX 级写寄存器且目标号匹配 -> 直接把 EX 的结果接过来，不等写回。
  // EX1 -> EX2 流水寄存器
  logic signed [31:0] pp_lo_q, pp_hi_q;
  logic               m2_valid_q;
  logic [4:0]         m2_op_q;
  logic [3:0]         m2_dst_q;
  wire  signed [31:0] prod2 = pp_lo_q + (pp_hi_q <<< 8);

  logic        m2_wr, m2_acc_wr, m2_link_wr;
  logic [31:0] m2_wval, m2_acc_nxt, m2_link_nxt;

  // EX2 的乘加结果（比 EX1 早一拍，优先级低）
  logic fwd2_a, fwd2_b;
  assign fwd2_a = m2_valid_q && m2_wr && (m2_dst_q == src_a[3:0]) && (src_a < SRC_N);
  assign fwd2_b = m2_valid_q && m2_wr && (m2_dst_q == src_b[3:0]) && (src_b < SRC_N);
  assign fwd_a = ex_valid_q && wr && (ex_dst_q == src_a[3:0]) && (src_a < SRC_N);
  assign fwd_b = ex_valid_q && wr && (ex_dst_q == src_b[3:0]) && (src_b < SRC_N);

  always_comb begin
    id_a = 32'b0;
    if (src_a < SRC_N) id_a = fwd_a ? ex_result : (fwd2_a ? m2_wval : rf[src_a[3:0]]);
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
    if (src_b < SRC_N) id_b = fwd_b ? ex_result : (fwd2_b ? m2_wval : rf[src_b[3:0]]);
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

  // ---------------- 乘加：两级流水 ----------------
  // 16x16 有符号乘法拆成两个 8x16 部分积（EX1 计算并寄存），再在 EX2 相加。
  // 目的是把乘法器的长组合路径切成两段，同时操作数扇出减半。
  logic signed [31:0] pp_lo_raw, pp_hi_raw;
  logic        [31:0] b16s;
  assign b16s      = sx16(x_b);
  assign pp_lo_raw = $signed({24'b0, x_a[7:0]})         * $signed(b16s);
  assign pp_hi_raw = $signed({{24{x_a[15]}}, x_a[15:8]}) * $signed(b16s);

  // EX2：乘加指令的结果
  always_comb begin
    m2_wr = 1'b0; m2_acc_wr = 1'b0; m2_link_wr = 1'b0;
    m2_wval = 32'b0; m2_acc_nxt = acc; m2_link_nxt = link;
    unique case (m2_op_q)
      OP_MUL:  begin m2_wr = 1'b1; m2_wval = prod2; end
      OP_MAC:  begin m2_acc_wr = 1'b1; m2_acc_nxt = acc + prod2; end
      OP_MACL: begin
        m2_acc_wr  = 1'b1; m2_acc_nxt  = acc + prod2;
        m2_link_wr = 1'b1; m2_link_nxt = acc + prod2;
      end
      default: ;
    endcase
  end

  // ISA v2 组合辅助：CLZ / POPCNT（32 位单周期，纯组合优先级链）。
  // 用常量上界循环，综合可完全展开；v=0 时 CLZ=32（llvm.ctlz 同语义）。
  // 显式优先级 casez：避免综合/仿真工具对"函数内循环多次赋值"的
  // 语义差异（Verilator 实测该写法恒返回 0）。
  function automatic logic [5:0] f_clz32(input logic [31:0] v);
    begin
      casez (v)
        32'b1???????????????????????????????: f_clz32 = 6'd0;
        32'b01??????????????????????????????: f_clz32 = 6'd1;
        32'b001?????????????????????????????: f_clz32 = 6'd2;
        32'b0001????????????????????????????: f_clz32 = 6'd3;
        32'b00001???????????????????????????: f_clz32 = 6'd4;
        32'b000001??????????????????????????: f_clz32 = 6'd5;
        32'b0000001?????????????????????????: f_clz32 = 6'd6;
        32'b00000001????????????????????????: f_clz32 = 6'd7;
        32'b000000001???????????????????????: f_clz32 = 6'd8;
        32'b0000000001??????????????????????: f_clz32 = 6'd9;
        32'b00000000001?????????????????????: f_clz32 = 6'd10;
        32'b000000000001????????????????????: f_clz32 = 6'd11;
        32'b0000000000001???????????????????: f_clz32 = 6'd12;
        32'b00000000000001??????????????????: f_clz32 = 6'd13;
        32'b000000000000001?????????????????: f_clz32 = 6'd14;
        32'b0000000000000001????????????????: f_clz32 = 6'd15;
        32'b00000000000000001???????????????: f_clz32 = 6'd16;
        32'b000000000000000001??????????????: f_clz32 = 6'd17;
        32'b0000000000000000001?????????????: f_clz32 = 6'd18;
        32'b00000000000000000001????????????: f_clz32 = 6'd19;
        32'b000000000000000000001???????????: f_clz32 = 6'd20;
        32'b0000000000000000000001??????????: f_clz32 = 6'd21;
        32'b00000000000000000000001?????????: f_clz32 = 6'd22;
        32'b000000000000000000000001????????: f_clz32 = 6'd23;
        32'b0000000000000000000000001???????: f_clz32 = 6'd24;
        32'b00000000000000000000000001??????: f_clz32 = 6'd25;
        32'b000000000000000000000000001?????: f_clz32 = 6'd26;
        32'b0000000000000000000000000001????: f_clz32 = 6'd27;
        32'b00000000000000000000000000001???: f_clz32 = 6'd28;
        32'b000000000000000000000000000001??: f_clz32 = 6'd29;
        32'b0000000000000000000000000000001?: f_clz32 = 6'd30;
        32'b00000000000000000000000000000001: f_clz32 = 6'd31;
        default: f_clz32 = 6'd32;
      endcase
    end
  endfunction

  function automatic logic [5:0] f_popc32(input logic [31:0] v);
    integer i;
    begin
      f_popc32 = 6'd0;
      for (i = 0; i < 32; i = i + 1)
        f_popc32 = f_popc32 + {5'd0, v[i]};
    end
  endfunction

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
      OP_MUL: ;                       // 延到 EX2（两级乘法流水）
      OP_SHR: begin wr = 1'b1; wval = $signed(x_a) >>> x_imm[4:0]; end
      OP_SHL: begin wr = 1'b1; wval = x_a << x_imm[4:0]; end
      OP_AND: begin wr = 1'b1; wval = x_a & x_b; end
      OP_XOR: begin wr = 1'b1; wval = x_a ^ x_b; end
      OP_MAX: begin wr = 1'b1; wval = ($signed(x_a) > $signed(x_b)) ? x_a : x_b; end
      OP_MIN: begin wr = 1'b1; wval = ($signed(x_a) < $signed(x_b)) ? x_a : x_b; end
      // ---- ISA v2 通用扩展（G1b/G2）----
      OP_ABS:   begin wr = 1'b1; wval = x_a[31] ? (32'b0 - x_a) : x_a; end
      OP_SHLV:  begin wr = 1'b1; wval = x_a << x_b[4:0]; end
      OP_SHRV:  begin wr = 1'b1; wval = $signed(x_a) >>> x_b[4:0]; end
      OP_CLZ:   begin wr = 1'b1; wval = {26'd0, f_clz32(x_a)}; end
      OP_POPC:  begin wr = 1'b1; wval = {26'd0, f_popc32(x_a)}; end
      OP_BSWAP: begin wr = 1'b1; wval = {x_a[7:0], x_a[15:8], x_a[23:16], x_a[31:24]}; end
      OP_OR:    begin wr = 1'b1; wval = x_a | x_b; end
      OP_MAC:  ;                      // 延到 EX2
      OP_MACL: ;                      // 延到 EX2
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

    // ST 仍在 ID 级完成：地址与数据都来自当前指令
    if (op == OP_ST) begin
      spad_we    = 1'b1;
      spad_waddr = imm[13] ? id_b[10:0] : spad_ea;
      spad_wdata = id_a;
    end

    if (wr) begin
      link_wr  = 1'b1;
      link_nxt = wval;
    end
  end

  assign ex_result = wval;

  // ---------------- state ----------------
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      for (int i = 0; i < 16; i++) rf[i] <= 32'b0;
      acc       <= 32'b0;
      link      <= 32'b0;
      ex_valid_q <= 1'b0;
      m2_valid_q <= 1'b0;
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
      // EX2 写回（乘加）
      if (m2_valid_q) begin
        if (m2_wr)      rf[m2_dst_q] <= m2_wval;
        if (m2_acc_wr)  acc          <= m2_acc_nxt;
        if (m2_link_wr) link         <= m2_link_nxt;
      end
      if (en) begin
        // EX1 写回（其余算子）
        if (wr)     rf[ex_dst_q] <= wval;
        if (acc_wr) acc          <= acc_nxt;
        if (link_wr) link        <= link_nxt;
        // EX1 -> EX2：由 EX1 级的信号驱动（pp_lo_raw 用的就是 ex_a_q/ex_b_q）
        m2_valid_q <= ex_valid_q && ((ex_op_q == OP_MUL) ||
                                     (ex_op_q == OP_MAC) || (ex_op_q == OP_MACL));
        m2_op_q    <= ex_op_q;
        m2_dst_q   <= ex_dst_q;
        pp_lo_q    <= pp_lo_raw;
        pp_hi_q    <= pp_hi_raw;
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
