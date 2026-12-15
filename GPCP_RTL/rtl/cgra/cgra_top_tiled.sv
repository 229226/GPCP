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
    output logic [31:0] dbg_o
);
  localparam int N = 4;

  logic [15:0] cycle_cnt;
  logic [15:0] num_cycles;
  logic        run_q;
  logic [63:0] inst [0:N-1][0:N-1];
  logic [31:0] link_out [0:N-1][0:N-1];
  logic [31:0] in_n [0:N-1][0:N-1];
  logic [31:0] in_e [0:N-1][0:N-1];
  logic [31:0] in_s [0:N-1][0:N-1];
  logic [31:0] in_w [0:N-1][0:N-1];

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

        assign op    = inst[ti][tj][3:0];
        assign src_a = inst[ti][tj][8:4];
        assign src_b = inst[ti][tj][13:9];
        assign dst   = inst[ti][tj][17:14];
        assign imm   = inst[ti][tj][33:18];

        // Per-tile instruction memory: 512 x 64, one read port.
        fakeram45_512x64 u_imem (
            .clk       (clk),
            .ce_in     (1'b1),
            .we_in     (1'b0),
            .addr_in   (cycle_cnt[8:0]),
            .wd_in     (64'b0),
            .w_mask_in (64'hFFFF_FFFF_FFFF_FFFF),
            .rd_out    (inst[ti][tj])
        );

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
            .clk        (clk),
            .rst_n      (rst_n),
            .en         (busy),
            .op         (op),
            .src_a      (src_a),
            .src_b      (src_b),
            .dst        (dst),
            .imm        (imm),
            .loop_idx   (cycle_cnt),
            .in_n       (in_n[ti][tj]),
            .in_e       (in_e[ti][tj]),
            .in_s       (in_s[ti][tj]),
            .in_w       (in_w[ti][tj]),
            .host_we    (1'b0),
            .host_waddr (5'b0),
            .host_wdata (32'b0),
            .host_raddr (5'b0),
            .host_rdata (),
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
