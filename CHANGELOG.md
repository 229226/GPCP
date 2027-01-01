# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and this
project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- **WiFi window auto-collection (`C17`)**: `tools/wifi_win_collect.py` rebuilds and simulates all
  four `WL_WIFI_WIN_PROF=0..3` levels, checks bit-exactness, and archives dumps; the panel
  derive step now computes WiFi operator Top-3 and window utilisation from those dumps, leaving
  zero hand-maintained numeric constants in `PANEL-AUTO` blocks.
- **Full panel evidence auto-collection (`C16`)**: `tools/panel_prof.py` resolves CPU baselines,
  dual-caliber deductions, internal DMA busy cycles, operator-level profiling tables and
  compiler-capability metrics from archived dumps/ledgers listed in `C15-panel-sources.json`;
  all panel §0/§1/§2/§3 numeric tables are generated as `PANEL-AUTO` blocks and checked in CI.
- **Automated progress-panel pipeline (`C15`)**: `tools/panel_collect.py` derives the chain
  speed-up and utilisation tables from archived gate dumps plus a per-round inputs manifest,
  rewrites the marked `PANEL-AUTO` blocks in `docs/PROGRESS-PANEL.md` and is verified in CI
  (`--check`); gate targets archive logs to `docs/reports/logs/` and dumps to
  `docs/reports/data/` and accept `FN_PROF=1` for zero-perturbation function profiles.
- **Zero-perturbation testbench function profiler (`C-FNPROF@1`)**: the SoC testbench samples
  the committed PC and read-only CGRA performance-counter taps (`dbg_perf_o`, simulation-only
  `ifndef SYNTHESIS` port) every cycle and attributes cycles plus ten counters to ELF
  function ranges (`tools/fn_prof_syms.py`, `tools/fn_prof_report.py`). No firmware
  instrumentation, no bus traffic and no waveform dump; gate dumps and cycle counts are
  byte-identical with the profiler enabled.

## [0.1.0] - 2026-12-31

First public release of the GPCP research platform: CGRA-accelerated baseband SoC RTL,
compiler, VP model, benchmarks and verification/PPA flows.

### Added

- **SoC platform (`GPCP_RTL/`)**: CVA6 (RV64GC) host coupled to a 4×4 tiled CGRA (16 tiles,
  128-word SPAD per tile, 512×64-bit IMEM per tile, 5-bit opcode ISA v2), AGU/DMA engine
  (gather / scatter / burst / SPAD shuffle, microtask and FFT descriptor chains), Verilator
  SoC simulation, bare-metal firmware and synthesis/STA scripts (`GPCP_RTL/syn/`).
- **Compiler (`cgracc/`)**: target-plugin based C → microcode + host-stub compiler (Clang IR
  front end, fixed-point DFG, routing/scheduling/segmentation, async HAL generation), with
  SoC-level planning layers:
  - S0 workload graph IR (`cgracc.ir.workload`), S1 memory/transfer planner and code
    generation (`memplan`, `xfer`, `xfer_gen`), S2 cost model, offload partitioning and
    Roofline (`cost`, `partition`), S3 task-graph scheduling and codegen (`socsched`,
    `socsched_gen`), S4 runtime descriptors with dynamic shapes (`rtdesc`), S5 design-space
    search and configuration library (`dse`), S6 calibration feedback, uniform gate template
    and structured tech-debt ledger (`calibrate`, `tools/gate_template.py`, `techdebt`).
- **Benchmarks**: `wlbench/` reference kernels and `wlbench_cgra/` CGRA-friendly variants for
  5G NR, LTE and Wi-Fi 802.11be PHY chains, plus subsystem benchmarks (FFT, LDPC, Viterbi,
  demap, CRC, bit-domain).
- **Architectural model (`vp/`)**: fast C++ SoC model for functional cross-checking and
  design-space exploration.
- **Verification and tooling**: contract checks (`tools/check_contracts.py`), repository
  layout audit (`tools/check_layout.py`), gate plan for bit-exact RTL, same-binary A/B and
  PPA thresholds (`docs/contracts/gate-plan.json`), reproducible E0–E4 benchmark ladder.
- **Open-source project files**: Apache-2.0 `LICENSE`, bilingual `README.md` /
  `README.zh-CN.md`, `CONTRIBUTING.md`, `CODE_OF_CONDUCT.md`, `SECURITY.md`, issue/PR
  templates and GitHub Actions CI (`.github/workflows/ci.yml`).

### Changed

- Build flag stamps in the bare-metal Makefile now include the profiling/window macros
  (`WL_LTE_*PROF`, `WL_WIFI_*PROF`, `WL_TURBO_PROF`, `WL_FFT256_*`, ...), so switching a
  profiling window rebuilds affected objects automatically instead of requiring manual `.o`
  deletion.
- Consolidated the former sub-repositories into a single git repository (`GPCP_RTL/`,
  `cgracc/`, `vp/`, `wlbench/`, `wlbench_cgra/`, `docs/`, `tools/`).
- Reorganised documentation: current-state docs in `docs/`, contracts in `docs/contracts/`,
  stage reports and ledgers in `docs/reports/`, archived material in `docs/history/`; unified
  file naming enforced by `tools/check_layout.py`.

### Fixed

- CVA6 write-through write-buffer coalescing of non-idempotent MMIO writes
  (`NonIdempotentLength`), which could drop writes to the CGRA SPAD data register.
- CGRA IMEM host-write decode overlapping the SPAD host window (IMEM corruption on repeated
  kernel calls), covered by an errata regression gate.
- FFT256 stage 2/3 transfers moved from single-beat to paired/burst transactions generated by
  the transfer planner (Wi-Fi 11be chain −16.7 % in the stage-1 spair round, −12.7 % in the
  stage-3 tburst round).

[Unreleased]: https://github.com/229226/GPCP/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/229226/GPCP/releases/tag/v0.1.0
