# GPCP

[![License](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)
[![CI](https://github.com/229226/GPCP/actions/workflows/ci.yml/badge.svg)](https://github.com/229226/GPCP/actions/workflows/ci.yml)
[![Python](https://img.shields.io/badge/python-3.10%2B-blue.svg)](cgracc/pyproject.toml)

**GPCP** (General-purpose Communication Processor) is a research SoC and compiler stack for
**CGRA-accelerated baseband processing**: a RISC-V host (CVA6) coupled to a 4×4 tiled CGRA,
a Python compiler (`cgracc`) that maps C kernels to microcode, a fast architectural model (VP),
and a benchmark / verification / PPA flow covering 5G NR, LTE and Wi-Fi 802.11be PHY workloads.

> **Status:** research prototype. Interfaces, microcode and numbers may change between minor
> releases. Headline figures are maintained in [`docs/TRUTH.md`](docs/TRUTH.md) and
> [`docs/reports/PROGRESS-PANEL.md`](docs/reports/PROGRESS-PANEL.md).

English | [简体中文](README.zh-CN.md)

---

## Architecture

```
                    +--------------------------------------------+
                    |        CVA6 (RV64GC) host core             |
                    |   boot . drivers . scalar loops . control   |
                    +-------+-----------------------+------------+
                            | AXI4-Lite (MMIO)      | AXI4
              +-------------v---------+    +--------v-----------+
              |  AGU / DMA engine     |    |  DDR + peripherals |
              |  gather / scatter /   |    +--------------------+
              |  burst / SPAD shuffle |
              +-------------+---------+
                            |
        +-------------------v------------------------------+
        |            4x4 tiled CGRA (16 tiles)             |
        |  per tile: 1 PE . 128-word SPAD (2 banks x 64) . |
        |            512x64 IMEM . 64-bit instruction slot  |
        |  static spatial schedule, 1 issue per PE per cycle|
        +--------------------------------------------------+
```

- **Host:** CVA6 RV64GC, bare-metal drivers, scalar control loops and the reference CPU paths.
- **CGRA:** 16 tiles, 16 private registers per PE, 23 opcodes (ISA v2 with `ABS`/`SHLV`/`SHRV`/
  `CLZ`/`POPC`/`BSWAP`/`OR`), 2048 words of SPAD in total, 512×64-bit IMEM per tile.
- **AGU/DMA:** gather / scatter / burst modes, SPAD-to-SPAD shuffle (`addr_mode=2`), microtask and
  FFT descriptor chains; 8-byte DDR beats at up to 8 B/cycle.
- **Compiler (`cgracc`):** target-agnostic C → microcode + host stub flow, plus a SoC-level
  planning stack (workload graph IR, memory/transfer planning and codegen, cost model and
  offload partitioning, task-graph scheduling, runtime descriptors for dynamic shapes, DSE).

Contracts for the architecture, host/kernel ABI, benchmark result layout and compiler artifacts
live in [`docs/contracts/`](docs/contracts/arch.yaml) and are enforced by
`tools/check_contracts.py`.

## Repository map

| Path | Role |
|---|---|
| `GPCP_RTL/` | RTL (CVA6 + tiled CGRA), firmware, Verilator SoC simulation, synthesis/STA, compiler target plugin |
| `cgracc/` | Python compiler: C frontend, scheduler/mapper, `cgracc` CLI, SoC-level planners (`memplan`, `xfer`, `socsched`, `rtdesc`, `dse`, `calibrate`), tests |
| `vp/` | C++ architectural model (functional reference and fast exploration) |
| `wlbench/` | Reference benchmark kernels (floating-point algorithms) |
| `wlbench_cgra/` | CGRA-friendly kernel variants, drivers and probes |
| `tools/` | Repository-level checkers: contracts (`check_contracts.py`), layout (`check_layout.py`), gates (`gate_template.py`), reproducibility |
| `docs/` | Index, status, truth table, contracts, stage reports and evidence |

## Selected results

| What | Result | Evidence |
|---|---|---|
| RTL same-binary A/B, NR 1 PRB × 1 slot smoke (309 result words bit-exact) | 1,345,111 vs 7,667,147 cycles → **5.70×** | [`docs/reports/S6-GATES.md`](docs/reports/S6-GATES.md) |
| PPA, `cgra_top_tiled` (nangate45, 2 ns) | 242,048 cells, 364,492 µm², **529.66 MHz**, WNS +0.112 ns | [`docs/reports/S6-GATES.md`](docs/reports/S6-GATES.md) |
| Compiler DSE on FFT256 RX sub-chain | 981,391 → **210,933** cycles predicted (−78.5 %); measured 211,080 (−0.07 %) | [`docs/reports/S5-DSE.md`](docs/reports/S5-DSE.md) |
| Compiler generality (held-out kernels) | **35/48** compile (72.9 %) | [`docs/reports/P2.G4.md`](docs/reports/P2.G4.md) |
| Bit-exact RTL gates | WiFi 11be, WiFi LDPC runtime descriptors (3 code lengths × iters), NR tiled smoke, LTE PDSCH | [`docs/reports/S6-VERIFY-LOOP.md`](docs/reports/S6-VERIFY-LOOP.md) |

Chain-level speedups and utilization numbers per workload (NR / LTE / WiFi) are reported with
their exact measurement caliber in [`docs/reports/PROGRESS-PANEL.md`](docs/reports/PROGRESS-PANEL.md);
the single source of truth for citable numbers is [`docs/TRUTH.md`](docs/TRUTH.md).

## Quick start

Requirements: Python ≥ 3.10 (`PyYAML`, `pytest`), a C compiler, and optionally `clang` for the
C frontend. RTL simulation additionally needs Verilator and a RISC-V toolchain; PPA needs
Yosys/OpenROAD/OpenSTA. Linux or WSL2 is recommended.

```bash
git clone https://github.com/229226/GPCP.git
cd GPCP

# 1) Compiler + Python test suite
python3 -m pip install -e ./cgracc pytest
(cd cgracc && python3 -m pytest tests -q)

# 2) Repository invariants (used by CI)
python3 tools/check_contracts.py
python3 tools/check_layout.py --refs --strict
```

The full `cgracc` suite currently reports **393 passed** and **11 known-stale legacy tests**
(pre-existing failures in early unit tests, unrelated to the compilation pipeline and tracked in
[`docs/reports/TECH-DEBT.md`](docs/reports/TECH-DEBT.md)). CI runs the suite with those 11
tests deselected, see [`.github/workflows/ci.yml`](.github/workflows/ci.yml).

### Compiler CLI

```bash
cd cgracc
python -m cgracc --help
python -m cgracc info --arch ref_4x4 --target-path tests/fixtures/targets
python -m cgracc conformance --arch ref_4x4 --target-path tests/fixtures/targets
python -m cgracc workload --help          # SoC-level planning (S0-S6)
```

The full compiler manual is [`cgracc/README.md`](cgracc/README.md) (Chinese).

### RTL simulation, gates and PPA

RTL gates run under Verilator from `GPCP_RTL/sim/soc/Makefile`, for example:

```bash
make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be        # bit-exact WiFi 11be chain gate
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke # bit-exact NR smoke gate
```

The uniform gate plan (bit-exact RTL, same-binary A/B, PPA thresholds) is
[`docs/contracts/gate-plan.json`](docs/contracts/gate-plan.json), driven by
`tools/gate_template.py`. Synthesis and STA scripts live in `GPCP_RTL/syn/`.

## Documentation

| Start here | What it covers |
|---|---|
| [`docs/INDEX.md`](docs/INDEX.md) | Entry point to all design docs and stage reports |
| [`docs/STATUS.md`](docs/STATUS.md) | One-page project status |
| [`docs/TRUTH.md`](docs/TRUTH.md) | Single source of truth for headline numbers |
| [`docs/DEVELOPMENT-PLAN-2027.md`](docs/DEVELOPMENT-PLAN-2027.md) | Development roadmap |
| [`docs/PERF-BOTTLENECK-METHODOLOGY.md`](docs/PERF-BOTTLENECK-METHODOLOGY.md) | How "is it optimal yet" is decided |
| [`docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md`](docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md) | SoC-level compiler plan (S0–S6, completed) |
| [`docs/reports/COMPILER-ROADMAP.md`](docs/reports/COMPILER-ROADMAP.md) | Compiler-first transfer/layout plan (C0–C4) |
| [`docs/history/README-LEGACY-2026-12-31.md`](docs/history/README-LEGACY-2026-12-31.md) | Archived detailed README (historical numbers, Chinese) |

Most design documents and stage reports are written in Chinese; `README*.md`,
`CONTRIBUTING.md`, `SECURITY.md` and `CHANGELOG.md` are maintained bilingually or in English.

## Contributing

Contributions are welcome — bug reports, documentation fixes, new kernels, compiler passes, and
RTL/verification improvements. Please read [`CONTRIBUTING.md`](CONTRIBUTING.md) first; this
project follows the [`CODE_OF_CONDUCT.md`](CODE_OF_CONDUCT.md). Report security issues
privately as described in [`SECURITY.md`](SECURITY.md).

For AI-assisted development, the repository's internal working rules are in
[`AGENTS.md`](AGENTS.md) (Chinese).

## License

Licensed under the [Apache License, Version 2.0](LICENSE). You may not use this project except in
compliance with the License.

## Acknowledgements

GPCP builds on open-source hardware and EDA projects, including CVA6 (OpenHW Group), Verilator,
Yosys, OpenROAD/OpenSTA and the FreePDK45/nangate45 libraries, and uses Clang/LLVM for C front-end
parsing. Third-party sources are **not** vendored into this repository (`third_party/` is
git-ignored) and remain under their respective licenses.
