// -----------------------------------------------------------------------------
// IEEE-754 binary32 multiplication (round to nearest even)
//
//   y = a * b
//
// Combinational, synthesizable.  Subnormal inputs are normalised first, the
// 24x24 significand product is kept to 48 bits and rounded once.  The product
// scale is chosen so that the leading one sits at bit 47; subnormal outputs are
// produced by a final right shift with sticky rounding.
// -----------------------------------------------------------------------------
`ifndef FP32_MUL_SV
`define FP32_MUL_SV

module fp32_mul (
    input  logic [31:0] a,
    input  logic [31:0] b,
    output logic [31:0] y
);

  logic        sa, sb;
  logic [7:0]  ea, eb;
  logic [22:0] ma, mb;
  logic        a_zero, b_zero, a_inf, b_inf, a_nan, b_nan;

  logic [23:0] sig_a, sig_b, tmp_a, tmp_b;
  int          ea_eff, eb_eff, k;

  logic [47:0] prod, q;
  logic        sh;
  int          eeff, efield;

  logic [63:0] qx, qs;
  logic [27:0] rsub;
  logic        sticky;
  logic [22:0] mant;
  logic [7:0]  ef;
  int          shift;

  always_comb begin
    sa = a[31]; ea = a[30:23]; ma = a[22:0];
    sb = b[31]; eb = b[30:23]; mb = b[22:0];

    a_zero = (ea == 8'd0) && (ma == 23'd0);
    b_zero = (eb == 8'd0) && (mb == 23'd0);
    a_inf  = (ea == 8'hFF) && (ma == 23'd0);
    b_inf  = (eb == 8'hFF) && (mb == 23'd0);
    a_nan  = (ea == 8'hFF) && (ma != 23'd0);
    b_nan  = (eb == 8'hFF) && (mb != 23'd0);

    // ---- normalise operand A ----
    tmp_a = {1'b0, ma};
    k     = 0;
    if (ea == 8'd0) begin
      for (int i = 0; i < 24; i++)
        if (!tmp_a[23]) begin tmp_a = tmp_a << 1; k = k + 1; end
      sig_a  = tmp_a;
      ea_eff = 1 - k;
    end else begin
      sig_a  = {1'b1, ma};
      ea_eff = int'(ea);
    end

    // ---- normalise operand B ----
    tmp_b = {1'b0, mb};
    k     = 0;
    if (eb == 8'd0) begin
      for (int i = 0; i < 24; i++)
        if (!tmp_b[23]) begin tmp_b = tmp_b << 1; k = k + 1; end
      sig_b  = tmp_b;
      eb_eff = 1 - k;
    end else begin
      sig_b  = {1'b1, mb};
      eb_eff = int'(eb);
    end

    prod = sig_a * sig_b;                        // in [2^46, 2^48)
    sh   = prod[47] ? 1'b0 : 1'b1;               // normalise leading one to bit 47
    q    = prod << sh;
    eeff = ea_eff + eb_eff - int'(sh);
    efield = eeff - 126;

    if (a_nan || b_nan) begin
      y = 32'h7FC0_0000;
    end else if ((a_zero && b_inf) || (b_zero && a_inf)) begin
      y = 32'h7FC0_0000;
    end else if (a_inf || b_inf) begin
      y = {sa ^ sb, 8'hFF, 23'd0};
    end else if (a_zero || b_zero) begin
      y = {sa ^ sb, 31'b0};
    end else if (efield <= 0) begin
      shift = 148 - eeff;
      ef    = 8'd0;
      if (shift >= 48) begin
        y = {sa ^ sb, 31'b0};
      end else begin
        qx     = {16'b0, q};
        qs     = qx >> shift;
        rsub   = qs[27:0];
        sticky = |(qx & ((64'd1 << shift) - 64'd1));
        if (sticky) rsub[0] = 1'b1;
        mant = rsub[25:3];
        if (rsub[2] && (rsub[1] || rsub[0] || mant[0])) begin
          mant = mant + 23'd1;
          if (mant == 23'd0) ef = 8'd1;
        end
        y = {sa ^ sb, ef, mant};
      end
    end else if (efield >= 255) begin
      y = {sa ^ sb, 8'hFF, 23'd0};
    end else begin
      ef   = 8'(efield);
      mant = q[46:24];
      if (q[23] && (q[22] || (|q[21:0]) || mant[0])) begin
        mant = mant + 23'd1;
        if (mant == 23'd0) ef = ef + 8'd1;
      end
      if (ef >= 8'hFF) y = {sa ^ sb, 8'hFF, 23'd0};
      else             y = {sa ^ sb, ef, mant};
    end
  end

endmodule

`endif