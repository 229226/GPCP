# Synthesis script for cgra_top_tiled (Route-B 4x4 tiled CGRA).
# Derived from cgra_top_syn.tcl: same methodology (pre-layout fmax estimate)
# and same liberty/ABC settings, so the tiled-vs-shared numbers stay comparable.
#
# 2026-12-20 口径修正（重要）：
#   - IMEM 固定按 fakeram45_512x64 黑盒综合（-DIMEM_MACRO + macro liberty）。
#     旧流程默认删掉 IMEM 数组，读出数据变 x，PE 的译码/执行数据通路会被
#     当成 don't-care 折叠，面积和 fmax 都会失真。
#   - spad_bank_bb64 在 `ifdef SYNTHESIS 分支带 (* blackbox *)，读口数据保持
#     为真实网络（宏本身不参与逻辑面积，单独记账）。
#   - PERF_EN 默认 0：PPA 面积不含 perf_* 调试计数器；仿真/bench 默认仍是 1，
#     `PERF_EN=1 make -C syn syn ...` 可综合含 perf 的版本。
#
# Run with:  make -C syn syn DESIGN=cgra_top_tiled [PERF_EN=1]

set DESIGN cgra_top_tiled
set LIB    $::env(LIB)
set OUT    $::env(OUT)
set ABC_D  $::env(ABC_D)
set RTL    [file join [file dirname [info script]] .. rtl cgra]
set ROOT   [file normalize [file join [file dirname [info script]] ..]]
set FERAM  [file join $ROOT third_party pdk nangate45 lib fakeram45_512x64.lib]
set PERF_EN [expr {[info exists ::env(PERF_EN)] ? $::env(PERF_EN) : "0"}]

yosys -import
read_liberty -lib $FERAM
read_liberty -lib $LIB
if {$PERF_EN} {
  read_slang --top $DESIGN -DSYNTHESIS -DIMEM_MACRO --allow-use-before-declare \
             $RTL/cgra_pkg.sv $RTL/cgra_desc_pkg.sv $RTL/cgra_pe_p3.sv \
             $RTL/spad_bank_bb64.sv $RTL/cgra_top_tiled.sv
} else {
  read_slang --top $DESIGN -DSYNTHESIS -DIMEM_MACRO -DPERF_DISABLE --allow-use-before-declare \
             $RTL/cgra_pkg.sv $RTL/cgra_desc_pkg.sv $RTL/cgra_pe_p3.sv \
             $RTL/spad_bank_bb64.sv $RTL/cgra_top_tiled.sv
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

# generic synthesis + technology mapping of the remaining logic.
# Yosys >= 0.72 runs its own "new flow" ABC (&nf) inside synth; on this design
# that pre-mapping costs ~15% fmax even after the explicit ABC below re-maps it.
# Skip synth's ABC and let the explicit ABC pass map straight from generic gates.
synth -top $DESIGN -flatten -noabc
autoname
yosys rename -wire
splitnets -ports
opt -purge
dfflibmap -liberty $LIB
opt -undriven
# ABC_EXE overrides the ABC binary (A/B against an older ABC when a Yosys
# upgrade changes yosys-abc); empty keeps the suite's own yosys-abc.
if {[info exists ::env(ABC_EXE)] && $::env(ABC_EXE) ne ""} {
  abc -exe $::env(ABC_EXE) -D $ABC_D -liberty $LIB \
      -script "+strash;ifraig;retime,{D},-M,6;strash;dch,-f;map,-p,-M,1,{D},-f;topo;dnsize;buffer,-p,-N,16;upsize;"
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

# NOTE: stat only reads the std-cell liberty on purpose: fakeram45 / spad_bank
# are storage macros; their area is accounted for separately, not in the
# "logic fabric" number.  (stat prints 'area unknown' for those cell types.)
read_liberty -lib $LIB
tee -o $OUT/synth_check.txt check -mapped
tee -o $OUT/synth_stat.txt stat -liberty $LIB
write_verilog -noattr -noexpr -nohex -nodec $OUT/$DESIGN.netlist.syn.v
