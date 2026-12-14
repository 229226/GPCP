// -----------------------------------------------------------------------------
// IEEE-754 binary32 addition / subtraction (round to nearest even)
//
//   y = a + b
//
// Combinational, synthesizable.  The significands are aligned with three extra
// low bits (guard / round / sticky), the smaller operand's shifted-out bits are
// collapsed into the sticky bit, and the sum is normalised before a single
// round-to-nearest-even step.  Subtraction is realised by the caller flipping
// the sign bit of b (see cgra_pe).
// -----------------------------------------------------------------------------
`ifndef FP32_ADD_SV
`define FP32_ADD_SV

module fp32_add (
    input  logic [31:0] a,
    input  logic [31:0] b,
    output logic [31:0] y
);

  logic        sa, sb;
  logic [7:0]  ea, eb;
  logic [22:0] ma, mb;
  logic        a_zero, b_zero, a_inf, b_inf, a_nan, b_nan;

  logic [23:0] sig_a, sig_b;
  logic [7:0]  ea_eff, eb_eff;

  logic        a_ge;
  logic        big_sign, small_sign;
  logic [23:0] big_sig, small_sig;
  logic [7:0]  big_exp, small_exp, exp_diff;

  logic [26:0] big_w, small_w, small_al;
  logic [27:0] sum, res;
  logic        carry_sticky;
  int          exp_res;

  logic [22:0] mant;
  logic [7:0]  ef;

  always_comb begin
    sa = a[31]; ea = a[30:23]; ma = a[22:0];
    sb = b[31]; eb = b[30:23]; mb = b[22:0];

    a_zero = (ea == 8'd0) && (ma == 23'd0);
    b_zero = (eb == 8'd0) && (mb == 23'd0);
    a_inf  = (ea == 8'hFF) && (ma == 23'd0);
    b_inf  = (eb == 8'hFF) && (mb == 23'd0);
    a_nan  = (ea == 8'hFF) && (ma != 23'd0);
    b_nan  = (eb == 8'hFF) && (mb != 23'd0);

    // significand with implicit bit; subnormals keep a zero implicit bit but
    // share the effective exponent 1 so magnitudes still order correctly
    sig_a  = (ea == 8'd0) ? {1'b0, ma} : {1'b1, ma};
    sig_b  = (eb == 8'd0) ? {1'b0, mb} : {1'b1, mb};
    ea_eff = (ea == 8'd0) ? 8'd1 : ea;
    eb_eff = (eb == 8'd0) ? 8'd1 : eb;

    // order by magnitude: big = larger |x|
    a_ge       = ({ea_eff, sig_a} >= {eb_eff, sig_b});
    big_sign   = a_ge ? sa : sb;
    small_sign = a_ge ? sb : sa;
    big_exp    = a_ge ? ea_eff : eb_eff;
    small_exp  = a_ge ? eb_eff : ea_eff;
    big_sig    = a_ge ? sig_a : sig_b;
    small_sig  = a_ge ? sig_b : sig_a;

    exp_diff = big_exp - small_exp;
    big_w    = {big_sig, 3'b000};
    small_w  = {small_sig, 3'b000};

    if (exp_diff == 8'd0) begin
      small_al = small_w;
    end else if (exp_diff >= 8'd27) begin
      // everything shifted out, leave just a sticky marker in the round position
      small_al = (small_sig != 24'd0) ? 27'd1 : 27'd0;
    end else begin
      small_al = small_w >> exp_diff;
      if (|(small_w & ((27'd1 << exp_diff) - 27'd1)))
        small_al[0] = 1'b1;
    end

    if (big_sign == small_sign)
      sum = {1'b0, big_w} + {1'b0, small_al};
    else
      sum = {1'b0, big_w} - {1'b0, small_al};

    res     = sum;
    exp_res = big_exp;

    // a same-sign sum may carry out of bit 26
    if (res[27]) begin
      carry_sticky = res[0];
      res          = res >> 1;
      res[0]       = res[0] | carry_sticky;
      exp_res      = exp_res + 1;
    end

    // left normalise (only the subtraction path can land below bit 26)
    for (int i = 0; i < 27; i++) begin
      if ((res != 28'd0) && !res[26] && (exp_res > 1)) begin
        res     = res << 1;
        exp_res = exp_res - 1;
      end
    end

    if (a_nan || b_nan) begin
      y = 32'h7FC0_0000;
    end else if (a_inf && b_inf) begin
      y = (sa == sb) ? {sa, 31'h7F80_0000} : 32'h7FC0_0000;
    end else if (a_inf) begin
      y = a;
    end else if (b_inf) begin
      y = b;
    end else if (a_zero && b_zero) begin
      y = (sa == sb) ? a : 32'b0;
    end else if (a_zero) begin
      y = b;
    end else if (b_zero) begin
      y = a;
    end else if (res == 28'd0) begin
      y = 32'b0;
    end else begin
      // res[26] set -> normal; otherwise exp_res == 1 and the value is subnormal
      ef = res[26] ? 8'(exp_res) : 8'd0;
      if (res[26] && (exp_res >= 255)) begin
        y = {big_sign, 8'hFF, 23'd0};
      end else begin
        mant = res[25:3];
        if (res[2] && (res[1] || res[0] || mant[0])) begin
          mant = mant + 23'd1;
          if (mant == 23'd0) ef = ef + 8'd1;   // carry (subnormal -> smallest normal)
        end
        if (ef >= 8'hFF) y = {big_sign, 8'hFF, 23'd0};
        else             y = {big_sign, ef, mant};
      end
    end
  end

endmodule

`endif