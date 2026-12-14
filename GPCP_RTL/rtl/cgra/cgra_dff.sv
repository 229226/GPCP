// Explicit register replica for the per-lane fill-control copies.
// In synthesis this is a real Nangate45 DFFR_X1; in simulation it is a
// behavioural flop.  The wrapper prevents opt_merge from collapsing the
// 32 copies back into one high-fanout register.
module cgra_dff (
    input  logic clk,
    input  logic rst_n,
    input  logic D,
    output logic Q
);
`ifdef SYNTHESIS
  (* keep, dont_touch *) DFFR_X1 u_dff (.CK(clk), .D(D), .Q(Q), .RN(rst_n));
`else
  always_ff @(posedge clk or negedge rst_n)
    if (!rst_n) Q <= 1'b0;
    else        Q <= D;
`endif
endmodule
