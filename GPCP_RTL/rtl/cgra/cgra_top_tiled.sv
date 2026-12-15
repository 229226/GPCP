// Route-B experimental top: 4x4 tiled CGRA with private tile scratchpads
// (no global PE x bank crossbar), local instruction macros, and registered
// neighbor links.  This is intentionally a PPA/synthesis experiment; the
// original cgra_top remains the functional path.
`ifndef CGRA_TOP_TILED_SV
`define CGRA_TOP_TILED_SV

module cgra_top_tiled (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        wr_en,
    input  logic [16:0] wr_addr,
    input  logic [63:0] wr_data,
    input  logic [16:0] rd_addr,
    output logic [63:0] rd_data,
    input  logic [31:0] din,
    output logic        busy,
    output logic        done,
    output logic [15:0] cycle_o,
    output logic        irq_o,
    output logic [31:0] dbg_o,
    // Microcode load port: tile index + 9-bit row, one 64-bit slot per write.
    input  logic        host_imem_we,
    input  logic [3:0]  host_imem_tile,
    input  logic [8:0]  host_imem_addr,
    input  logic [63:0] host_imem_data,
    // Per-tile PE debug window: preload RF/acc and read it back.
    input  logic [3:0]  host_dbg_tile,
    input  logic        host_dbg_we,
    input  logic [4:0]  host_dbg_waddr,
    input  logic [31:0] host_dbg_wdata,
    input  logic [4:0]  host_dbg_raddr,
    output logic [31:0] host_dbg_rdata
);
  localparam int N = 4;

  logic [15:0] cycle_cnt;
  logic [15:0] num_cycles;
  logic        run_q;
  logic [31:0] link_out [0:N-1][0:N-1];
  logic [31:0] in_n [0:N-1][0:N-1];
  logic [31:0] in_e [0:N-1][0:N-1];
  logic [31:0] in_s [0:N-1][0:N-1];
  logic [31:0] in_w [0:N-1][0:N-1];
  logic [N-1:0][N-1:0] tile_jmp;
  logic [31:0] tile_dbg_rd [0:N-1][0:N-1];
  logic [N-1:0][N-1:0] tile_run;
  logic        jump_any;
  logic        step_en;
  logic        run_any;
  logic        start_pulse;

  // Host control: start on a write to 0x0000, length on 0x0004.
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      run_q     <= 1'b0;
      num_cycles <= 16'd64;
      cycle_cnt <= 16'd0;
      done      <= 1'b0;
      busy      <= 1'b0;
    end else begin
      if (wr_en) begin
        if (wr_addr == 17'h0000) begin
          run_q     <= wr_data[0];
          cycle_cnt <= 16'd0;
          done      <= 1'b0;
          busy      <= wr_data[0];
        end else if (wr_addr == 17'h0004) begin
          num_cycles <= wr_data[15:0];
        end
      end
      if (busy) begin
        if (cycle_cnt >= num_cycles) begin
          busy <= 1'b0;
          done <= 1'b1;
          run_q <= 1'b0;
        end else begin
          cycle_cnt <= cycle_cnt + 16'd1;
        end
      end
    end
  end
  assign cycle_o = cycle_cnt;
  assign irq_o   = done;
  assign host_dbg_rdata = tile_dbg_rd[host_dbg_tile[3:2]][host_dbg_tile[1:0]];
  always_comb begin
    dbg_o = 32'b0;
    for (int r = 0; r < N; r++)
      for (int c = 0; c < N; c++)
        dbg_o = dbg_o | link_out[r][c];
  end

  // Simple host readback: only control/status, keeping the host path small.
  always_comb begin
    if (rd_addr == 17'h0000)
      rd_data = {32'b0, cycle_cnt, 13'b0, 1'b0, done, busy};
    else if (rd_addr == 17'h0004)
      rd_data = {48'b0, num_cycles};
    else if (rd_addr == 17'h0008)
      rd_data = {48'b0, cycle_cnt};
    else
      rd_data = 64'b0;
  end

  // 2D nearest-neighbor links; PE link_out is already registered.
  generate
    for (genvar r = 0; r < N; r++) begin : g_row
      for (genvar c = 0; c < N; c++) begin : g_col
        if (c == 0)
          assign in_w[r][c] = (r == 0) ? din : 32'b0;
        else
          assign in_w[r][c] = link_out[r][c-1];

        if (c == N-1)
          assign in_e[r][c] = 32'b0;
        else
          assign in_e[r][c] = link_out[r][c+1];

        if (r == 0)
          assign in_n[r][c] = 32'b0;
        else
          assign in_n[r][c] = link_out[r-1][c];

        if (r == N-1)
          assign in_s[r][c] = 32'b0;
        else
          assign in_s[r][c] = link_out[r+1][c];
      end
    end
  endgenerate

  // Global control is action-only: every tile decodes its own microcode
  // `jmp` bit, and the array jumps in lockstep when any tile asks for it.
  // No target value and no target index crosses the array: each tile jumps
  // to the `jtgt` field of its own instruction.
  assign jump_any = |tile_jmp;
  // A run start resets every tile's PC so back-to-back runs are independent.
  assign start_pulse = wr_en && (wr_addr == 17'h0000) && wr_data[0];
  assign run_any  = |tile_run;
  assign step_en  = 1'b1;

  // 16 tiles: one PE + private 2-bank x 64-word local scratchpad + local IMEM.
  genvar ti, tj;
  generate
    for (ti = 0; ti < N; ti++) begin : g_tile_row
      for (tj = 0; tj < N; tj++) begin : g_tile_col
        logic [3:0]  op;
        logic [4:0]  src_a, src_b;
        logic [3:0]  dst;
        logic [15:0] imm;
        logic        spad_rot, spad_we;
        logic [10:0] spad_raddr, spad_waddr;
        logic [31:0] spad_wdata, spad_rdata;
        logic [31:0] bank0_rdata, bank1_rdata;
        logic        bank0_we, bank1_we;

        // Per-tile program counter and fetched instruction.  The jump target
        // lives in the instruction word, so nothing about control flow is
        // broadcast: the only global signal is the 1-bit `jump_any` action.
        logic [10:0] pc_q;
        logic [63:0] inst_q;
        logic        jmp_q;
        logic [10:0] jtgt_q;
        (* keep *) logic tile_run_q;
        (* keep *) logic tile_en_q;
        logic        tile_clk;

        // Local run/enable: each tile owns its execute flag, so the global
        // start is a pulse and `en` only fans out inside this tile.
        always_ff @(posedge clk or negedge rst_n)
          if (!rst_n) begin
            tile_run_q <= 1'b0;
            tile_en_q  <= 1'b0;
          end else begin
            if (busy)          tile_run_q <= 1'b1;
            else if (done)     tile_run_q <= 1'b0;
            tile_en_q <= tile_run_q;
          end
        assign tile_run[ti][tj] = tile_run_q;

        // Clock gating instead of a broadcast enable: `tile_en_q` only drives
        // one CLKGATE E pin per tile, so the enable net has 16 loads total
        // instead of 16 x 16 x 32 register enables.
`ifdef SYNTHESIS
        (* keep, dont_touch *) CLKGATE_X1 u_cg (
            .CK(clk), .E(tile_en_q), .GCK(tile_clk));
`else
        assign tile_clk = clk & tile_en_q;
`endif

        // Local PC: +1 normally, load own jtgt when the array takes a jump.
        always_ff @(posedge clk or negedge rst_n)
          if (!rst_n)          pc_q <= 11'd0;
          else if (start_pulse) pc_q <= 11'd0;
          else if (jump_any)   pc_q <= jtgt_q;
          else if (tile_run_q) pc_q <= pc_q + 11'd1;

        // Per-tile instruction memory: 512 x 64, one read port.
        // Simulation uses a behavioural array so the testbench can load
        // microcode; synthesis instantiates the macro.
        logic        imem_we;
        logic [8:0]  imem_waddr;
        logic [63:0] imem_wdata;
        assign imem_we    = host_imem_we && (host_imem_tile == 4'(ti*N+tj));
        assign imem_waddr = host_imem_addr;
        assign imem_wdata = host_imem_data;
`ifdef IMEM_MACRO
        fakeram45_512x64 u_imem (
            .clk       (clk),
            .ce_in     (1'b1),
            .we_in     (imem_we),
            .addr_in   (imem_we ? imem_waddr : pc_q[8:0]),
            .wd_in     (imem_wdata),
            .w_mask_in (64'hFFFF_FFFF_FFFF_FFFF),
            .rd_out    (inst_q)
        );
`else
        logic [63:0] imem [0:511];
        always_ff @(posedge clk) begin
          if (imem_we) imem[imem_waddr] <= imem_wdata;
          inst_q <= imem[pc_q[8:0]];
        end
`endif

        assign jmp_q  = inst_q[34];
        assign jtgt_q = inst_q[45:35];
        assign tile_jmp[ti][tj] = jmp_q;

        assign op    = inst_q[3:0];
        assign src_a = inst_q[8:4];
        assign src_b = inst_q[13:9];
        assign dst   = inst_q[17:14];
        assign imm   = inst_q[33:18];

        // Private local scratchpad: 2 banks x 64 words = 512 B/tile.
        assign bank0_we = spad_we && (spad_waddr[6] == 1'b0);
        assign bank1_we = spad_we && (spad_waddr[6] == 1'b1);
        spad_bank_bb64 u_spad_b0 (
            .clk   (clk),
            .we    (bank0_we),
            .waddr (spad_waddr[5:0]),
            .wdata (spad_wdata),
            .raddr (spad_raddr[5:0]),
            .rdata (bank0_rdata)
        );
        spad_bank_bb64 u_spad_b1 (
            .clk   (clk),
            .we    (bank1_we),
            .waddr (spad_waddr[5:0]),
            .wdata (spad_wdata),
            .raddr (spad_raddr[5:0]),
            .rdata (bank1_rdata)
        );
        assign spad_rdata = spad_raddr[6] ? bank1_rdata : bank0_rdata;

        cgra_pe u_pe (
            .clk        (tile_clk),
            .rst_n      (rst_n),
            .en         (1'b1),
            .op         (op),
            .src_a      (src_a),
            .src_b      (src_b),
            .dst        (dst),
            .imm        (imm),
            .loop_idx   (pc_q),
            .in_n       (in_n[ti][tj]),
            .in_e       (in_e[ti][tj]),
            .in_s       (in_s[ti][tj]),
            .in_w       (in_w[ti][tj]),
            .host_we    (host_dbg_we && (host_dbg_tile == 4'(ti*N+tj))),
            .host_waddr (host_dbg_waddr),
            .host_wdata (host_dbg_wdata),
            .host_raddr (host_dbg_raddr),
            .host_rdata (tile_dbg_rd[ti][tj]),
            .spad_rot   (spad_rot),
            .spad_raddr (spad_raddr),
            .spad_rdata (spad_rdata),
            .spad_we    (spad_we),
            .spad_waddr (spad_waddr),
            .spad_wdata (spad_wdata),
            .link_out   (link_out[ti][tj]),
            .dbg_rf     (),
            .dbg_acc    (),
            .dbg_link   (),
            .dbg_flags  ()
        );
      end
    end
  endgenerate

endmodule

`endif
