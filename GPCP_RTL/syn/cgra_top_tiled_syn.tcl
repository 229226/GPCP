# Synthesis script for cgra_top_tiled (Route-B 4x4 tiled CGRA).
# Derived from cgra_top_syn.tcl: same methodology ("logic fabric, RAM
# excluded" pre-layout fmax estimate) and same liberty/ABC settings, so the
# tiled-vs-shared numbers stay comparable.  Storage that this flow drops:
#   - per-tile IMEM fakeram45_512x64 macro instances (explicit, kept as
#     blackboxes only when MACRO_LIB is set, same as cgra_top with IMEM_MACRO)
#   - the two spad_bank_bb64 banks per tile (inferred $mem_v2 arrays, dropped)
#
# Run with:  make -C syn syn DESIGN=cgra_top_tiled [IMEM_MACRO=1]

set DESIGN cgra_top_tiled
set LIB    $::env(LIB)
set OUT    $::env(OUT)
set ABC_D  $::env(ABC_D)
set RTL    [file join [file dirname [info script]] .. rtl cgra]
set MACRO_LIB [expr {[info exists ::env(MACRO_LIB)] ? $::env(MACRO_LIB) : ""}]

yosys -import
if {$MACRO_LIB ne ""} {
  read_liberty -lib $MACRO_LIB
}
# CLKGATE_X1（tiled 的 per-tile 时钟门控）是标准库单元：先按黑盒读入，
# 综合后由 liberty 库正常映射。
read_liberty -lib $LIB
if {$MACRO_LIB ne ""} {
  read_slang --top $DESIGN -DSYNTHESIS --allow-use-before-declare -DIMEM_MACRO \
             $RTL/cgra_pkg.sv $RTL/cgra_desc_pkg.sv $RTL/cgra_pe_p3.sv \
             $RTL/spad_bank_bb64.sv $RTL/cgra_top_tiled.sv
} else {
  read_slang --top $DESIGN -DSYNTHESIS --allow-use-before-declare $RTL/cgra_pkg.sv $RTL/cgra_desc_pkg.sv \
             $RTL/cgra_pe_p3.sv $RTL/spad_bank_bb64.sv $RTL/cgra_top_tiled.sv
}

yosys proc
opt
memory_dff
opt
memory_collect
tee -o $OUT/mem_stat.txt stat
yosys delete {t:$mem_v2}
yosys delete {t:$print}
yosys select -clear
opt_clean -purge

# generic synthesis + technology mapping of the remaining logic
synth -top $DESIGN -flatten
autoname
renames -wire
splitnets -ports
opt -purge
dfflibmap -liberty $LIB
opt -undriven
abc -D $ABC_D -liberty $LIB \
    -script "+strash;ifraig;retime,{D},-M,6;strash;dch,-f;map,-p,-M,1,{D},-f;topo;dnsize;buffer,-p,-N,16;upsize;"
set HI_CELL [expr {[info exists ::env(HI_CELL)] ? $::env(HI_CELL) : "LOGIC1_X1"}]
set LO_CELL [expr {[info exists ::env(LO_CELL)] ? $::env(LO_CELL) : "LOGIC0_X1"}]
set HI_PIN  [expr {[info exists ::env(HI_PIN)]  ? $::env(HI_PIN)  : "Z"}]
set LO_PIN  [expr {[info exists ::env(LO_PIN)]  ? $::env(LO_PIN)  : "Z"}]
hilomap -singleton -hicell $HI_CELL $HI_PIN -locell $LO_CELL $LO_PIN
setundef -zero
opt_clean -purge

read_liberty -lib $LIB
tee -o $OUT/synth_check.txt check -mapped
tee -o $OUT/synth_stat.txt stat -liberty $LIB
write_verilog -noattr -noexpr -nohex -nodec $OUT/$DESIGN.netlist.syn.v
