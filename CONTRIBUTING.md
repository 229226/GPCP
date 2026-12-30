# Contributing to GPCP

Thanks for your interest in GPCP! Bug reports, documentation fixes, new benchmark kernels,
compiler passes, and RTL/verification improvements are all welcome.

## Before you start

- **Small fixes** (typos, docs, isolated bug fixes): open a pull request directly.
- **Larger changes** (new compiler passes, ISA/microcode changes, ABI or contract changes,
  new hardware features, directory reorganisations): please **open an issue first** so we can
  agree on the approach. Architecture, ABI, benchmark and compiler contracts are versioned in
  [`docs/contracts/`](docs/contracts/arch.yaml) and enforced by `tools/check_contracts.py` —
  changing a contract requires updating both the contract and the implementation.
- By participating, you agree to follow the [Code of Conduct](CODE_OF_CONDUCT.md).
- Report security vulnerabilities privately as described in [SECURITY.md](SECURITY.md).

## Development setup

Requirements: Python ≥ 3.10, a C compiler, and `git`. Linux or WSL2 is recommended.

```bash
git clone https://github.com/229226/GPCP.git
cd GPCP
python3 -m pip install -e ./cgracc pytest
```

Optional tooling: `clang` (C frontend), Verilator + a RISC-V toolchain (RTL simulation under
`GPCP_RTL/sim/soc/`), Yosys + OpenROAD/OpenSTA (synthesis and STA under `GPCP_RTL/syn/`).

## Checks to run before opening a PR

```bash
# Repository invariants (must be clean)
python3 tools/check_contracts.py
python3 tools/check_layout.py --refs --strict

# Compiler test suite
(cd cgracc && python3 -m pytest tests -q)
```

- `check_contracts.py` validates `docs/contracts/{arch.yaml,abi.md,bench.md,compiler.md}`
  against the RTL/target configuration.
- `check_layout.py --refs --strict` enforces the repository file/directory organisation and
  checks that `docs/...` references in current documentation point to existing files.
- The full pytest suite currently has **393 passing tests and 11 known-stale legacy failures**
  (tracked as TD-11 in [`docs/reports/TECH-DEBT.md`](docs/reports/TECH-DEBT.md)). CI deselects
  exactly those 11 tests (see [`.github/workflows/ci.yml`](.github/workflows/ci.yml)); do not
  add new failures.
- If you touch RTL, microcode, generated headers or the compiler target model, also run the
  relevant bit-exact RTL gate and PPA flow and mention the results in the PR. The uniform gate
  plan lives in [`docs/contracts/gate-plan.json`](docs/contracts/gate-plan.json).

## Coding and documentation conventions

- **Python**: standard library + `PyYAML` only for `cgracc`; modules are `snake_case`, entry
  points are `python -m cgracc.<module>`; add tests under `cgracc/tests/`.
- **Generated artifacts** (e.g. `wlbench_cgra/core/*_gen.inc`, `s3_viterbi_step.h`,
  `rtdesc_wifi_ldpc.h`) are produced by generators. Change the generator and regenerate; never
  hand-edit generated files.
- **Files and directories**: follow the layout rules documented in [`AGENTS.md`](AGENTS.md) §5
  (ASCII names, `snake_case` for code, report naming, `docs/` vs `docs/reports/` vs `tmp/`).
  New report/data/log files must pass `tools/check_layout.py --refs --strict`.
- **Reports and evidence**: stage reports go to `docs/reports/`, machine-readable data to
  `docs/reports/data/`, logs to `docs/reports/logs/`. State the measurement caliber (simulator
  or RTL, DDR model, input set) for every number.
- **Numbers**: citable figures live in [`docs/TRUTH.md`](docs/TRUTH.md). Do not introduce new
  headline numbers elsewhere without adding or updating the corresponding `TRUTH.md` entry.

## Commit and pull-request conventions

- Use [Conventional Commits](https://www.conventionalcommits.org/) prefixes, e.g.
  `feat(cgracc): ...`, `fix(rtl): ...`, `docs: ...`, `refactor: ...`, `test: ...`, `chore: ...`.
  English or Chinese commit messages are both accepted; keep the subject concise.
- Keep commits focused; separate refactors from behaviour changes where practical.
- Fill in the pull-request template: what changed, why, how it was tested, and the commands or
  gates you ran. Link related issues.
- Pull requests are reviewed for correctness, tests, documentation and evidence.
  AI-assisted contributions are welcome, but the author is responsible for the correctness,
  licensing and quality of the submitted code.

## Licensing of contributions

By submitting a contribution you agree that it is licensed under the
[Apache License, Version 2.0](LICENSE), the same license as this repository. Do not include
third-party code unless its license is compatible with Apache-2.0 and you add the required
attribution. Third-party sources belong in the git-ignored `third_party/` directory, not in
tracked files.
