// -----------------------------------------------------------------------------
// IEEE-754 binary32 division (round to nearest even)
//
//   y = a / b
//
// Combinational, synthesizable.  A 26-step restoring division produces enough
// quotient bits to normalise the leading one to bit 26 and to keep the guard /
// round bits, while the final remainder drives the sticky bit.  Subnormal
// outputs are obtained through a final right shift with sticky rounding.
// -----------------------------------------------------------------------------
`ifndef FP32_DIV_SV
`define FP32_DIV_SV

module fp32_div (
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

  logic [24:0] rem, dv;
  logic [26:0] quo;
  int          efield;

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

    // ---- 26-step restoring division: quo = floor(sig_a * 2^26 / sig_b) ----
    rem = {1'b0, sig_a};
    dv  = {1'b0, sig_b};
    quo = 27'd0;
    // ratio >= 1: peel off the integer quotient bit (sig_a in [dv, 2*dv)).
    // Without this the leading quotient bit overflows the 26-step fraction loop.
    if (rem >= dv) begin
      rem = rem - dv;
      quo = 27'd1;
    end
    for (int i = 0; i < 26; i++) begin
      rem = rem << 1;
      quo = quo << 1;
      if (rem >= dv) begin
        rem = rem - dv;
        quo = quo | 27'd1;
      end
    end

    if (quo[26]) begin
      efield = ea_eff - eb_eff + 127;
    end else begin
      quo    = quo << 1;                          // ratio < 1, renormalise
      efield = ea_eff - eb_eff + 126;
    end

    if (a_nan || b_nan) begin
      y = 32'h7FC0_0000;
    end else if (a_zero && b_zero) begin
      y = 32'h7FC0_0000;
    end else if (a_inf && b_inf) begin
      y = 32'h7FC0_0000;
    end else if (a_inf) begin
      y = {sa ^ sb, 8'hFF, 23'd0};
    end else if (b_inf) begin
      y = {sa ^ sb, 31'b0};
    end else if (b_zero) begin
      y = {sa ^ sb, 8'hFF, 23'd0};
    end else if (a_zero) begin
      y = {sa ^ sb, 31'b0};
    end else if (efield <= 0) begin
      shift = 1 - efield;
      ef    = 8'd0;
      if (shift >= 28) begin
        y = {sa ^ sb, 31'b0};
      end else begin
        qx     = {37'b0, quo};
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
      mant = quo[25:3];
      if (quo[2] && (quo[1] || quo[0] || (rem != 25'd0) || mant[0])) begin
        mant = mant + 23'd1;
        if (mant == 23'd0) ef = ef + 8'd1;
      end
      if (ef >= 8'hFF) y = {sa ^ sb, 8'hFF, 23'd0};
      else             y = {sa ^ sb, ef, mant};
    end
  end

endmodule

`endif