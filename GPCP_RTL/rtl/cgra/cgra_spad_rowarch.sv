// Synthesis-only row-partitioned spad PoC.
//
// 32 logical banks = 2 pages x 16 banks x 64 words (8 KiB), partitioned as
// 4 PE rows x 4 banks/page.  Each logical bank has two read copies (D), and
// the bank read/grant is registered (C) so the crossbar is a 4:1 mux per row
// instead of a 16:64 global crossbar.
//
// External 11-bit address mapping is kept as the old logical address:
//   page = addr[10], bank4 = addr[9:6], word6 = {addr[5], addr[4:0]}
// (a bijection from the old page[10]+bank5[9:5]+word5[4:0]).
`ifndef CGRA_SPAD_ROWARCH_SV
`define CGRA_SPAD_ROWARCH_SV

module cgra_spad_rowarch (
    input  logic        clk,
    input  logic        rst_n,

    input  logic        pe_rd_v [0:15],
    input  logic        pe_rd_pg [0:15],
    input  logic [4:0]  pe_rd_pb [0:15],
    input  logic [4:0]  pe_rd_pw [0:15],
    input  logic        pe_wr_v [0:15],
    input  logic        pe_wr_pg [0:15],
    input  logic [4:0]  pe_wr_pb [0:15],
    input  logic [4:0]  pe_wr_pw [0:15],
    input  logic [31:0] pe_wdata [0:15],
    output logic [31:0] pe_rdata_sp [0:15],

    // DMA (old 5-bit page-relative bank/word ports)
    input  logic        dma_re,
    input  logic        dma_page,
    input  logic [4:0]  dma_rd_pb0,
    input  logic [4:0]  dma_rd_pw0,
    input  logic [4:0]  dma_rd_pb1,
    input  logic [4:0]  dma_rd_pw1,
    input  logic        dma_we0,
    input  logic [4:0]  dma_wr_pb0,
    input  logic [4:0]  dma_wr_pw0,
    input  logic [31:0] dma_wdata0,
    input  logic        dma_we1,
    input  logic [4:0]  dma_wr_pb1,
    input  logic [4:0]  dma_wr_pw1,
    input  logic [31:0] dma_wdata1,
    output logic [31:0] dma_rd_data0,
    output logic [31:0] dma_rd_data1,

    // Host window (old 6-bit physical bank / 5-bit word)
    input  logic        host_rd_v,
    input  logic [5:0]  host_rd_bank,
    input  logic [4:0]  host_rd_word,
    input  logic        host_sp_we,
    input  logic [5:0]  host_bank,
    input  logic [4:0]  host_word,
    input  logic [31:0] wr_data,
    output logic [31:0] host_rd_data,

    output logic spad_rd_conflict,
    output logic spad_wr_conflict,
    output logic spad_same_word_wr
);
  localparam int ROWS = 4;
  localparam int LBANKS = 4;     // banks per row per page
  localparam int WORDS = 64;
  localparam int COPIES = 2;

  // per-copy, per-logical-bank ports
  logic [31:0] bank_rd_addr [0:COPIES-1][0:31];
  logic [31:0] bank_rd_data [0:COPIES-1][0:31];
  logic [31:0] bank_wr_addr [0:COPIES-1][0:31];
  logic [31:0] bank_wr_data [0:COPIES-1][0:31];
  logic        bank_wr_en   [0:COPIES-1][0:31];

  // Registered read grant (stage 1), indexed by page/row/local-bank/q.
  logic [3:0]  rd_sel_q [0:1][0:ROWS-1][0:LBANKS-1];
  logic [31:0] rd_data_q [0:1][0:ROWS-1][0:LBANKS-1];
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      for (int p = 0; p < 2; p++)
        for (int r = 0; r < ROWS; r++)
          for (int b = 0; b < LBANKS; b++) begin
            rd_sel_q[p][r][b]  <= 4'd0;
            rd_data_q[p][r][b] <= 32'd0;
          end
    end else begin
      for (int p = 0; p < 2; p++)
        for (int r = 0; r < ROWS; r++)
          for (int b = 0; b < LBANKS; b++) begin
            rd_sel_q[p][r][b] <= 4'd0;
            for (int q = 0; q < 4; q++)
              if (pe_rd_v[r*4+q] && (pe_rd_pg[r*4+q] == 1'(p)) &&
                  (pe_rd_pb[r*4+q][3:2] == 2'(r)) &&
                  (pe_rd_pb[r*4+q][1:0] == 2'(b)))
                rd_sel_q[p][r][b] <= 4'(1 << q);
          end
    end
  end

  // Per page, per row, per local bank: 4:1 priority read/write arbitration.
  generate
    for (genvar pg = 0; pg < 2; pg++) begin : g_page
      for (genvar r = 0; r < ROWS; r++) begin : g_row
        for (genvar b = 0; b < LBANKS; b++) begin : g_bank
          localparam int BIDX = pg*16 + r*LBANKS + b;
          logic [5:0] rd_word;
          logic       rd_v;
          logic [5:0] wr_word;
          logic       wr_v;
          logic [31:0] wr_data_b;
          always_comb begin
            rd_word = 6'd0;
            rd_v    = 1'b0;
            wr_word = 6'd0;
            wr_v    = 1'b0;
            wr_data_b = 32'd0;
            for (int q = 0; q < 4; q++) begin
              if (!rd_v && pe_rd_v[r*4+q] && (pe_rd_pg[r*4+q] == 1'(pg)) &&
                  (pe_rd_pb[r*4+q][3:2] == 2'(r)) &&
                  (pe_rd_pb[r*4+q][1:0] == 2'(b))) begin
                rd_v = 1'b1;
                rd_word = {pe_rd_pb[r*4+q][4], pe_rd_pw[r*4+q]};
              end
            end
            for (int q = 0; q < 4; q++) begin
              if (!wr_v && pe_wr_v[r*4+q] && (pe_wr_pg[r*4+q] == 1'(pg)) &&
                  (pe_wr_pb[r*4+q][3:2] == 2'(r)) &&
                  (pe_wr_pb[r*4+q][1:0] == 2'(b))) begin
                wr_v = 1'b1;
                wr_word = {pe_wr_pb[r*4+q][4], pe_wr_pw[r*4+q]};
                wr_data_b = pe_wdata[r*4+q];
              end
            end
            // Host/DMA write ports: page/row/local bank decode.
            if (host_sp_we && (host_bank[5] == 1'(pg)) &&
                (host_bank[3:2] == 2'(r)) && (host_bank[1:0] == 2'(b))) begin
              wr_v = 1'b1;
              wr_word = {host_bank[4], host_word};
              wr_data_b = wr_data;
            end
            if (dma_we0 && (dma_page == 1'(pg)) &&
                (dma_wr_pb0[3:2] == 2'(r)) && (dma_wr_pb0[1:0] == 2'(b))) begin
              wr_v = 1'b1;
              wr_word = {dma_wr_pb0[4], dma_wr_pw0};
              wr_data_b = dma_wdata0;
            end
            if (dma_we1 && (dma_page == 1'(pg)) &&
                (dma_wr_pb1[3:2] == 2'(r)) && (dma_wr_pb1[1:0] == 2'(b))) begin
              wr_v = 1'b1;
              wr_word = {dma_wr_pb1[4], dma_wr_pw1};
              wr_data_b = dma_wdata1;
            end
          end
          assign bank_rd_addr[0][BIDX] = {26'd0, rd_word};
          assign bank_rd_addr[1][BIDX] = {26'd0, rd_word};
          assign bank_wr_addr[0][BIDX] = {26'd0, wr_word};
          assign bank_wr_addr[1][BIDX] = {26'd0, wr_word};
          assign bank_wr_data[0][BIDX] = wr_data_b;
          assign bank_wr_data[1][BIDX] = wr_data_b;
          assign bank_wr_en[0][BIDX]   = wr_v;
          assign bank_wr_en[1][BIDX]   = wr_v;
        end
      end
    end
  endgenerate

  // Two read copies.  In this synthesis PoC, copy 0 is read for even PE
  // lanes and copy 1 for odd PE lanes; writes broadcast to both.
  genvar c, b;
  generate
    for (c = 0; c < COPIES; c++) begin : g_copy
      for (b = 0; b < 32; b++) begin : g_mem
        spad_bank_bb64 u_bank (
            .clk   (clk),
            .we    (bank_wr_en[c][b]),
            .waddr (bank_wr_addr[c][b][5:0]),
            .wdata (bank_wr_data[c][b]),
            .raddr (bank_rd_addr[c][b][5:0]),
            .rdata (bank_rd_data[c][b])
        );
      end
    end
  endgenerate

  // Stage-2 mux: each PE reads the bank selected by its row's registered grant.
  always_comb begin
    for (int p = 0; p < 16; p++) begin
      pe_rdata_sp[p] = 32'd0;
      for (int b = 0; b < LBANKS; b++)
        if (rd_sel_q[pe_rd_pg[p]][p/4][b][p%4])
          pe_rdata_sp[p] = bank_rd_data[p%2][pe_rd_pg[p]*16 + (p/4)*LBANKS+b];
    end
  end

  // Host read path (copy 0).
  always_comb begin
    host_rd_data = 32'd0;
    if (host_rd_v && (host_rd_bank[3:2] < 2'(ROWS)) &&
        (host_rd_bank[1:0] < 2'(LBANKS)))
      host_rd_data = bank_rd_data[0][host_rd_bank[5]*16 + host_rd_bank[3:2]*4 + host_rd_bank[1:0]];
  end

  assign dma_rd_data0 = 32'd0;
  assign dma_rd_data1 = 32'd0;
  assign spad_rd_conflict = 1'b0;
  assign spad_wr_conflict = 1'b0;
  assign spad_same_word_wr = 1'b0;
endmodule

`endif
