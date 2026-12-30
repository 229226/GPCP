## Summary

<!-- What does this PR change and why? Link related issues ("Fixes #123"). -->

## Type of change

- [ ] Bug fix
- [ ] New feature / compiler capability
- [ ] RTL / architecture change
- [ ] Documentation / tooling / CI
- [ ] Refactor or chore

## How was this tested?

<!-- List the commands or gates you ran and their results, e.g.
- `python3 tools/check_contracts.py`
- `python3 tools/check_layout.py --refs --strict`
- `(cd cgracc && python3 -m pytest tests -q)` (passing count / known failures unchanged)
- RTL gate: `make -C GPCP_RTL/sim/soc run-wlbench-<...>` -> PASS/FAIL, bit-exact?
- PPA: cells / area / fmax / WNS
-->

## Checklist

- [ ] Changes follow `CONTRIBUTING.md` and the layout rules in `AGENTS.md` §5
- [ ] Tests added or updated where applicable; no new pytest failures
- [ ] Generated artifacts regenerated from their generators (not hand-edited)
- [ ] Docs / reports updated when behaviour, interfaces or numbers change
- [ ] Contract changes (if any) update `docs/contracts/` and pass `tools/check_contracts.py`
- [ ] RTL changes report bit-exact gate results and synthesis/STA PPA
- [ ] Contribution is licensed under Apache-2.0 (no incompatible third-party code)
