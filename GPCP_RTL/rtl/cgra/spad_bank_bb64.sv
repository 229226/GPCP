// One 64-word x 32-bit SPAD bank.
//
// Synthesis: 1R1W foundry macro (blackbox; the PPA flow supplies the real cell).
// Simulation: one write port plus three read ports, so the host window and the
// copy engine can observe the array without stealing the PE's read port.
`ifdef SYNTHESIS
(* blackbox *)
`endif
module spad_bank_bb64 (
    input  logic        clk,
    input  logic        we,
    input  logic [5:0]  waddr,
    input  logic [31:0] wdata,
    input  logic [5:0]  raddr,
    output logic [31:0] rdata,
    input  logic [5:0]  raddr2,
    output logic [31:0] rdata2,
    input  logic [5:0]  raddr3,
    output logic [31:0] rdata3
);
`ifdef SYNTHESIS
  // synthesis: foundry 1R1W macro
`else
  logic [31:0] mem [0:63];
  always_ff @(posedge clk) begin
    if (we) mem[waddr] <= wdata;
    rdata  <= mem[raddr];
    rdata2 <= mem[raddr2];
    rdata3 <= mem[raddr3];
  end
`endif
endmodule
