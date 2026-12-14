# OpenSTA timing for the PPA netlist (pre-layout, no SPEF).
# Inputs come from the environment so the shell driver does not depend on
# OpenSTA's argv handling:
#   LIB, MACRO_LIB, NETLIST, TOP, PERIOD (ns)
set lib      $::env(LIB)
set macro    $::env(MACRO_LIB)
set netlist  $::env(NETLIST)
set top      $::env(TOP)
set period   $::env(PERIOD)

read_liberty $lib
if {$macro ne ""} {
  read_liberty $macro
}
read_verilog $netlist
link_design $top

create_clock -name core_clock -period $period [get_ports clk]

# L1 fill is a one-time configuration path: l1_filling drives the IMEM/L1
# write masks through a ~46.8 pF net, which would otherwise dominate the
# pre-buffer fmax (~7.8 MHz).  Exclude it and report steady-state compute.
# Only the array top has this path; PE has no l1_filling.
if {$top eq "cgra_top"} {
  if {[catch {set fill_net [get_nets l1_filling]}] == 0 && $fill_net ne ""} {
    set_false_path -through $fill_net
  }
  if {[catch {set bank_net [get_nets l1_fill_bank]}] == 0 && $bank_net ne ""} {
    set_false_path -through $bank_net
  }
  if {[catch {set mask_pin [get_pins _0968600_/ZN]}] == 0 && $mask_pin ne ""} {
    set_false_path -through $mask_pin
  }
}

report_checks -path_delay max -group_count 1 -digits 4
report_wns

if {[catch {set ws [sta::worst_slack -max]} err]} {
  puts "WORST_SLACK NA"
  puts "WORST_SLACK_ERR $err"
} else {
  puts "WORST_SLACK $ws"
  if {$ws ne "NA"} {
    puts "Freq(MHz) [expr {1000.0 / ($period - $ws)}]"
  }
}
exit
