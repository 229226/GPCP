# Parameterised yosys synthesis for the data-path PPA matrix.
#
# This is the same recipe as syn/cgra_top_syn.tcl (slang frontend, flatten,
# dfflibmap, ABC with the project's -D target, tie-cell mapping), but every
# design-specific input comes from the environment so that one script can map
# {i32, fp32, i64} x {cgra_pe, cgra_top} onto the same library:
#
#   DESIGN     - top module to elaborate (cgra_pe or cgra_top)
#   RTL        - directory holding that datapath's *.sv sources
#   LIB        - standard-cell liberty
#   OUT        - result directory
#   ABC_D      - ABC delay target (matches syn/Makefile: 1000 / CLK_FREQ_MHZ)
#   MACRO_LIB  - optional SRAM macro liberty, read as a blackbox library
#   IMEM_MACRO - 1 to select the explicit fakeram45 IMEM instances
#   SPAD_MACRO - 1 to replace the inferred spad array with spad_bank_bb
#                blackboxes (area is added separately by ppa_report.py)
#   FLOW       - synth (default, flat `synth -flatten`) or hier
#                (map cgra_pe/cgra_top separately, then flatten for stat/STA)
#
# Only the *.sv files present in RTL are read: the i64 clone is allowed to
# drop optional top-level files, and the fixed directory mapping in
# run_dp_ppa.sh must not depend on a particular file list.

set DESIGN   $::env(DESIGN)
set RTL      $::env(RTL)
set LIB      $::env(LIB)
set OUT      $::env(OUT)
set ABC_D    $::env(ABC_D)
set MACRO_LIB [expr {[info exists ::env(MACRO_LIB)] ? $::env(MACRO_LIB) : ""}]
set IMEM_MACRO [expr {[info exists ::env(IMEM_MACRO)] ? $::env(IMEM_MACRO) : 0}]
# SPAD_MACRO=1 replaces the inferred 64-bank array with spad_bank_bb
# blackboxes; storage area is accounted separately in ppa_report.py.
set SPAD_MACRO [expr {[info exists ::env(SPAD_MACRO)] ? $::env(SPAD_MACRO) : 0}]
# FLOW=hier maps cgra_pe and cgra_top separately, then flattens the mapped
# netlist for stat/STA (avoids the 815k-gate flat ABC network).
set FLOW [expr {[info exists ::env(FLOW)] ? $::env(FLOW) : "synth"}]
# PE_BLACKBOX=1 compiles cgra_pe as a blackbox (PE-once top-level pass).
set PE_BLACKBOX [expr {[info exists ::env(PE_BLACKBOX)] ? $::env(PE_BLACKBOX) : 0}]
# PE_ONCE_PE=1 keeps cgra_pe's vector ports (no splitnets) so the peonce
# top netlist can instantiate the mapped PE by bus ports.
set PE_ONCE_PE [expr {[info exists ::env(PE_ONCE_PE)] ? $::env(PE_ONCE_PE) : 0}]
# NO_DFF_MERGE=1 appends -noff to the fast opt pass, preserving replicated
# DFFs such as the per-lane l1_filling copies.
set FAST_OPT "-fast -purge"
if {[info exists ::env(NO_DFF_MERGE)] && $::env(NO_DFF_MERGE) eq "1"} {
  set FAST_OPT "-fast -noff -purge"
}

# NO_OPT_MERGE=1: for cgra_top only, use opt_expr + opt_clean instead of
# `opt -fast`, so opt_merge cannot collapse the per-lane fill DFF copies.
proc fast_opt {} {
  global DESIGN FAST_OPT
  if {[info exists ::env(NO_OPT_MERGE)] && $::env(NO_OPT_MERGE) eq "1" &&
      $DESIGN eq "cgra_top"} {
    yosys opt_expr
    yosys opt_clean -purge
  } else {
    yosys opt {*}$FAST_OPT
  }
}

set SV_FILES [lsort [glob -nocomplain -directory $RTL *.sv]]
if {[llength $SV_FILES] == 0} {
  error "no SystemVerilog sources under $RTL"
}

# SRAM macro liberty (fakeRAM45) is read as a blackbox library so explicit IMEM
# macro instances survive synthesis and show up in the netlist.  PE-level runs
# leave MACRO_LIB empty: a bare datapath has no IMEM.
if {$MACRO_LIB ne ""} {
  yosys read_liberty -lib $MACRO_LIB
}
# The standard-cell liberty is read as a blackbox library up front so the
# explicit cgra_buf/BUF_X4 fanout buffers are known to read_slang.  The same
# liberty is read again after mapping for stat/check.
yosys read_liberty -lib $LIB
set DEFS [list -DSYNTHESIS]
if {$IMEM_MACRO eq "1"} { lappend DEFS -DIMEM_MACRO }
if {$SPAD_MACRO eq "1"} { lappend DEFS -DSPAD_MACRO }
if {[info exists ::env(SPAD_ARCH_ROW)] && $::env(SPAD_ARCH_ROW) eq "1"} {
  lappend DEFS -DSPAD_ARCH_ROW
}
if {$PE_BLACKBOX eq "1"} { lappend DEFS -DPE_BLACKBOX }
# Slang flattens by default; keep cgra_pe/cgra_array modules for hier ABC.
if {$FLOW eq "hier" || $FLOW eq "peonce" || $FLOW eq "lean"} { lappend DEFS --keep-hierarchy }
yosys read_slang --top $DESIGN --ignore-initial {*}$DEFS {*}$SV_FILES

yosys proc
if {$FLOW eq "hier" || $FLOW eq "peonce" || $FLOW eq "lean"} {
  # Full `opt` iterates >100 times on the unflattened 470k-gate design;
  # -fast is enough before memory_collect (spad is blackboxed).
  yosys opt -fast
  yosys memory_dff
  yosys opt -fast
} else {
  yosys opt
  yosys memory_dff
  yosys opt
}
yosys memory_collect
yosys tee -o $OUT/mem_stat.txt stat
# Drop inferred RAM arrays and $print cells (they carry `keep` and block
# optimization): storage is accounted for by the macro count / docs, not here.
yosys delete {t:$mem_v2}
yosys delete {t:$print}
yosys select -clear
yosys opt_clean -purge
if {$FLOW eq "lean"} {
  # Fast iteration: non-timing ABC, no retime/dch/buffer insertion.
  # Area is pessimistic and fmax is not representative; use only for RTL
  # compile/function sanity before a final `hier` run.
  yosys hierarchy -check -top $DESIGN
  yosys proc
  fast_opt
  yosys techmap
  fast_opt
  yosys dfflibmap -liberty $LIB
  yosys opt -fast -undriven
  yosys abc -fast -liberty $LIB
  yosys flatten
  yosys opt_clean -purge
} elseif {$FLOW eq "peonce"} {
  # PE-once top pass: cgra_pe is a blackbox, so ABC maps only the array
  # routing/control.  The PE itself is synthesised once by a separate
  # DESIGN=cgra_pe run and merged in by run_dp_ppa.sh.
  yosys hierarchy -check -top $DESIGN
  # Inline the many tiny cgra_buf wrappers; leave the cgra_pe blackboxes.
  yosys flatten
  yosys proc
  fast_opt
  yosys techmap
  fast_opt
  yosys dfflibmap -liberty $LIB
  yosys opt -fast -undriven
  set _abc "+strash;map,-p,-M,1,{D},-f;topo;dnsize;buffer,-p,-N,16;upsize;"
  # 可选：额外再跑一轮更激进的缓冲，压制 DFF 输出的大扇出（默认关闭）
  if {[info exists ::env(ABC_EXTRA)] && $::env(ABC_EXTRA) ne ""} { append _abc $::env(ABC_EXTRA) }
  yosys abc -D $ABC_D -liberty $LIB -script $_abc
} elseif {$FLOW eq "hier"} {
  # Hierarchical PPA: ABC sees cgra_pe (10k gates) and cgra_top (routing)
  # separately; flatten the already-mapped netlist only for stat/STA.
  yosys hierarchy -check -top $DESIGN
  yosys proc
  fast_opt
  yosys techmap
  fast_opt
  yosys dfflibmap -liberty $LIB
  yosys opt -fast -undriven
  # No retime/dch here: they dominate ABC time on the 550k-gate top even
  # with hierarchy.  map -p is still timing-driven; area/fmax are slightly
  # worse than the flat synth+retime recipe, but the flow finishes.
  yosys abc -D $ABC_D -liberty $LIB \
      -script "+strash;map,-p,-M,1,{D},-f;topo;dnsize;buffer,-p,-N,16;upsize;"
  yosys flatten
  yosys opt_clean -purge
} else {
  # Yosys >= 0.72's internal ABC (&nf) pre-mapping hurts timing on these
  # datapaths; map straight from generic gates with the explicit ABC below.
  yosys synth -top $DESIGN -flatten -noabc
  yosys autoname
  # yosys 0.52 renamed the old `renames` pass to `rename`.
  yosys rename -wire
  if {$PE_ONCE_PE ne "1"} {
    yosys splitnets -ports
  }
  yosys opt -purge
  yosys dfflibmap -liberty $LIB
  yosys opt -undriven
  yosys abc -D $ABC_D -liberty $LIB \
      -script "+strash;ifraig;retime,{D},-M,6;strash;dch,-f;map,-p,-M,1,{D},-f;topo;dnsize;buffer,-p,-N,16;upsize;"
}

set HI_CELL [expr {[info exists ::env(HI_CELL)] ? $::env(HI_CELL) : "LOGIC1_X1"}]
set LO_CELL [expr {[info exists ::env(LO_CELL)] ? $::env(LO_CELL) : "LOGIC0_X1"}]
set HI_PIN  [expr {[info exists ::env(HI_PIN)]  ? $::env(HI_PIN)  : "Z"}]
set LO_PIN  [expr {[info exists ::env(LO_PIN)]  ? $::env(LO_PIN)  : "Z"}]
yosys hilomap -singleton -hicell $HI_CELL $HI_PIN -locell $LO_CELL $LO_PIN
yosys setundef -zero
yosys opt_clean -purge
yosys read_liberty -lib $LIB
yosys tee -o $OUT/synth_check.txt check -mapped
yosys tee -o $OUT/synth_stat.txt stat -liberty $LIB
yosys write_verilog -noattr -noexpr -nohex -nodec $OUT/$DESIGN.netlist.syn.v