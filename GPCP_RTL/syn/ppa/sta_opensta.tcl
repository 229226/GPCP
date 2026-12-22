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

report_checks -path_delay max -group_path_count 1 -digits 4
report_worst_slack -max -digits 4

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
