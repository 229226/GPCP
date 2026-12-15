// Thin Verilog shell for the Verilator harness.  All stimulus comes from
// tb_tiled.cpp; this module only exposes the DUT ports at the top level.
`timescale 1ns/1ps

module tb_tiled (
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
    input  logic        host_imem_we,
    input  logic [3:0]  host_imem_tile,
    input  logic [8:0]  host_imem_addr,
    input  logic [63:0] host_imem_data,
    input  logic [3:0]  host_dbg_tile,
    input  logic        host_dbg_we,
    input  logic [4:0]  host_dbg_waddr,
    input  logic [31:0] host_dbg_wdata,
    input  logic [4:0]  host_dbg_raddr,
    output logic [31:0] host_dbg_rdata
);

  cgra_top_tiled u_dut (
      .clk            (clk),
      .rst_n          (rst_n),
      .wr_en          (wr_en),
      .wr_addr        (wr_addr),
      .wr_data        (wr_data),
      .rd_addr        (rd_addr),
      .rd_data        (rd_data),
      .din            (din),
      .busy           (busy),
      .done           (done),
      .cycle_o        (cycle_o),
      .irq_o          (irq_o),
      .dbg_o          (dbg_o),
      .host_imem_we   (host_imem_we),
      .host_imem_tile (host_imem_tile),
      .host_imem_addr (host_imem_addr),
      .host_imem_data (host_imem_data),
      .host_dbg_tile  (host_dbg_tile),
      .host_dbg_we    (host_dbg_we),
      .host_dbg_waddr (host_dbg_waddr),
      .host_dbg_wdata (host_dbg_wdata),
      .host_dbg_raddr (host_dbg_raddr),
      .host_dbg_rdata (host_dbg_rdata)
  );

endmodule
