// Explicit fanout buffer for the PPA/RTL fanout fixes.
//
// In synthesis this is a real Nangate45 BUF_X4 (the liberty is read with
// `read_liberty -lib`, so Yosys sees the cell).  In simulation it is a wire,
// so the functional testbench needs no technology library.
module cgra_buf (
    input  logic A,
    output logic Z
);
`ifdef SYNTHESIS
  (* keep *) BUF_X4 u_buf (.A(A), .Z(Z));
`else
  assign Z = A;
`endif
endmodule
