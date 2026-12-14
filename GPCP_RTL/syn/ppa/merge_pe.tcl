# Merge the once-mapped cgra_pe netlist with the peonce top netlist.
# Inputs: LIB, MACRO_LIB, SPAD_BB, MERGED, OUT, TOP
yosys read_liberty -lib $::env(LIB)
if {[info exists ::env(MACRO_LIB)] && $::env(MACRO_LIB) ne ""} {
  yosys read_liberty -lib $::env(MACRO_LIB)
}
yosys read_verilog -sv $::env(SPAD_BB)
yosys read_verilog $::env(MERGED)
yosys hierarchy -check -top $::env(TOP)
yosys flatten
yosys opt_clean -purge
yosys tee -o $::env(OUT)/synth_check.txt check
yosys tee -o $::env(OUT)/synth_stat.txt stat -liberty $::env(LIB)
yosys write_verilog -noattr -noexpr -nohex -nodec \
    $::env(OUT)/$::env(TOP).netlist.syn.v
