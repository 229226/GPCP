"""Ramulator 2.1 reference config: DDR4-3200, 64-bit, single rank.

SoC clock 500 MHz, DDR4-3200 memory clock 1600 MHz -> frontend:memory = 5:16.
DDR4_8Gb_x8 x8 devices = 64-bit channel (8 GB); the GPCP 64 MiB image only
uses the low address range, but timing/bank behavior is that of a real part.
"""

import ramulator

frontend = ramulator.frontend.External(clock_ratio=5)

ddr4 = ramulator.dram.DDR4(
    org_preset="DDR4_8Gb_x8",
    timing_preset="DDR4_3200AA",
    rank=1,
    verbose=True,
)
ctrl = ramulator.controller.GenericDDR(
    dram=ddr4,
    scheduler=ramulator.scheduler.FRFCFS(),
    refresh_manager=ramulator.refresh_manager.AllBank(),
    row_policy=ramulator.row_policy.Open(),
    addr_mapper=ramulator.addr_mapper.RoBaRaCoCh(),
)
mem = ramulator.memory_system.GenericDRAM(
    clock_ratio=16,
    controllers=[ctrl],
    channel_mapper=ramulator.channel_mapper.CacheLineInterleave(),
)

sim = ramulator.Simulation(frontend, mem)
