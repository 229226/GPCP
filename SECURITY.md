# Security Policy

GPCP is a research prototype. Security reports are still very welcome and will be handled
in good faith.

## Supported versions

| Version | Supported |
|---|---|
| 0.1.x (current) | yes |
| older / unreleased snapshots | no |

## Reporting a vulnerability

**Please do not open public issues for security problems.**

Use GitHub's private vulnerability reporting: go to the repository's **Security** tab and
choose **Report a vulnerability**
(<https://github.com/229226/GPCP/security/advisories/new>). This creates a private advisory
visible only to the maintainers.

Please include:

- a description of the issue and its impact;
- the affected component and commit / version;
- minimal reproduction steps or a proof of concept;
- any suggested fix or mitigation.

## Scope

In scope: code in this repository — RTL (`GPCP_RTL/`), the `cgracc` compiler (`cgracc/`),
the VP model (`vp/`), benchmark and helper scripts (`wlbench/`, `wlbench_cgra/`, `tools/`),
and generated artifacts checked into the tree.

Out of scope: third-party projects used by or with GPCP (e.g. CVA6, Verilator, Yosys,
OpenROAD/OpenSTA); issues that require physical access to hardware; and vulnerabilities that
only affect research sandboxes without a realistic impact.

## Process

Reports are reviewed on a best-effort basis. We aim to acknowledge valid reports, agree on a
fix and disclosure timeline with the reporter, and credit reporters in the advisory unless
they prefer otherwise. This is a research project without a bug bounty.
