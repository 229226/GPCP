// One 64-word x 32-bit SPAD bank (1R1W).
//
// In synthesis this is a blackbox (the real macro comes from the foundry
// memory compiler and is only used by the PPA flow).  In simulation it is a
// behavioural 1R1W array so the functional testbench can store and load.
module spad_bank_bb64 (
    input  logic        clk,
    input  logic        we,
    input  logic [5:0]  waddr,
    input  logic [31:0] wdata,
    input  logic [5:0]  raddr,
    output logic [31:0] rdata
);
`ifdef SYNTHESIS
  // synthesis: foundry macro
`else
  logic [31:0] mem [0:63];
  always_ff @(posedge clk) begin
    if (we) mem[waddr] <= wdata;
    rdata <= mem[raddr];
  end
`endif
endmodule
