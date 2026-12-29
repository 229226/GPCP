#!/usr/bin/env python3
"""Apply the GPCP patches to the fetched CVA6 tree (idempotent).

CVA6 does not implement the read-only `time` CSR (0xC01), so every `rdtime`
traps into M-mode firmware.  Linux reads the counter frequently during boot,
which turns into a trap storm (OpenSBI `sbi_emulate_csr_read` / `hpm_allowed`).

This patch threads the CLINT `mtime` value into `csr_regfile` and returns it
for `CSR_TIME`, so S-mode reads of `time` no longer trap.

Changes:
  1. core/csr_regfile.sv : new `mtime_i` port + CSR_TIME read case
  2. core/cva6.sv        : new `mtime_i` port + connect to csr_regfile
  3. corev_apu/src/ariane.sv : new `mtime_i` port + connect to cva6
  4. (the SoC connects CLINT mtime; see rtl/soc/gpcp_soc.sv)
  5. core/cva6_rvfi_probes.sv : set the RVFI probe `type` parameter defaults to
     the real struct types (mirroring ariane.sv) instead of `logic`, so the
     yosys-slang frontend can elaborate the module body.  RVFI is debug-only
     observation logic and does not affect the datapath frequency.

Usage: python3 tools/patch_cva6.py
"""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CVA6 = ROOT / "third_party" / "cva6"


def patch(path: Path, old: str, new: str, marker: str) -> bool:
    s = path.read_text()
    if marker in s:
        print(f"[skip] {path.relative_to(ROOT)} already patched")
        return False
    if old not in s:
        print(f"[fail] {path.relative_to(ROOT)}: anchor not found")
        sys.exit(1)
    path.write_text(s.replace(old, new, 1))
    print(f"[done] {path.relative_to(ROOT)}")
    return True


def main() -> int:
    if not (CVA6 / "core" / "cva6.sv").exists():
        print("CVA6 tree not found; run tools/fetch_cva6.py first")
        return 1

    patch(CVA6 / "core" / "csr_regfile.sv",
          "    input logic time_irq_i,",
          "    input logic time_irq_i,\n"
          "    input logic [63:0] mtime_i,  // GPCP: CLINT mtime for the time CSR",
          "GPCP: CLINT mtime")

    patch(CVA6 / "core" / "csr_regfile.sv",
          "        // Counters and Timers\n        riscv::CSR_MCYCLE:",
          "        // Counters and Timers\n"
          "        riscv::CSR_TIME: csr_rdata = mtime_i;  // GPCP: time CSR backed by CLINT\n"
          "        riscv::CSR_MCYCLE:",
          "CSR_TIME: csr_rdata")

    patch(CVA6 / "core" / "cva6.sv",
          "    input logic time_irq_i,",
          "    input logic time_irq_i,\n    input logic [63:0] mtime_i,",
          "input logic [63:0] mtime_i")

    patch(CVA6 / "core" / "cva6.sv",
          "      .time_irq_i,\n",
          "      .time_irq_i,\n      .mtime_i,\n",
          "      .mtime_i,")

    patch(CVA6 / "corev_apu" / "src" / "ariane.sv",
          "  input  logic                         time_irq_i,   // timer interrupt in (async)",
          "  input  logic                         time_irq_i,   // timer interrupt in (async)\n"
          "  input  logic [63:0]                  mtime_i,      // GPCP: CLINT mtime",
          "GPCP: CLINT mtime")

    patch(CVA6 / "corev_apu" / "src" / "ariane.sv",
          "    .time_irq_i           ( time_irq_i                ),",
          "    .time_irq_i           ( time_irq_i                ),\n"
          "    .mtime_i              ( mtime_i                   ),",
          "    .mtime_i              ( mtime_i")

    # RVFI probe default types.  The yosys-slang frontend elaborates a module
    # body against its DEFAULT parameter types; cva6_rvfi_probes's defaults are
    # `logic`, but its body does member access on rvfi_probes_instr_t /
    # rvfi_probes_csr_t / rvfi_probes_t.  The SoC connects ariane with the real
    # types, so this only affects standalone PPA synthesis with slang.  RVFI is
    # debug-only observation logic and has no bearing on the datapath frequency.
    patch(CVA6 / "core" / "cva6_rvfi_probes.sv",
          "module cva6_rvfi_probes\n  import ariane_pkg::*;\n#(",
          "`include \"rvfi_types.svh\"\n"
          "module cva6_rvfi_probes\n  import ariane_pkg::*;\n#(",
          "rvfi_types.svh")

    patch(CVA6 / "core" / "cva6_rvfi_probes.sv",
          "    parameter type rvfi_probes_instr_t = logic,\n"
          "    parameter type rvfi_probes_csr_t = logic,\n"
          "    parameter type rvfi_probes_t = logic",
          "    parameter type rvfi_probes_instr_t = `RVFI_PROBES_INSTR_T(CVA6Cfg),  // GPCP\n"
          "    parameter type rvfi_probes_csr_t = `RVFI_PROBES_CSR_T(CVA6Cfg),  // GPCP\n"
          "    parameter type rvfi_probes_t = struct packed {  // GPCP\n"
          "      logic        csr;\n"
          "      rvfi_probes_instr_t instr;\n"
          "    }",
          "RVFI_PROBES_INSTR_T(CVA6Cfg)")

    # Non-idempotent MMIO region: the WT D-cache write buffer coalesces
    # stores to the same 8-byte word.  MMIO registers with read/write side
    # effects (e.g. the CGRA SPAD_DATA auto-increment port) must not be
    # coalesced or reordered: mark the whole non-cached low half
    # [0, 0x8000_0000) as non-idempotent (this also sets NonIdemPotenceEn via
    # build_config_pkg).  Without this, a slow memory write B latency causes
    # repeated same-address MMIO stores to merge and vanish.
    patch(CVA6 / "core" / "include" / "cv64a6_imafdc_sv39_config_pkg.sv",
          "      NonIdempotentLength: 1024'({64'b0, 64'b0}),",
          "      NonIdempotentLength: 1024'({64'b0, 64'h8000_0000}),  // GPCP: MMIO (<0x8000_0000) is non-idempotent",
          "GPCP: MMIO")

    print("done")
    return 0


if __name__ == "__main__":
    sys.exit(main())
