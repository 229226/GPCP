// Synthesis-only blackbox for one 64-word x 32-bit SPAD bank (1R1W).
(* blackbox *)
module spad_bank_bb64 (
    input  logic        clk,
    input  logic        we,
    input  logic [5:0]  waddr,
    input  logic [31:0] wdata,
    input  logic [5:0]  raddr,
    output logic [31:0] rdata
);
endmodule
