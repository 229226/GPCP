# ABC-only stage for cpu_top: reads the pre-ABC RTLIL checkpoint produced by
# `PRE_ABC_ONLY=1 make syn DESIGN=cpu_top` and runs technology mapping.
#
# This split exists because ABC is the single-threaded long pole: iterating on
# the ABC recipe should not require re-running read_slang + flatten + opt.
#
# Environment:
#   OUT       result directory (same as the main flow)
#   LIB       liberty file
#   ABC_D     ABC delay target in picoseconds
#   ABC_FAST  set to 1 to use Yosys' faster (lower-QoR) default script

yosys -import

set DESIGN cpu_top
set LIB    $::env(LIB)
set OUT    $::env(OUT)
set ABC_D  $::env(ABC_D)

read_rtlil $OUT/$DESIGN.pre_abc.il
read_liberty -lib $LIB

if {[info exists ::env(ABC_FAST)] && $::env(ABC_FAST) == 1} {
    abc -fast -D $ABC_D -liberty $LIB
} else {
    abc -D $ABC_D -liberty $LIB \
        -script "+strash;ifraig;retime,{D},-M,6;strash;dch,-f;map,-p,-M,1,{D},-f;topo;dnsize;buffer,-p,-N,16;upsize;"
}

set HI_CELL [expr {[info exists ::env(HI_CELL)] ? $::env(HI_CELL) : "LOGIC1_X1"}]
set LO_CELL [expr {[info exists ::env(LO_CELL)] ? $::env(LO_CELL) : "LOGIC0_X1"}]
set HI_PIN  [expr {[info exists ::env(HI_PIN)]  ? $::env(HI_PIN)  : "Z"}]
set LO_PIN  [expr {[info exists ::env(LO_PIN)]  ? $::env(LO_PIN)  : "Z"}]
hilomap -singleton -hicell $HI_CELL $HI_PIN -locell $LO_CELL $LO_PIN
setundef -zero
opt_clean -purge

tee -o $OUT/synth_check.txt check -mapped
tee -o $OUT/synth_stat.txt stat -liberty $LIB
write_verilog -noattr -noexpr -nohex -nodec $OUT/$DESIGN.netlist.syn.v
