// Synthesis-only blackbox for one SPAD bank (32 words x 32 bit, 1R1W).
//
// The real storage is a multi-ported register file / SRAM macro and is
// accounted separately in the PPA report.  Keeping the array out of Yosys
// avoids the 51k-signal proc_mux expansion (and the later delete/opt_clean
// sweep) that dominated array synthesis time.
//
// This module is instantiated only when SPAD_MACRO is defined (PPA flow).
// Functional simulation keeps using the inferred array in cgra_array.sv.
(* blackbox *)
module spad_bank_bb (
    input  logic        clk,
    input  logic        we,
    input  logic [4:0]  waddr,
    input  logic [31:0] wdata,
    input  logic [4:0]  raddr,
    output logic [31:0] rdata
);
endmodule
